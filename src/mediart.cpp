#include "mediart.hpp"
#include "timeline.hpp"
#include <atomic>
#include <windows.h>
#include <thread.hpp>
#include <timer.hpp>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>

namespace mediaRT {
namespace se = scl2::event;
namespace {
using namespace winrt::Windows::Media::Control;
using Manager = GlobalSystemMediaTransportControlsSessionManager;
using Session = GlobalSystemMediaTransportControlsSession;
using Status = GlobalSystemMediaTransportControlsSessionPlaybackStatus;
using namespace std::chrono_literals;
std::atomic_uint64_t nextItemId{1};

template<class Op>
auto result(Op op) {
    if (op.wait_for(3s) == winrt::Windows::Foundation::AsyncStatus::Started) {
        op.Cancel();
        throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
    }
    return op.GetResults();
}

struct MediaSessionWorker final : se::object {
    Manager manager{nullptr};
    Session session{nullptr};
    Manager::CurrentSessionChanged_revoker sessionChanged;
    Session::MediaPropertiesChanged_revoker mediaChanged;
    Session::PlaybackInfoChanged_revoker playbackChanged;
    Session::TimelinePropertiesChanged_revoker timelineChanged;
    se::timer timer;
    MediaInfo info;
    Timeline anchor;
    std::function<void(const MediaInfo&)> publish;
    bool retryMetadata = false;
    bool positionEnabled = false;
    ULONGLONG retryAt = 0;

    // A WinRT callback may finish after revocation. Only the guarded
    // task accesses the worker, and it always reads the current session.
    auto handler(void (MediaSessionWorker::*method)()) {
        return [target = weakInvoker(), self = this, method](auto const&, auto const&) {
            target.post([self, method] { (self->*method)(); });
        };
    }

    void start() {
        connect(&timer, &se::timer::timeout, this, [this] {
            if (!manager) {
                if (GetTickCount64() >= retryAt) initialize();
            } else if (retryMetadata && GetTickCount64() >= retryAt) {
                metadata();
            } else if (info.status == PlaybackStatus::Playing) {
                timeline();
            }
        });
        timer.setFixedRate(false);
        timer.start(1s);
        initialize();
    }

    void initialize() {
        try {
            manager = result(Manager::RequestAsync());
            if (!manager) throw winrt::hresult_error(E_FAIL);
            sessionChanged = manager.CurrentSessionChanged(winrt::auto_revoke, handler(&MediaSessionWorker::select));
            select();
        } catch (const winrt::hresult_error&) { reset(); }
    }

    void clear() {
        mediaChanged.revoke();
        playbackChanged.revoke();
        timelineChanged.revoke();
        session = nullptr;
        info = {};
        anchor = {};
        retryMetadata = false;
    }

    void reset() {
        clear();
        sessionChanged.revoke();
        manager = nullptr;
        retryAt = GetTickCount64() + 5000;
        publish(info);
    }

    void select() {
        if (!manager) return;
        clear();
        try {
            session = manager.GetCurrentSession();
            if (!session) { publish(info); return; }
            mediaChanged = session.MediaPropertiesChanged(winrt::auto_revoke, handler(&MediaSessionWorker::metadata));
            playbackChanged = session.PlaybackInfoChanged(winrt::auto_revoke, handler(&MediaSessionWorker::playback));
            timelineChanged = session.TimelinePropertiesChanged(winrt::auto_revoke, handler(&MediaSessionWorker::timeline));
            info.active = true;
            metadata();
        } catch (const winrt::hresult_error&) { reset(); }
    }

    void metadata() {
        if (!session) return;
        info.itemId = nextItemId++;
        try {
            auto props = result(session.TryGetMediaPropertiesAsync());
            if (!props) throw winrt::hresult_error(E_FAIL);
            info.title = props.Title();
            info.artist = props.Artist();
            info.album = props.AlbumTitle();
            info.subtitle = props.Subtitle();
            retryMetadata = false;
        } catch (const winrt::hresult_error&) {
            info.title.clear();
            info.artist.clear();
            info.album.clear();
            info.subtitle.clear();
            retryMetadata = true;
            retryAt = GetTickCount64() + 5000;
        }
        info.duration = info.position = 0;
        anchor = {};
        playback();
    }

    void readPlayback() {
        const auto state = session.GetPlaybackInfo();
        const auto old = info.status;
        switch (state ? state.PlaybackStatus() : Status::Stopped) {
        case Status::Playing: info.status = PlaybackStatus::Playing; break;
        case Status::Paused: info.status = PlaybackStatus::Paused; break;
        case Status::Changing: info.status = PlaybackStatus::Changing; break;
        default: info.status = PlaybackStatus::Stopped; break;
        }
        if (old != info.status) anchor = {};
        const auto controls = state ? state.Controls() : nullptr;
        info.canPrevious = controls && controls.IsPreviousEnabled();
        info.canNext = controls && controls.IsNextEnabled();
        info.canPlay = controls && controls.IsPlayEnabled();
        info.canPause = controls && controls.IsPauseEnabled();
        info.canStop = controls && controls.IsStopEnabled();
        info.canToggle = controls && controls.IsPlayPauseToggleEnabled();
        positionEnabled = controls && controls.IsPlaybackPositionEnabled();
    }

    void playback() {
        if (!session) return;
        try {
            readPlayback();
            timeline();
        } catch (const winrt::hresult_error&) { reset(); }
    }

    MediaRange range(const GlobalSystemMediaTransportControlsSessionTimelineProperties& value) const {
        return {value.StartTime().count(), value.EndTime().count(),
                value.MinSeekTime().count(), value.MaxSeekTime().count(), positionEnabled};
    }

    void timeline() {
        if (!session) return;
        info.duration = info.position = info.seekMin = info.seekMax = 0;
        info.unbounded = false;
        try {
            if (auto value = session.GetTimelineProperties()) {
                const auto limits = range(value);
                info.duration = limits.duration;
                info.unbounded = limits.unbounded;
                info.seekMin = limits.minimum;
                info.seekMax = limits.maximum;
                info.position = anchor.read(GetTickCount64(), limits.position(value.Position().count()),
                    value.LastUpdatedTime().time_since_epoch().count(), info.duration,
                    info.status == PlaybackStatus::Playing);
            }
        } catch (const winrt::hresult_error&) {}
        if (!info.duration) anchor = {};
        publish(info);
    }

    bool seekTo(std::uint64_t itemId, std::uint64_t ms) {
        if (!session || itemId != info.itemId || !info.canSeek()) return false;
        bool accepted = false;
        try {
            readPlayback();
            if (auto value = session.GetTimelineProperties()) {
                if (auto ticks = range(value).target(ms))
                    accepted = result(session.TryChangePlaybackPositionAsync(*ticks));
            }
        } catch (const winrt::hresult_error&) {}
        if (accepted) {
            anchor = {};
            // A paused player may publish its new position after the operation
            // completes without a TimelinePropertiesChanged notification.
            se::timer::singleShot(250ms, this, &MediaSessionWorker::timeline);
            se::timer::singleShot(1200ms, this, &MediaSessionWorker::timeline);
        }
        timeline();
        return accepted;
    }

    void sendCommand(PlaybackCommand command) {
        if (!session) return;
        try {
            // Controls may have changed since the UI snapshot or while a menu was open.
            readPlayback();
            if (command == PlaybackCommand::TogglePlayPause && !info.canToggle)
                command = info.status == PlaybackStatus::Playing ? PlaybackCommand::Pause : PlaybackCommand::Play;
            switch (command) {
            case PlaybackCommand::Play: if (info.canPlay) result(session.TryPlayAsync()); break;
            case PlaybackCommand::Pause: if (info.canPause) result(session.TryPauseAsync()); break;
            case PlaybackCommand::Stop: if (info.canStop) result(session.TryStopAsync()); break;
            case PlaybackCommand::Next: if (info.canNext) result(session.TrySkipNextAsync()); break;
            case PlaybackCommand::Previous: if (info.canPrevious) result(session.TrySkipPreviousAsync()); break;
            case PlaybackCommand::TogglePlayPause: result(session.TryTogglePlayPauseAsync()); break;
            }
            playback();
        } catch (const winrt::hresult_error&) { select(); }
    }
};
}

struct MediaSession::Impl final : se::thread {
    std::mutex mutex;
    MediaInfo snapshot;
    MediaSessionWorker* worker = nullptr; // worker-loop access only

    void run() override {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
        } catch (const winrt::hresult_error&) { return; }
        {
            MediaSessionWorker local;
            worker = &local;
            local.publish = [this](const MediaInfo& value) {
                std::lock_guard lock(mutex);
                snapshot = value;
            };
            local.start();
            exec();
            worker = nullptr;
        }
        winrt::uninit_apartment();
    }
};

MediaSession::MediaSession() : impl(std::make_unique<Impl>()) { impl->start(); }
MediaSession::~MediaSession() {
    impl->quit();
    impl->join();
}

MediaInfo MediaSession::currentMediaInfo() const {
    std::lock_guard lock(impl->mutex);
    return impl->snapshot;
}

void MediaSession::sendCommand(PlaybackCommand command) {
    impl->post([state = impl.get(), command] { state->worker->sendCommand(command); });
}

std::future<bool> MediaSession::seekTo(std::uint64_t itemId, std::uint64_t positionMs) {
    auto reply = std::make_shared<std::promise<bool>>();
    auto future = reply->get_future();
    if (!impl->post([state = impl.get(), itemId, positionMs, reply] {
        reply->set_value(state->worker->seekTo(itemId, positionMs));
    })) reply->set_value(false);
    return future;
}
}
