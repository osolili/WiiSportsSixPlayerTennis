#include "rest_calibration.h"

#include <cassert>

using namespace std::chrono_literals;
using court_check::Clock;
using court_check::RemoteAccel;
using court_check::RestCalibration;
using court_check::WiimoteSample;

int main() {
    const Clock::time_point start{};
    const RemoteAccel rest{120, 128, 154};
    const WiimoteSample sample{.accel = rest, .has_accel = true};

    {
        RestCalibration calibration;
        calibration.Observe(sample, start);
        calibration.Observe(sample, start);
        assert(!calibration.Pose(start + 100ms));

        calibration.Observe(sample, start + 100ms);
        calibration.Observe(sample, start + 199ms);
        assert(!calibration.Pose(start + 199ms));

        const WiimoteSample jitter{.accel = {120, 140, 154}, .has_accel = true};
        calibration.Observe(jitter, start + 200ms);
        assert(calibration.Pose(start + 200ms) == rest);
        assert(calibration.Pose(start + 300ms) == rest);

        calibration.Observe(WiimoteSample{}, start + 300ms);
        assert(!calibration.Pose(start + 301ms));
        calibration.Observe(sample, start + 301ms);
        assert(!calibration.Pose(start + 301ms));
        calibration.Observe(sample, start + 401ms);
        calibration.Observe(sample, start + 501ms);
        assert(calibration.Pose(start + 501ms) == rest);
    }

    {
        RestCalibration calibration;
        calibration.Observe(sample, start);
        calibration.Observe(sample, start + 100ms);

        const WiimoteSample moved{.accel = {120, 128, 141}, .has_accel = true};
        calibration.Observe(moved, start + 200ms);
        assert(!calibration.Pose(start + 200ms));
        calibration.Observe(moved, start + 300ms);
        calibration.Observe(moved, start + 400ms);
        assert(calibration.Pose(start + 400ms) == moved.accel);

        auto press_at = start + 450ms;
        for (const uint16_t button : {0x0400, 0x0800}) {
            calibration.Observe(WiimoteSample{.buttons = button}, press_at);
            assert(!calibration.Pose(press_at));
            calibration.Observe(moved, press_at);
            assert(!calibration.Pose(press_at));
            calibration.Observe(moved, press_at + 100ms);
            calibration.Observe(moved, press_at + 200ms);
            assert(calibration.Pose(press_at + 200ms) == moved.accel);
            press_at += 250ms;
        }
    }
}
