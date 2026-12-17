#include "court.h"
#include "match_view.h"
#include "stroke.h"

#include <cassert>

using namespace six;
using court_check::WiimoteSample;
using sportscompiled::probe::kRestAccel;

void TestPositions() {
    static_assert(Index(0, Depth::Front) == 0);
    static_assert(Index(0, Depth::Back) == 2);
    static_assert(Index(1, Depth::Middle) == 4);
    static_assert(Index(1, Depth::Back) == 5);
    static_assert(SeatAt(0, Depth::Back, 1) == 1);
    static_assert(SeatAt(1, Depth::Front, 1) == 5);
    for (unsigned team = 0; team < 2; ++team) {
        std::array<bool, 6> served{};
        for (unsigned rotation = 0; rotation < 3; ++rotation) {
            std::array<bool, 6> taken{};
            for (Depth depth : {Depth::Front, Depth::Middle, Depth::Back}) {
                const auto index = SeatAt(team, depth, rotation);
                assert(index / 3 == team && !taken[index]);
                assert(SeatAt(team, depth, rotation + 3) == index);
                taken[index] = true;
                if (depth == Depth::Back) {
                    assert(!served[index]);
                    served[index] = true;
                }
            }
        }
    }
    static_assert(Zone(Depth::Front).far + 32 <= Zone(Depth::Middle).near);
    static_assert(Zone(Depth::Middle).far < Zone(Depth::Back).near);
    static_assert(MiddleRecoveryX(-25, 25) == -2.5f);
    static_assert(MiddleRecoveryX(25, -25) == 2.5f);
    static_assert(MiddleRecoveryX(-44, -30) == -25.f);
    static_assert(MiddleRecoveryX(45, 38) == 25.f);
    const std::array path{
        Prediction{-20, 12, 22, 20},
        Prediction{17, 11, 76, 140},
        Prediction{29, 9, 129, 240},
    };
    // A missed volley leaves the later samples available to both teammates.
    assert(Intercept(Depth::Front, path, -20, 25, 0) == 0);
    assert(!Intercept(Depth::Front, path, -20, 25, 20));
    assert(Intercept(Depth::Middle, path, 0, 76, 20) == 1);
    assert(Intercept(Depth::Back, path, 20, 125, 140) == 2);
    assert(!Intercept(Depth::Back, path, 20, 125, 240));
    assert(!Intercept(Depth::Middle, {}, 0, 76, 1));

    // A lob goes over both shallower players. A reachable deep shot wins
    // over an unreachably wide prediction at the ideal depth.
    const std::array lob{
        Prediction{0, 28, 22, 20},
        Prediction{0, 25, 75, 80},
        Prediction{65, 8, 125, 140},
        Prediction{15, 7, 140, 156},
    };
    assert(!Intercept(Depth::Front, lob, 0, 25, 0));
    assert(!Intercept(Depth::Middle, lob, 0, 76, 0));
    assert(Intercept(Depth::Back, lob, 15, 125, 80) == 3);
    const std::array tie{Prediction{4, 9, 76, 90}, Prediction{4, 9, 76, 100}};
    assert(Intercept(Depth::Middle, tie, 4, 76, 0) == 0);
}

void TestMotion() {
    static_assert(DeepLob(2, Depth::Back, 30, 95));
    static_assert(!DeepLob(1, Depth::Back, 35, 117));
    static_assert(!DeepLob(3, Depth::Back, 29, 120));
    static_assert(!DeepLob(4, Depth::Middle, 32, 99));
    static_assert(!DeepLob(5, Depth::Back, 37, 94));
    std::array<Motion, 6> input;
    const WiimoteSample rest{.accel = kRestAccel, .has_accel = true};
    const WiimoteSample right{.accel = {160, 128, 154}, .has_accel = true};
    const WiimoteSample left{.accel = {8, 128, 170}, .has_accel = true};
    for (unsigned i = 0; i < input.size(); ++i) {
        input[i].Observe(rest, kRestAccel);
        input[i].Observe(i & 1 ? left : right, kRestAccel);
        input[i].Observe(rest, kRestAccel);
    }
    for (unsigned i = 0; i < input.size(); ++i) {
        const auto controls = input[i].Take();
        assert(controls.swing && !controls.toss);
        assert(controls.swing->backhand == bool(i & 1));
        assert(controls.swing->power == (i & 1 ? 1.f : 0.f));
        assert(!input[i].Take().swing);
    }

    // A gradual acceleration should have the same strength whether the
    // 100 Hz reports straddle a game tick or arrive in the same poll.
    Motion gradual;
    gradual.Observe(right, kRestAccel);
    const auto onset = gradual.Take();
    assert(onset.swing && !onset.follow_through && onset.swing->power == 0);
    gradual.Observe(left, kRestAccel);
    const auto follow = gradual.Take();
    assert(!follow.swing && follow.follow_through && follow.follow_through->power == 1);
    assert(!follow.follow_through->backhand && follow.follow_through->sequence == onset.swing->sequence);
    gradual.Observe(right, kRestAccel);
    assert(!gradual.Take().follow_through);
    gradual.Observe(rest, kRestAccel);
    gradual.Observe(right, kRestAccel);
    gradual.Observe(left, kRestAccel);
    const auto batched = gradual.Take();
    assert(batched.swing && !batched.follow_through && batched.swing->power == follow.follow_through->power);
    assert(batched.swing->lift == follow.follow_through->lift && !batched.swing->backhand);
    assert(batched.swing->sequence != onset.swing->sequence);

    auto& last = input.back();
    last.Observe(WiimoteSample{.buttons = 0x0010}, kRestAccel);
    assert(last.Take().pause);
    last.Observe(WiimoteSample{.buttons = 0x0010}, kRestAccel);
    assert(!last.Take().pause);
    last.Observe(WiimoteSample{.buttons = 0x8000}, kRestAccel);
    assert(last.Take().home);
    last.Observe(WiimoteSample{.buttons = 0x0800}, kRestAccel);
    assert(last.Take().toss);
    last.Observe(WiimoteSample{.buttons = 0x0800}, kRestAccel);
    assert(!last.Take().toss);
    last.Observe(rest, kRestAccel);
    last.Observe(right, kRestAccel);
    assert(last.Take().swing);
    last.Observe(left, kRestAccel);
    assert(!last.Take().swing);
    last.Observe(WiimoteSample{.accel = {141, 128, 154}, .has_accel = true}, kRestAccel);
    last.Observe(left, kRestAccel);
    assert(!last.Take().swing);
    last.Observe(WiimoteSample{.accel = {140, 128, 154}, .has_accel = true}, kRestAccel);
    last.Observe(left, kRestAccel);
    assert(last.Take().swing);
    for (auto& remote : input) {
        const auto controls = remote.Take();
        assert(!controls.toss && !controls.swing);
    }
}

void TestSpin() {
    // A straight swing, including a little jitter on either side of the
    // -pi/+pi seam, stays flat. Repeated samples are a single impulse.
    SwingArc straight;
    for (int z : {0, 3, -2, 1, -3, -3, 0}) assert(straight.Add(-80, z) == 0);
    SwingArc impulse;
    for (int i = 0; i < 10; ++i) assert(impulse.Add(84, 12) == 0);
    SwingArc soft;
    soft.Add(40, 0);
    soft.Add(32, 18);
    assert(soft.Add(16, 32) == 0);

    for (int hand : {-1, 1}) {
        Motion motion;
        const auto sample = [&](int x, int z) {
            auto accel = kRestAccel;
            accel[0] += hand * x;
            accel[2] += z;
            motion.Observe({.accel = accel, .has_accel = true}, kRestAccel);
        };
        sample(84, 0);
        sample(72, 32);
        sample(60, 52);
        const auto slice = motion.Take();
        assert(slice.swing && slice.swing->spin == -1 && slice.swing->backhand == (hand < 0));
        assert(!slice.follow_through);
        sample(0, 0);
        sample(84, 0);
        const auto start = motion.Take();
        assert(start.swing && start.swing->spin == 0);
        sample(0, 72);
        sample(-70, 0);
        sample(0, -65);
        sample(55, 0);
        const auto end = motion.Take();
        assert(!end.swing && end.follow_through && end.follow_through->spin == 1);
        assert(end.follow_through->sequence == start.swing->sequence);
        assert(end.follow_through->backhand == (hand < 0));
        assert(end.follow_through->power == start.swing->power);
        assert(end.follow_through->lift == start.swing->lift);
        sample(0, 0);
        sample(56, 0);
        assert(motion.Take().swing->spin == 0);
    }
}

void TestSwingCheck() {
    Motion motion;
    SwingCheck check;
    auto rest = kRestAccel;
    const auto sample = [&](int ms, unsigned x, uint16_t buttons = 0) {
        const WiimoteSample report{.buttons = buttons, .accel = {static_cast<uint8_t>(x), 128, 154},
                                     .has_accel = true};
        motion.Observe(report, rest);
        check.Update(motion.Take(), motion, {&report, 1}, rest,
                     court_check::Clock::time_point{} + std::chrono::milliseconds{ms});
    };
    sample(0, 160);
    assert(check.swings == 1 && !check.armed && !check.last->backhand);
    sample(100, 192);
    assert(check.swings == 1 && check.last->power == .5f);
    sample(150, 255);
    assert(check.swings == 1 && check.last->power == .5f);
    sample(160, 128);
    assert(check.armed);
    sample(180, 48);
    assert(check.swings == 2 && check.last->backhand);
    sample(200, 164, 0x0400);
    sample(300, 164, 0x0400);
    sample(400, 164);
    sample(500, 164);
    assert(check.calibration && rest == kRestAccel);
    sample(600, 164);
    assert(!check.calibration && !check.last && check.armed && check.swings == 0);
    assert(rest[0] == 164 && !motion.Take().swing);
    sample(610, 164);
    assert(check.swings == 0);
    sample(630, 96);
    assert(check.swings == 1 && check.last->backhand);
}

void TestMatchMenu() {
    MatchView view;
    Motion input;
    const WiimoteSample left{.buttons = 1};
    input.Observe(left, kRestAccel);
    input.Observe(left, kRestAccel);
    view.ChooseFormat(input.Take().pressed);
    assert(view.best_of == 5);
    input.Observe(left, kRestAccel);
    view.ChooseFormat(input.Take().pressed);
    assert(view.best_of == 5); // held
    input.Observe({}, kRestAccel);
    input.Observe(left, kRestAccel);
    view.ChooseFormat(input.Take().pressed);
    assert(view.best_of == 3);
    view.ChooseFormat(3);
    assert(view.best_of == 3);
    view.ChooseFormat(2);
    view.ChooseFormat(2);
    assert(view.best_of == 1);
    view.ChooseFormat(0x0200);
    assert(view.rotating && !view.show_fps);
    view.ChooseFormat(0x0100);
    assert(view.rotating && view.show_fps);
}

int main() {
    TestPositions();
    TestMotion();
    TestSpin();
    TestSwingCheck();
    TestMatchMenu();
}
