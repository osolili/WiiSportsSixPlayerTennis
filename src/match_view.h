#pragma once

#include "court.h"
#include "stroke.h"
#include "tennis/match_mod.h"

namespace six {

enum class Screen { Connect, Claim, Calibrate, MatchMenu, Practice, Loading, Play, Pause, Results };

struct Marker {
    float x = 0, y = 0;
    bool visible = false;
};

// A copy of the public match information. Drawing does not access the
// translated guest's memory or consume controller reports.
struct MatchView {
    Screen screen = Screen::Loading;
    sportscompiled::tennis::mod::Setup step = sportscompiled::tennis::mod::Setup::Startup;
    sportscompiled::tennis::MatchState score;
    unsigned best_of = 1;
    unsigned players = 6;
    bool rotating = false;
    bool split = false;
    bool scripted = false;
    bool show_fps = false;
    double fps = 0;
    bool conflict = false;
    bool release = false;
    bool can_claim = false;
    unsigned connected = 0;
    unsigned next_seat = 0;
    std::array<bool, 6> assigned{};
    std::array<bool, 6> ready{};
    std::array<SwingCheck, 6> practice{};
    std::array<unsigned, 6> returns{};
    std::array<bool, 6> swinging{};
    std::array<unsigned, 6> positions{};
    std::array<Marker, 6> markers{};
    std::optional<unsigned> server;
    unsigned toss_age = 0;
    unsigned shots = 0;
    unsigned longest = 0;
    bool play_again = false;

    bool Computer(unsigned seat) const { return seat >= players; }

    // A controller keeps its player number and LEDs when switching sides.
    // List the player numbers (zero based) by starting position on court.
    constexpr bool CanSplit() const { return players >= 2 && players <= 4; }
    constexpr std::array<unsigned, 6> Lineup() const {
        if (split) {
            switch (players) {
            case 2: return {0, 3, 2, 1, 4, 5}; // One at each net position.
            case 3: return {0, 3, 1, 2, 4, 5}; // Player 2 can serve for Red.
            case 4: return {0, 4, 1, 2, 5, 3}; // Both teams have a human server.
            }
        }
        return {0, 1, 2, 3, 4, 5};
    }
    constexpr unsigned PlayerAt(unsigned team, Depth depth, unsigned rotations) const {
        return Lineup()[SeatAt(team, depth, rotations)];
    }
    constexpr unsigned StartingPosition(unsigned player) const {
        const auto order = Lineup();
        return std::find(order.begin(), order.end(), player) - order.begin();
    }

    void ChooseFormat(uint16_t pressed) {
        if ((pressed & 3) == 1) best_of = best_of == 1 ? 5 : best_of - 2;
        if ((pressed & 3) == 2) best_of = best_of == 5 ? 1 : best_of + 2;
        if (pressed & 0x0200) rotating = !rotating;
        if (pressed & 0x0100) show_fps = !show_fps;
        if ((pressed & 0x0400) && CanSplit()) split = !split;
    }
};

} // namespace six

namespace sportscompiled::tennis::mod {
const six::MatchView& View();
}
