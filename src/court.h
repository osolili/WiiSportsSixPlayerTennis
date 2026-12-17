#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>

namespace six {

enum class Depth : unsigned { Front, Middle, Back };
constexpr std::array seats{"red-front", "red-middle", "red-back",
                           "blue-front", "blue-middle", "blue-back"};
constexpr unsigned Index(unsigned team, Depth depth) {
    return team * 3 + static_cast<unsigned>(depth);
}

// Seats, Wii Remotes and player models stay together. With rotation enabled,
// move front to middle, middle to back and back to front after each point.
constexpr unsigned SeatAt(unsigned team, Depth depth, unsigned rotations) {
    return team * 3 + (static_cast<unsigned>(depth) + 3 - rotations % 3) % 3;
}

struct Band {
    float near, home, far;
};

// Distances from the net in the player's local coordinates. These bounds
// control running only. The original game judges the service box and lines.
constexpr Band Zone(Depth depth) {
    switch (depth) {
    case Depth::Front:  return {8, 25, 33};
    case Depth::Middle: return {65, 72, 94};
    case Depth::Back:   return {105, 125, 170};
    }
    return {};
}

// Split the space between teammates as they recover. Stay a little
// closer to the net player's side, leaving a clear view of the baseline.
// Bound the fallback only. Chasing a live shot uses the full court.
constexpr float MiddleRecoveryX(float front, float back) {
    return std::clamp(0.55f * front + 0.45f * back, -25.f, 25.f);
}

struct Prediction {
    float x, y, depth, tick;
};

// Use the flight over the net and the eventual contact point, independent
// of which gesture was attempted. A serve or a low passing shot cannot
// satisfy the scripted lob check.
constexpr bool DeepLob(unsigned hits, Depth receiver, float net_height, float depth) {
    return hits > 1 && receiver == Depth::Back && net_height >= 30 && depth >= 95;
}

// Predictions already include the game's lateral forehand/backhand offset.
// Prefer a reachable contact near home. As the ball passes, the next deeper
// player can still reach their own sample even if a teammate swung and missed.
inline std::optional<size_t> Intercept(Depth depth, std::span<const Prediction> path,
                                        float x, float z, float elapsed) {
    const Band zone = Zone(depth);
    constexpr float speed = 0.25f; // movement units per prediction tick
    std::optional<size_t> best;
    float best_cost = 0;
    for (size_t i = 0; i < path.size(); ++i) {
        const auto& p = path[i];
        if (p.tick <= elapsed || p.depth < zone.near || p.depth > zone.far ||
            p.y < 0 || p.y > 20) continue;
        const float dx = p.x - x, dz = p.depth - z;
        const float deficit = std::max(0.0f, std::sqrt(dx * dx + dz * dz) - (p.tick - elapsed) * speed);
        const float cost = 4 * deficit + std::abs(p.depth - zone.home);
        if (!best || cost < best_cost) {
            best = i;
            best_cost = cost;
        }
    }
    return best;
}

} // namespace six
