#include "mediart.hpp"
#include <app.hpp>
#include <windows.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Playback.h>
#include <winrt/Windows.Media.h>
#include <iostream>
#include <atomic>
#include <chrono>

using namespace winrt::Windows::Media;
using namespace std::chrono_literals;

static void update(const SystemMediaTransportControls& smtc, winrt::Windows::Foundation::TimeSpan pos) {
    SystemMediaTransportControlsTimelineProperties timeline;
    timeline.StartTime(0s);
    timeline.EndTime(120s);
    timeline.MinSeekTime(0s);
    timeline.MaxSeekTime(120s);
    timeline.Position(pos);
    smtc.UpdateTimelineProperties(timeline);
}

static int run() {
    // Use a unique title so the test never targets the user's existing media.
    const std::wstring marker = L"TrayWidget seek test " + std::to_wstring(GetCurrentProcessId())
                              + L"-" + std::to_wstring(GetTickCount64());
    Playback::MediaPlayer player;
    player.CommandManager().IsEnabled(false);
    auto smtc = player.SystemMediaTransportControls();
    auto received = std::make_shared<std::atomic_int64_t>(-1);
    auto hook = smtc.PlaybackPositionChangeRequested(winrt::auto_revoke,
        [received](auto const& sender, auto const& args) {
            auto pos = args.RequestedPlaybackPosition();
            received->store(pos.count());
            update(sender, pos);
        });
    smtc.IsEnabled(true);
    smtc.IsPlayEnabled(true);
    smtc.IsPauseEnabled(true);
    auto display = smtc.DisplayUpdater();
    display.Type(MediaPlaybackType::Music);
    display.MusicProperties().Title(marker);
    display.Update();
    update(smtc, 5s);
    smtc.PlaybackStatus(MediaPlaybackStatus::Playing);
    mediaRT::MediaSession client;
    auto test = [&] {
        for (int i = 0; i < 50; ++i) {
            Sleep(100);
            auto before = client.currentMediaInfo();
            if (before.title != marker) continue;
            if (!before.canSeek()) continue;
            // Leave it current. Pausing a second player may hand focus back
            // to a different session before the test can issue its request.
            auto accepted = client.seekTo(before.itemId, 43210);
            if (accepted.wait_for(5s) != std::future_status::ready || !accepted.get()) {
                std::cerr << "Windows did not accept the test request\n";
                return 3;
            }
            for (int j = 0; j < 40; ++j) {
                Sleep(100);
                auto after = client.currentMediaInfo();
                if (after.title == marker && after.position >= 43210 && after.position < 44210 &&
                    *received == 432100000) {
                    std::cout << "SMTC request received: " << *received << " ticks, readback "
                              << after.position << " ms\n";
                    return 0;
                }
            }
            std::cerr << "Readback failed, received " << *received << " ticks\n";
            return 4;
        }
        auto state = client.currentMediaInfo();
        std::cerr << "Test item current: " << (state.title == marker)
                  << ", seek enabled: " << state.canSeek() << '\n';
        return 5;
    };
    int code = test();
    hook.revoke();
    smtc.PlaybackStatus(MediaPlaybackStatus::Closed);
    smtc.IsEnabled(false);
    player.Close();
    return code;
}

int main() {
    scl2::event::application events;
    winrt::init_apartment();
    try {
        return run();
    } catch (const winrt::hresult_error& e) {
        std::cerr << "HRESULT " << std::hex << unsigned(e.code().value) << '\n';
        return 1;
    }
}
