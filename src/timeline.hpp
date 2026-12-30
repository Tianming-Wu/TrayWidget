#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>

namespace mediaRT {
inline std::uint64_t milliseconds(std::int64_t ticks) {
    return ticks <= 0 ? 0 : ticks / 10000;
}

// WinRT positions are absolute 100 ns ticks. The UI uses elapsed milliseconds.
struct MediaRange {
    std::int64_t start = 0;
    std::uint64_t duration = 0, minimum = 0, maximum = 0;

    // Chromium converts TimeDelta::Max() from microseconds to 100 ns
    // ticks for both fields. Edge reports -10 for this unbounded stream.
    // All-zero timelines and other invalid ranges remain unknown.
    bool unbounded = false;

    MediaRange(std::int64_t begin, std::int64_t end, std::int64_t low,
               std::int64_t high, bool enabled) : start(begin) {
        unbounded = begin == 0 && low == 0 && end == -10 && high == -10;
        if (end <= start) return;
        const auto span = std::uint64_t(end) - std::uint64_t(start);
        if (span / 10000 > 9999999999999ULL) return;
        duration = span / 10000;
        if (!enabled || !duration) return;
        // Some players advertise position control without publishing seek limits.
        if (!low && !high) { maximum = duration; return; }
        low = std::max(low, start);
        high = std::min(high, end);
        if (high <= low) return;
        minimum = std::uint64_t(low - start + 9999) / 10000;
        maximum = milliseconds(high - start);
    }

    std::uint64_t position(std::int64_t ticks) const {
        if (ticks <= start || !duration) return 0;
        return std::min(duration, (std::uint64_t(ticks) - std::uint64_t(start)) / 10000);
    }

    std::optional<std::int64_t> target(std::uint64_t ms) const {
        if (minimum >= maximum) return {};
        return start + std::int64_t(std::clamp(ms, minimum, maximum) * 10000);
    }
};

// TrayMedia's timeline filter. The player timestamp identifies a sample.
// Only local monotonic times participate in elapsed-time arithmetic.
struct Timeline {
    std::uint64_t position = 0, observed = 0;
    std::int64_t timestamp = 0;
    unsigned fastSamples = 0;
    bool valid = false, stalled = false;
    static constexpr std::uint64_t timeout = 3000;

    std::uint64_t read(std::uint64_t now, std::uint64_t reported, std::int64_t updated,
                       std::uint64_t duration, bool playing) {
        if (!valid || position != reported || timestamp != updated) {
            if (valid) {
                const auto interval = now - observed;
                if (interval > 0 && interval < timeout && fastSamples < 2) ++fastSamples;
                stalled = position == reported;
            }
            valid = true;
            position = reported;
            timestamp = updated;
            observed = now;
        } else if (fastSamples >= 2 && now - observed > timeout) {
            stalled = true;
        }
        auto result = position;
        if (playing && !stalled) result += now - observed;
        return duration ? std::min(duration, result) : result;
    }
};
}
