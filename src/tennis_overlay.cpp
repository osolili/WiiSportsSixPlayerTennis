#include "match_view.h"
#include "startup_probe/wiimote_linux.h"

#include <aurora/imgui.h>

#include <cmath>
#include <cstdio>
#include <unistd.h>

namespace sportscompiled::tennis::mod {
namespace {
using namespace six;

constexpr ImU32 ink = IM_COL32(13, 34, 53, 255);
constexpr ImU32 panel = IM_COL32(22, 49, 74, 255);
constexpr ImU32 muted = IM_COL32(170, 199, 215, 255);
constexpr ImU32 white = IM_COL32(252, 253, 255, 255);
constexpr ImU32 lime = IM_COL32(212, 248, 79, 255);
constexpr ImU32 mint = IM_COL32(101, 234, 192, 255);
constexpr ImU32 colors[]{IM_COL32(208, 47, 73, 255), IM_COL32(21, 101, 208, 255)};
constexpr const char* teams[]{"Red", "Blue"};
constexpr const char* labels[]{"Front", "Middle", "Back"};

// Logical television coordinates. Recompute the safe area every frame so
// the prompts stay on the court after a resize or a change of display DPI.
struct Canvas {
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    ImVec2 size = ImGui::GetIO().DisplaySize;
    float scale = std::min(size.x / 640, size.y / 480);
    ImVec2 origin{(size.x - 640 * scale) / 2, (size.y - 480 * scale) / 2};

    ImVec2 At(float x, float y) const { return {origin.x + scale * x, origin.y + scale * y}; }
    void Box(float x, float y, float w, float h, ImU32 color, float rounding = 0) const {
        draw->AddRectFilled(At(x, y), At(x + w, y + h), color, rounding * scale);
    }
    void Line(float x, float y, float u, float v, ImU32 color, float width = 1) const {
        draw->AddLine(At(x,y), At(u,v), color, scale * width);
    }
    void Text(float x, float y, float height, ImU32 color, const char* label,
              float anchor = 0.5f) const {
        auto* font = ImGui::GetFont();
        const float pixels = height * scale;
        const auto width = font->CalcTextSizeA(pixels, 10000, 0, label).x;
        auto pos = At(x, y);
        pos.x = std::round(pos.x - width * anchor);
        pos.y = std::round(pos.y - pixels * 0.5f);
        draw->AddText(font, pixels, pos, color, label);
    }
    void Ball(float x, float y, float radius) const {
        draw->AddCircleFilled(At(x, y), radius * scale, lime, 32);
        for (int side : {-1, 1}) {
            const float dx = side * radius;
            draw->AddBezierCubic(At(x + dx * .6f, y - radius * .8f),
                                 At(x + dx * .08f, y - radius * .35f),
                                 At(x + dx * .08f, y + radius * .35f),
                                 At(x + dx * .6f, y + radius * .8f), ink, radius * scale * .12f);
        }
    }
    void Leds(float x, float y, unsigned seat) const {
        Box(x - 26, y - 10, 52, 20, ink, 6);
        for (unsigned i = 0; i < 4; ++i) {
            const bool on = (probe::kPlayerLeds[seat] & (0x10 << i)) != 0;
            Box(x - 19 + 10 * i, y - 3.5f, 7, 7, on ? IM_COL32(75, 201, 255, 255) :
                                                    IM_COL32(56, 78, 96, 255), 1);
        }
    }
    void Controller(float x, float y, unsigned seat, const MatchView& v) const {
        if (!v.Computer(seat)) return Leds(x, y, seat);
        Box(x - 26, y - 10, 52, 20, ink, 6);
        Text(x, y, 15, muted, "CPU");
    }
};

const char* Format(const MatchView& view) {
    return view.best_of == 1 ? "Single game" : view.best_of == 3 ? "Best of 3" : "Best of 5";
}

void Practice(const Canvas& c, const MatchView& v) {
    unsigned tested = 0;
    char text[64];
    for (unsigned slot = 0; slot < v.practice.size(); ++slot) {
        const auto i = v.Lineup()[slot];
        const auto& check = v.practice[i];
        const auto team = slot / 3;
        const float x = 28 + 302 * team, y = 122 + 81 * (slot % 3);
        const bool active = !check.calibration && check.last.has_value();
        const auto accent = check.calibration || !check.armed ? lime : mint;
        if (active) ++tested;
        c.Box(x, y, 282, 73, panel, 10);
        c.draw->AddCircleFilled(c.At(x + 24, y + 22), 13 * c.scale, colors[team], 24);
        std::snprintf(text, sizeof(text), "%u", i + 1);
        c.Text(x + 24, y + 22, 17, white, text);
        c.Controller(x + 74, y + 22, i, v);
        if (v.Computer(i)) {
            c.Text(x + 266, y + 22, 17, muted, labels[slot % 3], 1);
            c.Text(x + 14, y + 52, 16, muted, "Computer player", 0);
            continue;
        }
        const char* status = check.calibration ? "Hold still" : !check.armed ? "Return to rest" : "Ready";
        c.Text(x + 266, y + 22, 17, accent, status, 1);
        if (active) {
            std::snprintf(text, sizeof(text), "%s   %.0f%%",
                          check.last->backhand ? "Backhand" : "Forehand", 100.f * check.last->power);
            c.Text(x + 14, y + 52, 17, white, text, 0);
            if (check.last->spin != 0)
                std::snprintf(text, sizeof(text), "%s", check.last->spin < 0 ? "Slice" : "Topspin");
            else
                std::snprintf(text, sizeof(text), "%u %s", check.swings, check.swings == 1 ? "swing" : "swings");
            c.Text(x + 266, y + 52, 16, muted, text, 1);
        } else {
            c.Text(x + 14, y + 52, 16, muted, check.calibration ? "Release B and hold still" : "Try a swing", 0);
        }
    }
    std::snprintf(text, sizeof(text), "%u of %u tested", tested, v.players);
    c.Text(527, 42, 18, tested == v.players ? mint : white, text);
    c.Text(320, 89, 23, white, "Swing, then return to your starting grip");
    c.Box(122, 387, 396, 42, lime, 21);
    c.Text(320, 408, 19, ink, "Player 1    +   Back to match setup");
    c.Text(320, 453, 16, muted, "B   Reset your grip          HOME   Quit");
}

void Board(const Canvas& c, const MatchView& v) {
    c.draw->AddRectFilled({0, 0}, c.size, ink);
    // Court lines at the edge of the board leave a solid background for type.
    constexpr auto stripe = IM_COL32(34, 78, 92, 255);
    for (int x : {-50, 100, 410, 560}) c.Line(x, 480, x + 130, 0, stripe, 2);
    c.Line(-100, 382, 740, 382, stripe, 2);
    if (v.screen != Screen::MatchMenu && v.screen != Screen::Practice)
        c.Line(-100, 96, 740, 96, stripe, 2);
    c.Ball(43, 42, 15);
    c.Text(70, 42, 24, white, "TENNIS    3 v 3", 0);
    c.Box(441, 26, 172, 32, panel, 16);
    if (v.screen == Screen::Practice) return Practice(c, v);
    c.Text(527, 42, 18, white, Format(v));

    if (v.screen == Screen::MatchMenu) {
        c.Leds(160, 96, 0);
        c.Text(338, 96, 22, white, "Player 1   /   Match setup");
        for (unsigned i = 0; i < 3; ++i) {
            const float x = 40 + 190 * i;
            const bool selected = v.best_of == 1 + i * 2;
            c.Box(x, 139, 180, 56, selected ? lime : panel, 10);
            c.Text(x + 90, 167, 20, selected ? ink : white,
                   i == 0 ? "Single game" : i == 1 ? "Best of 3" : "Best of 5");
        }
        c.Text(320, 218, 16, muted, "Press left or right on the D-pad");
        const unsigned rows = v.CanSplit() ? 3 : 2;
        for (unsigned i = 0; i < rows; ++i) {
            const float y = v.CanSplit() ? 256 + i * 47 : 270 + i * 59;
            const float height = v.CanSplit() ? 41 : 50;
            c.Box(40, y - height / 2, 560, height, panel, 9);
            c.draw->AddCircleFilled(c.At(71, y), 14 * c.scale, white, 24);
            c.Text(71, y, 17, ink, i == 2 ? "B" : i ? "2" : "1");
            if (i == 2) {
                c.Text(101, y, 18, white, "Change teams", 0);
                for (unsigned team = 0; team < 2; ++team) {
                    const float x = 308 + 142 * team;
                    char text[32];
                    int n = std::snprintf(text, sizeof(text), "%s ", teams[team]);
                    const int first = n;
                    for (unsigned p = 0; p < v.players; ++p) {
                        if (v.StartingPosition(p) / 3 == team)
                            n += std::snprintf(text + n, sizeof(text) - n, " %u", p + 1);
                    }
                    if (n == first) std::snprintf(text + n, sizeof(text) - n, " CPU");
                    c.Box(x, y - 15, 134, 30, colors[team], 7);
                    c.Text(x + 67, y, 17, white, text);
                }
                continue;
            }
            const bool enabled = i == 0 ? v.rotating : v.show_fps;
            c.Text(101, y, 18, white, i ? "Show FPS" : "Rotate after each point", 0);
            c.Text(570, y, 18, enabled ? mint : muted, enabled ? "On" : "Off", 1);
        }
        c.Box(40, 381, 270, 46, panel, 23);
        c.Text(175, 404, 20, white, "+   Check swings");
        c.Box(330, 381, 270, 46, lime, 23);
        c.Text(465, 404, 21, ink, "A   Start match");
        char players[64];
        std::snprintf(players, sizeof(players), "%u %s     /     %u CPU          HOME   Quit",
                      v.players, v.players == 1 ? "remote" : "remotes", 6 - v.players);
        c.Text(320, 452, 16, muted, v.players == 6 ? "HOME   Quit" : players);
        return;
    }

    const bool results = v.screen == Screen::Results;
    const bool connecting = v.screen == Screen::Connect;
    const bool paused = v.screen == Screen::Pause;
    const bool claiming = v.screen == Screen::Claim || (paused && v.next_seat < v.ready.size());
    const bool ready = std::all_of(v.ready.begin(), v.ready.end(), [](bool r) { return r; });
    const bool calm = v.screen == Screen::Calibrate;
    const auto next = v.next_seat;
    char text[96]{};
    if (connecting) {
        std::snprintf(text, sizeof(text), "%u of %u connected", v.connected, v.players);
    } else if (results) {
        const auto red = v.best_of == 1 ? v.score.team0_points : v.score.team0_games;
        const auto blue = v.best_of == 1 ? v.score.team1_points : v.score.team1_games;
        std::snprintf(text, sizeof(text), "%s wins    %u - %u",
                      teams[v.score.team1_games > v.score.team0_games],
                      std::max(red, blue), std::min(red, blue));
    } else if (claiming && v.release) {
        std::snprintf(text, sizeof(text), "Release A + B");
    } else if (paused && claiming) {
        std::snprintf(text, sizeof(text), v.can_claim ? "Player %u, press A + B" :
                      "Reconnect player %u", next + 1);
    } else if (paused) {
        std::snprintf(text, sizeof(text), "%s", ready ? "Match paused" : "Hold the remote still");
    } else if (claiming) {
        std::snprintf(text, sizeof(text), "%s %s, press A + B", teams[next / 3], labels[next % 3]);
    }
    c.Box(94, 73, 452, 46, ink, 22);
    c.Text(320, 96, 30, lime, calm ? "Hold your remotes still" :
           v.screen == Screen::Loading ? "Getting the court ready" : text);

    for (unsigned team = 0; team < 2; ++team) {
        const float x = 28 + 302 * team;
        c.Box(x, 142, 282, 44, colors[team], 10);
        c.Text(x + 18, 164, 23, white, team == 0 ? "RED" : "BLUE", 0);
        const auto first = team * 3;
        const auto order = v.Lineup();
        const auto team_returns = v.returns[order[first]] + v.returns[order[first + 1]] + v.returns[order[first + 2]];
        if (results)
            std::snprintf(text, sizeof(text), "%u %s", team_returns, team_returns == 1 ? "RETURN" : "RETURNS");
        c.Text(x + 264, 164, 16, white, results ? text : team == 0 ? "NEAR COURT" : "FAR COURT", 1);
        for (unsigned row = 0; row < 3; ++row) {
            // A pause shows the current formation. Totals at the end of
            // a rotating match always belong to the numbered player.
            const unsigned i = paused && v.server ? v.positions[first + row] : order[first + row];
            const auto y = 194 + row * 57;
            const bool focus = claiming && i == next;
            const bool waiting = paused || calm ? !v.ready[i] : (claiming || connecting) && !v.assigned[i];
            c.Box(x, y, 282, 50, focus ? lime : panel, 9);
            c.Controller(x + 38, y + 25, i, v);
            if (results && v.rotating) std::snprintf(text, sizeof(text), "Player %u", i + 1);
            else std::snprintf(text, sizeof(text), "%u  %s", i + 1, labels[row]);
            c.Text(x + 78, y + 25, 19, focus ? ink : waiting ? muted : white, text, 0);
            if (results) {
                std::snprintf(text, sizeof(text), "%u %s", v.returns[i],
                              v.returns[i] == 1 ? "return" : "returns");
            }
            const char* state = "Ready";
            if (results) state = text;
            else if (focus) state = paused && !v.can_claim ? "Lost" : v.release ? "Release" : "A + B";
            else if (waiting) state = calm || paused ? "Waiting" : "Open";
            else if (!paused && !v.Computer(i) && (claiming || connecting)) state = "Taken";
            c.Text(x + 269, y + 25, 16, focus ? ink : waiting ? muted : mint, state, 1);
        }
    }
    const char* prompt = v.rotating ? "Rotate one position after each point" :
                                      "Keep your position for the match";
    if (connecting) prompt = "Connect your Wii Remotes in Bluetooth settings";
    if (calm) prompt = "Release A + B and hold your starting pose";
    if (paused) prompt = ready ? "+   Resume          HOME   Quit" :
                                 "Release A + B to finish calibration";
    if (claiming) prompt = v.conflict ? "Release the buttons and try one at a time" :
                           v.release ? "Let go, then press A + B together" :
                           paused ? "Use a reconnected remote to rejoin" :
                                    "Take turns, one remote per position";
    if (results) prompt = v.play_again ? "Starting a rematch" :
                          v.scripted ? "Match complete" : "A   Play again          HOME   Quit";
    c.Text(320, 415, 21, white, prompt);
    if (v.screen == Screen::Loading) {
        constexpr const char* steps[]{"Starting up", "Opening the title", "Selecting Tennis",
                                      "Choosing players", "Loading court"};
        const auto current = static_cast<unsigned>(v.step);
        for (unsigned step = 0; step < std::size(steps); ++step)
            c.Box(144 + step * 22, 445, 17, 7, step <= current ? mint : panel, 3);
        c.Text(267, 448, 16, muted, steps[current], 0);
        c.Text(497, 448, 16, muted, v.scripted ? "Test" : "HOME   Quit", 1);
        return;
    }
    if (results) {
        std::snprintf(text, sizeof(text), "Longest rally   %u %s     /     Returns exclude serves",
                      v.longest, v.longest == 1 ? "shot" : "shots");
    }
    c.Text(320, 448, 16, muted, connecting ? "Waiting for paired remotes    /    HOME to quit" :
           paused ? "Your score and positions are saved for this match" :
           results ? text :
           v.scripted ? "Scripted match" : "The blue lights identify your remote");
}

const char* Points(unsigned own, unsigned other) {
    constexpr const char* regular[]{"0", "15", "30", "40"};
    if (own <= 3) return regular[own];
    if (own == other) return "40";
    if (own < other) return "40";
    return own == other + 1 ? "AD" : "G";
}

void CourtHud(const Canvas& c, const MatchView& v) {
    const auto& s = v.score;
    const unsigned points[]{s.team0_points, s.team1_points};
    const unsigned games[]{s.team0_games, s.team1_games};
    char text[64]{};
    c.Box(14, 9, 612, 33, IM_COL32(12, 29, 48, 235), 9);
    for (unsigned team = 0; team < 2; ++team) {
        const float x = team ? 327 : 16;
        const float badge = team ? x + 222 : x;
        c.Box(badge, 11, 75, 29, colors[team], 7);
        c.Text(badge + 37, 25.5f, 17, white, team ? "BLUE" : "RED");
        for (unsigned row = 0; row < 3; ++row) {
            const auto seat = v.positions[team * 3 + row];
            const float center = x + (team ? 110 : 103) + 42 * row;
            const bool server = v.server == seat && s.phase <= 8;
            const bool swing = v.swinging[seat] && s.in_play;
            if (server || swing) c.Box(center - 19, 14, 38, 23, swing ? mint : lime, 6);
            std::snprintf(text, sizeof(text), "%c %u", labels[row][0], seat + 1);
            c.Text(center, 25.5f, 16, server || swing ? ink : white, text);
        }
        if (v.best_of > 1) {
            std::snprintf(text, sizeof(text), "%u", games[team]);
            c.Text(x + (team ? 62 : 235), 25.5f, 17, mint, text);
        }
        c.Text(x + (team ? 25 : 272), 25.5f, 23, white, Points(points[team], points[team ^ 1]));
    }
    c.Line(320, 18, 320, 33, muted);
    if (v.show_fps && s.in_play && v.fps > 0) {
        std::snprintf(text, sizeof(text), "%.1f FPS", v.fps);
        c.Box(512, 421, 112, 30, IM_COL32(12, 29, 48, 225), 15);
        c.Text(568, 436, 16, white, text);
    }
    if (s.phase == 9 && v.shots >= 2) {
        c.Box(16, 421, 118, 30, IM_COL32(12, 29, 48, 225), 15);
        c.Ball(33, 436, 8);
        c.Text(49, 436, 15, white, "Rally", 0);
        std::snprintf(text, sizeof(text), "%u", v.shots);
        c.Text(121, 436, 18, lime, text, 1);
    }
    if (s.phase == 8 && v.server) {
        if (!v.toss_age) {
            // The game presents 640 x 456, letterboxed on a 4:3 screen.
            // Follow the visible image while keeping text in the safe area.
            const float ratio = std::min(c.size.x / 640, c.size.y / 456) / c.scale;
            for (unsigned zone = 0; zone < v.positions.size(); ++zone) {
                const auto seat = v.positions[zone];
                const auto marker = v.markers[seat];
                if (!marker.visible) continue;
                const bool serving = seat == *v.server;
                const float offset = zone % 3 == 1 ? -24 : 24;
                const float foot_x = 320 + (marker.x - 320) * ratio;
                const float foot_y = 240 + (marker.y - 240) * ratio;
                const float x = std::clamp(foot_x + offset, 22.f, 618.f);
                const float y = std::clamp(foot_y + 2, 60.f, 419.f);
                const float radius = zone < 3 ? 11 : 9;
                c.Line(foot_x, foot_y, x, y, white, 1.5f);
                c.draw->AddCircleFilled(c.At(x, y), (radius + 1.5f) * c.scale, white, 20);
                c.draw->AddCircleFilled(c.At(x, y), radius * c.scale, serving ? lime : colors[zone/3], 20);
                std::snprintf(text, sizeof(text), "%u", seat + 1);
                c.Text(x, y, radius + 5, serving ? ink : white, text);
            }
        }
        const auto i = *v.server;
        const auto action = v.Computer(i) ? "Serving" :
                            !v.toss_age ? "Press A to toss" : v.toss_age < 19 ? "Get ready" : "Swing!";
        std::snprintf(text, sizeof(text), "%s %u    %s", teams[v.StartingPosition(i) / 3], i + 1, action);
        c.Box(142, 434, 356, 36, ink, 18);
        c.Controller(181, 452, i, v);
        c.Text(342, 452, 21, v.toss_age >= 19 ? lime : white, text);
    }
}
} // namespace

void InitializeOverlay() {
    // Use a local font if available. Aurora supplies a built-in fallback.
    for (const auto* path : {"/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
                             "/usr/share/fonts/truetype/liberation2/LiberationSans-Bold.ttf"}) {
        if (::access(path, R_OK) == 0) {
            ImGui::GetIO().Fonts->AddFontFromFileTTF(path, 40);
            break;
        }
    }
}

void DrawOverlay() {
    const Canvas c;
    if (c.scale <= 0) return;
    const auto& v = View();
    if (v.screen == Screen::Play) CourtHud(c, v);
    else Board(c, v);
}

} // namespace sportscompiled::tennis::mod
