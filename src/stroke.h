#pragma once

#include "rest_calibration.h"
#include "tennis/shot.h"

#include <cmath>
#include <span>

namespace six {

struct Stroke {
    bool backhand;
    float power;
    float lift;
    unsigned sequence;
    float spin = 0;
};

struct Controls {
    bool toss = false;
    bool home = false;
    bool pause = false;
    std::optional<Stroke> swing;
    std::optional<Stroke> follow_through;
    uint16_t pressed = 0;
};

// Use the X/Z plane of each remote's acceleration relative to its own
// rest pose. As in the game's 0x8024B8DC, track the angular range and
// sum of unsigned triangle areas. The cross product gives that area
// directly and atan2 keeps a small turn across +/- pi continuous.
class SwingArc {
public:
    float Add(int x, int z) {
        constexpr float counts_per_g = 26;
        if (x * x + z * z < 16 * 16 || (x == x_ && z == z_)) return spin_;
        if (samples_) {
            const float cross = float(x_ * z - z_ * x);
            const float dot = float(x_ * x + z_ * z);
            area_ += std::abs(cross) / (2 * counts_per_g * counts_per_g);
            angle_ += std::atan2(cross, dot);
            low_ = std::min(low_, angle_);
            high_ = std::max(high_, angle_);
        }
        x_ = x;
        z_ = z;
        // A lone impulse or a little jitter along a straight swing
        // shouldn't produce a full slice. Keep ordinary swings flat.
        const float range = high_ - low_;
        if (++samples_ >= 3 && range >= .35f)
            spin_ = sportscompiled::tennis::SwingSpin(range, area_);
        return spin_;
    }

private:
    int x_ = 0, z_ = 0;
    unsigned samples_ = 0;
    float low_ = 0, high_ = 0, angle_ = 0, area_ = 0, spin_ = 0;
};

// Preserve short edges across a host poll, even if the rest pose is already
// back in the queue. One physical stroke must never feed two rackets.
class Motion {
public:
    void Observe(const court_check::WiimoteSample& report, const court_check::RemoteAccel& rest) {
        const auto pressed = report.buttons & ~previous_;
        previous_ = report.buttons;
        pending_.pressed |= pressed;
        pending_.toss |= (pressed & 0x0800) != 0;
        pending_.home |= (pressed & 0x8000) != 0;
        pending_.pause |= (pressed & 0x0010) != 0;
        if (!report.has_accel) return;
        const auto delta = court_check::AccelDelta(report.accel, rest);
        if (delta <= court_check::rest_tolerance) {
            armed_ = true;
            return;
        }
        if (delta < 32) return;
        const int dx = report.accel[0] - rest[0];
        const int dz = report.accel[2] - rest[2];
        // Start the animation at the first threshold crossing. Real swings
        // build up over multiple reports, which can span several game ticks.
        // Follow power and spin without a second swing or changing hands.
        const bool onset = armed_;
        if (onset) {
            armed_ = false;
            peak_ = 0;
            arc_ = {};
            stroke_ = Stroke{dx < 0, 0, 0, ++sequence_};
        }
        const auto spin = arc_.Add(dx, dz);
        if (delta <= peak_ && stroke_.spin == spin) return;
        if (delta > peak_) {
            peak_ = delta;
            stroke_.power = std::clamp((peak_ - 32) / 64.f, 0.f, 1.f);
            stroke_.lift = std::clamp(0.35f + dz / 128.f, 0.f, 1.f);
        }
        stroke_.spin = spin;
        if (pending_.swing) {
            if (pending_.swing->sequence == sequence_) pending_.swing = stroke_;
        } else if (onset) {
            pending_.swing = stroke_;
        } else {
            pending_.follow_through = stroke_;
        }
    }

    Controls Take() {
        const auto result = pending_;
        pending_ = {};
        return result;
    }

    bool Armed() const { return armed_; }

    void Recenter() {
        // Keep the button state. Holding a button while the new rest pose
        // settles must not create another press.
        armed_ = true;
        peak_ = 0;
        pending_.swing.reset();
        pending_.follow_through.reset();
    }

private:
    uint16_t previous_ = 0;
    bool armed_ = true;
    SwingArc arc_;
    Stroke stroke_{};
    int peak_ = 0;
    unsigned sequence_ = 0;
    Controls pending_;
};

// The optional warm-up consumes the same edges as Controller(). Returning
// to setup discards the practice strokes, keeping each person's rest pose.
struct SwingCheck {
    unsigned swings = 0;
    bool armed = true;
    std::optional<Stroke> last;
    std::optional<court_check::RestCalibration> calibration;
    court_check::Clock::time_point started{};

    void Update(const Controls& input, Motion& motion, std::span<const court_check::WiimoteSample> reports,
                court_check::RemoteAccel& rest, court_check::Clock::time_point now) {
        if (input.pressed & 0x0400) calibration.emplace(); // B
        if (calibration) {
            for (const auto& report : reports) calibration->Observe(report, now);
            if (const auto pose = calibration->Pose(now)) {
                rest = *pose;
                motion.Recenter();
                *this = {};
            }
            return;
        }
        armed = motion.Armed();
        if (input.swing) {
            last = input.swing;
            ++swings;
            started = now;
        }
        // Match the eight-tick peak window at the target 60 Hz.
        if (input.follow_through && last && input.follow_through->sequence == last->sequence &&
            now - started <= std::chrono::milliseconds{133})
            last = input.follow_through;
    }
};

} // namespace six
