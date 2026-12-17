#pragma once

#include "startup_probe/wiimote_linux.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <optional>

namespace court_check {

using sportscompiled::probe::RemoteAccel;
using sportscompiled::probe::WiimoteSample;
using Clock = std::chrono::steady_clock;

inline constexpr uint16_t a_and_b = 0x0c00;
inline constexpr int rest_tolerance = 12;

inline int AccelDelta(const RemoteAccel& a, const RemoteAccel& b) {
    int delta = 0;
    for (size_t axis = 0; axis < a.size(); ++axis) {
        delta = std::max(delta, std::abs(int(a[axis]) - int(b[axis])));
    }
    return delta;
}

class RestCalibration {
public:
    void Observe(const WiimoteSample& report, Clock::time_point now) {
        if (report.buttons & a_and_b) {
            pose_.reset();
            return;
        }
        if (!report.has_accel) return;

        if (!pose_ || now - last_sample_ > max_gap || AccelDelta(*pose_, report.accel) > rest_tolerance) {
            pose_ = report.accel;
            started_ = now;
        }
        last_sample_ = now;
    }

    std::optional<RemoteAccel> Pose(Clock::time_point now) const {
        if (last_sample_ - started_ < steady_time || now - last_sample_ > max_gap) {
            return std::nullopt;
        }
        return pose_;
    }

private:
    static constexpr auto steady_time = std::chrono::milliseconds{200};
    static constexpr auto max_gap = std::chrono::milliseconds{100};

    std::optional<RemoteAccel> pose_;
    Clock::time_point started_{};
    Clock::time_point last_sample_{};
};

} // namespace court_check
