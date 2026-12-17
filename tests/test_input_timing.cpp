#include "input_timing.h"

#include <cassert>

int main() {
    using namespace std::chrono_literals;
    six::InputTiming t{};
    const six::InputTiming::Clock::time_point start{};
    t.Observe(start, 1, 32);
    t.Observe(start + 17ms, 2, 2);
    t.Observe(start + 33ms, 3, 1);
    assert(t.active == 33ms && t.reports == 3);
    assert(t.longest == 17ms && t.gap_polls == 1 && t.gap_frame == 2);

    // A silent controller while the game continues polling.
    for (int i = 1; i <= 5; ++i) t.Observe(start + 33ms + i * 20ms, 3 + i, 0);
    assert(t.over_100ms == 0);
    t.Observe(start + 153ms, 9, 0);
    t.Observe(start + 173ms, 10, 4);
    assert(t.over_100ms == 1 && t.longest == 140ms && t.gap_polls == 7);
    assert(t.gap_frame == 10 && t.longest_poll == 20ms && t.reports == 7);

    // A pause, then a stalled game with reports available on the next read.
    t.Break();
    t.Observe(start + 5s, 11, 32);
    assert(t.active == 173ms && t.reports == 7 && t.over_100ms == 1);
    t.Observe(start + 5200ms, 12, 13);
    assert(t.active == 373ms && t.reports == 20 && t.over_100ms == 2);
    assert(t.longest == 200ms && t.gap_polls == 1 && t.longest_poll == 200ms);
    assert(t.gap_frame == 12);
}
