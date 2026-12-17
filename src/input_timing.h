#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>

namespace six {

// Observe the reports available on each game update. A stalled game can
// delay the read of a perfectly healthy remote, so retain the longest
// interval between polls during the worst gap as well.
struct InputTiming {
    using Clock = std::chrono::steady_clock;
    using Duration = Clock::duration;
    size_t reports = 0;
    Duration active{}, longest{}, longest_poll{};
    unsigned gap_frame = 0, gap_polls = 0, over_100ms = 0;

    void Break() { continuous_ = false; }

    void Observe(Clock::time_point now, unsigned frame, size_t available) {
        if (!continuous_) {
            // Ignore reports queued during a pause, replay or menu.
            last_read_ = last_poll_ = now;
            slowest_ = {};
            polls_ = 0;
            continuous_ = true;
            return;
        }
        const auto interval = now - last_poll_;
        active += interval;
        reports += available;
        slowest_ = std::max(slowest_, interval);
        ++polls_;
        const auto gap = now - last_read_;
        constexpr auto threshold = std::chrono::milliseconds{100};
        if (gap > threshold && last_poll_ - last_read_ <= threshold) ++over_100ms;
        if (gap > longest) {
            longest = gap;
            longest_poll = slowest_;
            gap_frame = frame;
            gap_polls = polls_;
        }
        last_poll_ = now;
        if (available) {
            last_read_ = now;
            slowest_ = {};
            polls_ = 0;
        }
    }

private:
    Clock::time_point last_read_{}, last_poll_{};
    Duration slowest_{};
    unsigned polls_ = 0;
    bool continuous_ = false;
};

} // namespace six
