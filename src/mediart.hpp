#pragma once

#include <cstdint>
#include <future>
#include <memory>
#include <string>

namespace mediaRT {
enum class PlaybackStatus { Stopped, Playing, Paused, Changing };
enum class PlaybackCommand { Play, Pause, Stop, Next, Previous, TogglePlayPause };

struct MediaInfo {
    bool active = false;
    PlaybackStatus status = PlaybackStatus::Stopped;
    bool canPrevious = false, canNext = false;
    bool canPlay = false, canPause = false, canStop = false, canToggle = false;
    bool canPlayPause() const {
        return canToggle || (status == PlaybackStatus::Playing ? canPause : canPlay);
    }
    std::wstring title, artist, album, subtitle;
    bool unbounded = false;
    bool isLive() const {
        if (!active || duration) return false;
        // Match the original session metadata before display rules strip it.
        return unbounded || title.ends_with(L" - 哔哩哔哩直播，二次元弹幕直播平台") ||
               subtitle == L"正在直播" || subtitle == L"直播中";
    }
    std::uint64_t itemId = 0; // identifies the media for queued requests
    std::uint64_t position = 0, duration = 0; // milliseconds
    std::uint64_t seekMin = 0, seekMax = 0; // relative to StartTime
    bool canSeek() const { return active && duration && seekMin < seekMax && seekMax <= duration; }
    bool operator==(const MediaInfo&) const = default;
};

// Create on the Micula thread. WinRT and the SCL2 event loop stay on the worker.
class MediaSession {
public:
    MediaSession();
    ~MediaSession();
    MediaInfo currentMediaInfo() const;
    void sendCommand(PlaybackCommand command);
    // The result indicates acceptance by Windows. Read the actual position from the snapshot.
    std::future<bool> seekTo(std::uint64_t itemId, std::uint64_t positionMs);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
}
