// Original six-player rules for SportsCompiled's RSPE01 revision 1 runner.
#include "game_calls.h"
#include "input_timing.h"
#include "match_view.h"
#include "remote_court.h"
#include "tennis/intercept.h"
#include "tennis/match_mod.h"
#include "tennis/movement.h"
#include "tennis/player_ball.h"
#include "tennis/shot.h"

namespace sportscompiled::tennis::mod {
namespace {
using namespace six;

// The guest roster, formation table and menu still have four slots. Keep
// the extra two actors here. They have a front role for side/partner queries
// and independent movement, racket, input, candidate list and model objects.
struct Extra {
    Address player, input, movement, racket;
};

struct Player {
    Address actor = 0;
    unsigned team = 0;
    Depth depth = Depth::Front;
    float direction = 1;
    unsigned seat = 0;
    unsigned last_swing = 0;
    Stroke stroke{};

    Address Movement() const { return Read(actor + 12); }
    Address Racket() const { return Read(actor + 20); }
};

struct Match {
    Address roster = 0;
    std::array<Extra, 2> extra{};
    std::array<Player, 6> players{};
    std::array<Address, 6> models{};
    std::array<Controls, 6> controls{};
    std::array<InputTiming, 6> inputs{};
    std::array<Motion, 6> computer_motion{};
    float previous_x = 0, previous_z = 0;
    std::array<unsigned, 6> swings{}, contacts{}, returns{};
    std::array<unsigned, 6> position_returns{};
    std::array<unsigned, 2> lobs{};
    std::optional<float> net_height;
    bool initialized = false;
    bool active = false;
    bool finished = false;
    bool play_again = false;
    bool replay_selected = false;
    unsigned results_frames = 0;
    Clock::time_point dismiss_results{};
    unsigned rotations = 0;
    unsigned frame = 0;
    unsigned points = 0;
    unsigned toss_frame = 0;
    unsigned hits = 0;
    unsigned longest = 0;
    unsigned ready_frames = 0;
    Address ball = 0;
    std::optional<unsigned> server;
    std::optional<unsigned> hitter;

    Player* Find(Address actor) {
        if (active && actor) {
            for (auto& p : players) if (p.actor == actor) return &p;
        }
        return nullptr;
    }
    Address Slot(unsigned i) const { return Read(roster + 4 + 4 * i); }
    Player& At(unsigned team, Depth depth) {
        return players[View().PlayerAt(team, depth, rotations)];
    }
    bool AllReturned() const {
        const auto hit = [](unsigned n) { return n != 0; };
        return std::all_of(returns.begin(), returns.end(), hit) &&
               std::all_of(position_returns.begin(), position_returns.end(), hit);
    }
};

Match game;
Mode mode;
Options options;
unsigned completed_matches = 0;
double active_seconds = 0;
Court devices;
std::span<Remote> remotes;
MatchView view;
PresentLobby present_lobby;

// The two new movement objects each own an extra prediction after the
// original 860 bytes. No synthetic target replaces a ball path sample.
constexpr unsigned kMiddleHome = 860;

void CreatePlayers(CpuContext* cpu) {
    func_80221664(cpu);
    game = {};
    game.roster = cpu->gpr[3];
    for (unsigned i = 0; i < 2; ++i) {
        auto& actor = game.extra[i];
        actor.player = Construct(cpu, 256, func_8021DB80, 2 + i);
        actor.input = Construct(cpu, 32, func_8021A5E4);
        actor.movement = Construct(cpu, kMiddleHome + kPredictionStride, func_8022EE0C);
        actor.racket = Construct(cpu, 120, func_80222A70);
        for (const auto part : {actor.input, actor.movement, actor.racket})
            Write(part + 4, actor.player);
    }
}

void LoadModels(CpuContext* cpu) {
    const auto roster = cpu->gpr[3];
    func_802210D0(cpu);
    if (roster == game.roster) {
        for (const auto& actor : game.extra) Call(cpu, func_8021DB78, actor.player);
    }
}

void InitializePlayers(CpuContext* cpu) {
    const auto roster = cpu->gpr[3];
    func_80220F88(cpu);
    if (roster != game.roster) return;
    for (const auto& [player, input, movement, racket] : game.extra) {
        Call(cpu, func_8021A5C8, input);
        Call(cpu, func_802229B8, racket);
        Call(cpu, func_80218E84, movement);
        Call(cpu, func_8021BC9C, player, movement);
        Call(cpu, func_8021BCB4, player, input);
        Call(cpu, func_8021BCA8, player, racket);
    }
    game.initialized = true;
}

void BindModel(CpuContext* cpu, const Player& p) {
    const auto player = p.actor;
    const auto slot = Read(player + 64);
    // The game has a pool of loaded CPU models. Some IDs alias one another.
    // Compare actual model pointers before assigning the model's owner.
    for (unsigned id = 5; id < 18; ++id) {
        const auto model = Read(game.roster + 24 + 72 * slot + 4 * id);
        const auto info = Read(game.roster + 664 + 4 * id);
        if (!model || !info) continue;
        bool in_use = false;
        for (const auto& other : game.players)
            if (other.actor && Read(other.actor + 8) == model) in_use = true;
        if (in_use) continue;
        if (p.depth != Depth::Middle) {
            // The default doubles setup uses the same Mii twice on Red.
            // Change just the visual model, keeping the original gamepad.
            Call(cpu, func_8021BCC0, player, model);
            return;
        }
        Write(player + 44, id);
        Write(player + 48, 0); // keep the model's CPU appearance, without a KPAD index
        Write(player + 52, 0);
        Call(cpu, func_8021BCC0, player, model);
        Write(player + 56, info);
        Call(cpu, func_8021D8AC, player);
        return;
    }
    Fail("Could not find an unused Tennis model.");
}

void BeginPoint(CpuContext* cpu) {
    const auto roster = cpu->gpr[3];
    func_80220D34(cpu);
    if (!game.initialized || roster != game.roster) return;
    game.rotations = options.rotate ? game.points : 0;
    game.ready_frames = game.hits = game.ball = game.toss_frame = 0;
    game.players = {};
    game.hitter.reset();
    game.net_height.reset();
    game.server.reset();
    game.controls = {};
    game.previous_x = game.previous_z = 0;
    game.computer_motion = {};
    const auto context = Read(cpu->gpr[13] - 23576);
    const auto formation = Read(Read(context + 36) + 416);
    const auto flipped = Read(formation + 20);
    if (flipped > 1) Fail("Invalid court orientation.");
    for (unsigned slot = 0; slot < 4; ++slot) {
        const auto p = game.Slot(slot);
        const auto role = Read(formation + 24 + 4 * slot);
        const auto team = (role & 1) ^ flipped;
        const auto depth = role & 2 ? Depth::Front : Depth::Back;
        const float sign = role & 1 ? -1.f : 1.f;
        const auto seat = view.PlayerAt(team, depth, game.rotations);
        game.players[seat] = {p, team, depth, sign, seat};
        // Every original player already has a separate human input object.
        // Bind it without touching the four-entry Bluetooth channel array.
        Call(cpu, func_8021BCB4, p, Read(roster + 316 + slot * 12));
        if (Read(p + 188) == 1) game.server = seat;
        if (depth != Depth::Front) continue;
        auto& middle = game.At(team, Depth::Middle);
        middle = {game.extra[team].player, team, Depth::Middle, sign,
                  view.PlayerAt(team, Depth::Middle, game.rotations)};
        Write(middle.actor + 64, slot);
    }
    for (const auto& p : game.players) {
        if (!p.actor) Fail("Incomplete six-player formation.");
        if (!game.active) {
            if (p.depth == Depth::Middle || (p.team == 0 && p.depth == Depth::Front))
                BindModel(cpu, p);
            game.models[p.seat] = Read(p.actor + 8);
        } else if (Read(p.actor + 8) != game.models[p.seat]) {
            // The retail formation may swap the receiving pair every point.
            // Keep each remote's visual identity through either kind of swap.
            Call(cpu, func_8021BCC0, p.actor, game.models[p.seat]);
        }
        if (p.depth != Depth::Middle) continue;
        Call(cpu, func_8021D634, p.actor);
        Write(p.actor + 188, 2); // the guest server still owns the toss
        // Start the current and smoothed positions together. Otherwise
        // the middle player sprints to the old doubles slot on the toss.
        for (const auto pos : {p.Movement() + 8, p.Movement() + 76}) {
            SetCoord(pos, 0.f);
            SetCoord(pos + 8, Zone(p.depth).home);
        }
    }
    for (const auto& p : game.players) {
        const auto model = game.models[p.seat];
        if (!model || Read(model + 4) != p.actor) Fail("A racket does not have an independent model.");
    }
    game.active = true;
    ++game.points;
    if (game.server) {
        const auto& p = game.players[*game.server];
        std::fprintf(stderr, "[six] Point %u, Player %u serving from %s\n",
                     game.points, p.seat + 1, seats[Index(p.team, p.depth)]);
    }
}

template<Entry Group, Entry Individual>
void ExtendRoster(CpuContext* cpu) {
    const auto roster = cpu->gpr[3], r4 = cpu->gpr[4], r5 = cpu->gpr[5];
    Group(cpu);
    if (!game.active || roster != game.roster) return;
    for (const auto& actor : game.extra) Call(cpu, Individual, actor.player, r4, r5);
    if constexpr (Individual == func_8021D194) {
        // Keep the three lanes distinct even while the stock movement code
        // recovers to its original doubles formation between strokes.
        for (const auto& p : game.players) {
            const auto band = Zone(p.depth);
            const auto z = p.Movement() + 16;
            if (!game.ball && p.depth == Depth::Middle) {
                // Do not hide behind the net player while lining up to serve.
                SetCoord(p.Movement() + 8, 0.f);
                SetCoord(z, band.home);
            } else {
                SetCoord(z, std::clamp(Real(z), band.near, band.far));
            }
        }
    }
}

void MoveOnCourt(CpuContext* cpu) {
    const auto* player = game.Find(Read(cpu->gpr[3] + 4));
    const bool middle = player && player->depth == Depth::Middle;
    MovePlayer(cpu, middle ? Formation::Independent : Formation::Doubles);
}

void ChooseDepth(CpuContext* cpu) {
    const auto movement = cpu->gpr[3];
    const auto* player = game.Find(Read(movement + 4));
    SelectIntercept(cpu);
    if (!player) return;
    const float elapsed = game.ball ? static_cast<int32_t>(Read(game.ball + 464)) : 0;
    if (game.ball && game.hitter && player->team != game.players[*game.hitter].team) {
        std::array<Prediction, 32> path;
        for (unsigned i = 0; i < path.size(); ++i) {
            const auto sample = movement + kFirstPrediction - i * kPredictionStride;
            path[i] = {Real(sample), Real(sample + 4), Real(sample + 8), Real(sample + 12)};
        }
        if (const auto target = Intercept(player->depth, path, Real(movement + 8), Real(movement + 16), elapsed)) {
            Write(movement + kChosenPrediction, movement + kFirstPrediction - *target * kPredictionStride);
            return;
        }
    }
    if (player->depth != Depth::Middle) return;

    // On our own shot, or once a ball passes, use the normal movement
    // integrator to recover instead of following the net player.
    const float front = Real(game.At(player->team, Depth::Front).Movement() + 8);
    const float back = Real(game.At(player->team, Depth::Back).Movement() + 8);
    const auto home = movement + kMiddleHome;
    SetCoord(home, game.hitter ? MiddleRecoveryX(front, back) : 0.f);
    SetCoord(home + 4, 0.f);
    SetCoord(home + 8, Zone(Depth::Middle).home);
    SetCoord(home + 12, elapsed + 16.f);
    Write(home + 16, 0);
    Write(movement + kChosenPrediction, home);
}

// During a serve the retail nameplates show only the original four players.
// Ask the current court camera to project all six players' feet. The local
// 608 x 456 viewport is centered in the displayed 640 x 480 image.
void DrawNames(CpuContext* cpu) {
    if (!game.active || !present_lobby) return func_80249B08(cpu);
    view.markers = {};
    if (view.score.phase != 8 || game.hitter) return;
    const auto camera = Read(Read(cpu->gpr[13] - 23576) + 20);
    const auto viewport = Read(camera + 8);
    const auto width = Real(viewport + 8);
    if (width <= 0) return;
    const auto stack = cpu->gpr[1];
    cpu->gpr[1] -= 48;
    const auto point = cpu->gpr[1] + 8;
    for (const auto& p : game.players) {
        if (Call(cpu, func_8023198C, camera, 0, p.actor + 68, point)) {
            view.markers[p.seat] = {320.f + Real(point) * 640.f / width, 240.f - Real(point + 4), true};
        }
    }
    cpu->gpr[1] = stack;
}

// These are draw-only calls. Keep the game's scoring, replay and menu logic.
template<Entry Draw>
void DrawDoublesScore(CpuContext* cpu) {
    if (!game.active || !present_lobby) Draw(cpu);
}

void MatchLength(CpuContext* cpu) {
    // The Tennis menu runs this update once its buttons accept input.
    // Ask it to activate the same button as our lobby. The original code
    // commits the match format, runs the animation and starts the game.
    const auto menu = cpu->gpr[3];
    if (Read(menu + 720) == ~0u && Read(menu + 724) == ~0u) {
        const unsigned button = 4 + options.best_of / 2; // 4, 5, 6. Back is 7.
        Call(cpu, func_802449D4, menu, button);
    }
    func_802449E8(cpu);
}

void ResultsMenu(CpuContext* cpu) {
    // The stock results handler waits for a choice at 0x801FB770, then
    // fades to another round for option 0 or exits for option 1. Feed it
    // our menu's decision exactly once, even with no active IR cursor.
    if (game.finished && game.play_again && !game.replay_selected && game.results_frames >= 60) {
        const auto scene = Read(cpu->gpr[13] - 23632);
        const auto choice = Read(scene + 104) + 16;
        if (Read(choice) == ~0u) {
            Write(choice, 0);
            game.replay_selected = true;
            std::fputs("[six] Selected Play Again.\n", stderr);
        }
    }
    func_801FB4A8(cpu);
}

// The original human callbacks also request rumble via avatar -> KPAD.
// Guest CPU avatars have no controller number. Call the original launch
// routines directly, with the strength of this player's own motion.
void Serve(CpuContext* cpu) {
    if (!game.Find(Read(cpu->gpr[3] + 4))) return func_80219F0C(cpu);
    func_80219AFC(cpu);
}

void ReturnShot(CpuContext* cpu) {
    const auto input = cpu->gpr[3], ball = cpu->gpr[4];
    const auto* player = game.Find(Read(input + 4));
    if (!player) return func_80219DE8(cpu);
    const auto racket = player->Racket();
    // Reserve a guest stack frame for the direction vector and the linkage
    // area used by nested calls. Timing and racket angle determine the aim.
    const auto stack = cpu->gpr[1];
    cpu->gpr[1] -= 48;
    const auto direction = cpu->gpr[1] + 8;
    Call(cpu, ReturnDirection, input, direction, Read(racket + 8), ball + 8,
         Real(racket + 12), Real(racket + 20));
    Call(cpu, LaunchReturn, input, ball, direction, 0, player->stroke.power, player->stroke.lift);
    Call(cpu, SetBallSpin, ball, 0, 0, 0, player->stroke.spin);
    cpu->gpr[1] = stack;
}

void Contact(CpuContext* cpu) {
    const auto actor = cpu->gpr[3], ball = cpu->gpr[4];
    const auto* p = game.Find(actor);
    const bool collision = cpu->lr == 0x802228B4;
    func_8021C1D4(cpu);
    if (!p || !collision || ball != game.ball || Read(ball + 476) != actor) return;

    // The original contact broadcasts the new trajectory to two opponents
    // and retires the old target for the hitter and their doubles partner.
    // Complete those two notifications for the remaining players.
    const auto team = p->team;
    Call(cpu, func_8022ECE0, game.extra[team ^ 1].movement, ball);
    if (p->depth == Depth::Middle) {
        Call(cpu, func_80217B2C, game.At(team, Depth::Front).Movement(), ball);
    } else {
        Call(cpu, func_80217B2C, game.extra[team].movement, ball);
    }
    const auto seat = p->seat;
    if (!p->last_swing || game.frame - p->last_swing > 30) Fail("Contact without an assigned swing.");
    if (game.hitter && game.players[*game.hitter].team == team) Fail("Two contacts by one side.");
    ++game.contacts[seat];
    if (mode == Mode::Remotes && options.rumble) {
        for (auto& remote : remotes)
            if (remote.index == seat) remote.client.PulseRumble();
    }
    if (game.hits) {
        ++game.returns[seat];
        ++game.position_returns[Index(team, p->depth)];
        if (p->stroke.spin != 0)
            std::fprintf(stderr, "[six] Player %u hit %s (%.2f).\n", seat + 1,
                         p->stroke.spin < 0 ? "a slice" : "topspin", p->stroke.spin);
    }
    const auto depth = p->direction * Real(ball + 16);
    if (DeepLob(game.hits, p->depth, game.net_height.value_or(0), depth)) {
        ++game.lobs[team];
        std::fprintf(stderr, "[six] Player %u returned a lob at depth %.1f, net height %.1f\n",
                     seat + 1, depth, *game.net_height);
    }
    game.net_height.reset();
    game.hitter = seat;
    ++game.hits;
    game.longest = std::max(game.longest, game.hits);
    std::fprintf(stderr, "[six] Player %u %s %s at depth %.1f (hit %u, frame %u)\n",
                 seat + 1, seats[Index(team, p->depth)], game.hits == 1 ? "served" : "returned",
                 depth, game.hits, game.frame);
}

void Controller(CpuContext* cpu) {
    const auto input = cpu->gpr[3];
    auto* player = game.Find(Read(input + 4));
    if (!player) return func_8021A3BC(cpu);
    const auto seat = player->seat;
    const auto control = game.controls[seat];
    game.controls[seat] = {};
    const auto actor = player->actor;
    const bool server = game.server == seat && Read(actor + 188) == 1;
    if (server && control.toss && !Read(actor + 200)) {
        if (Call(cpu, func_8021C4BC, actor, 0, 0, 0, 1.f)) {
            game.toss_frame = game.frame;
            game.ball = Read(actor + 200);
            game.hitter.reset();
            game.hits = 0;
        }
        return;
    }
    if (control.follow_through && control.follow_through->sequence == player->stroke.sequence &&
        game.frame - player->last_swing <= 8) {
        player->stroke = *control.follow_through;
    }
    if (!control.swing || !game.ball || game.frame - player->last_swing < 15) return;
    const bool serving = server && !game.hitter && Read(actor + 200) == game.ball;
    if (serving && game.frame - game.toss_frame < 20) return;
    player->last_swing = game.frame;
    player->stroke = *control.swing;
    if (++game.swings[seat] == 1 && mode == Mode::Remotes && !view.Computer(seat))
        std::fprintf(stderr, "[six] First swing from Player %u\n", seat + 1);
    const unsigned action = serving ? 2 : player->stroke.backhand ? 1 : 0;
    Call(cpu, func_8021C9D4, actor, action);
}

// Release only a lost player's seat. Other players keep their calibration,
// player number and score, even if Linux renumbers the reconnected device.
bool ReadInput(Remote& remote, Clock::time_point now) {
    if (remote.client.IsConnected()) remote.client.Poll(remote.reports);
    if (!remote.reports.empty()) remote.last_report = now;
    if (remote.client.IsConnected() && now - remote.last_report <= std::chrono::seconds{2})
        return true;
    if (remote.seat) std::fprintf(stderr, "[six] Lost Player %zu. Match paused.\n", remote.index + 1);
    remote.client.Close();
    remote.seat = nullptr;
    remote.index = seats.size();
    remote.rest.reset();
    remote.motion = {};
    remote.claim = ClaimButtons::Unknown;
    remote.reports.clear();
    return false;
}

Result ReadRemotes(bool playing) {
    const auto now = Clock::now();
    bool pause = false;
    for (auto& remote : remotes) {
        const auto player = remote.index;
        const bool connected = ReadInput(remote, now);
        if (playing && !game.finished && player < game.inputs.size())
            game.inputs[player].Observe(now, game.frame, remote.reports.size());
        if (!connected) {
            pause = true;
            continue;
        }
        for (const auto& report : remote.reports) remote.motion.Observe(report, *remote.rest);
        const auto control = remote.motion.Take();
        if (control.home) return Result::Quit;
        if (playing) game.controls[remote.index] = control;
        if (game.finished && control.toss) game.play_again = true;
        if (control.pause && !game.finished) pause = true;
    }
    if (pause || !playing) {
        for (auto& input : game.inputs) input.Break();
    }
    if (!pause) return Result::Playing;
    game.controls = {};
    return Result::Pause;
}

// Computer players only occupy seats left open at setup. Feed the same
// button and swing detector as a remote. Movement, reach, timing, contact,
// flight and scoring still go through the six normal player objects.
void ComputerFrame(const MatchState& state) {
    const bool rally = state.phase == 9 && game.ball && game.hitter;
    const float x = rally ? Real(game.ball + 8) : 0;
    const float z = rally ? Real(game.ball + 16) : 0;
    for (const auto& p : game.players) {
        if (!view.Computer(p.seat)) continue;
        WiimoteSample sample{.accel = probe::kRestAccel, .has_accel = true};
        if (game.server == p.seat && !game.hitter) {
            if (state.phase == 8 && game.ready_frames % 105 == 60) sample.buttons = 0x0800;
            if (game.toss_frame && game.frame - game.toss_frame == 28) sample.accel[0] += 60;
        }
        if (rally && game.players[*game.hitter].team != p.team && game.frame - p.last_swing > 30) {
            const float speed = p.direction * (z - game.previous_z);
            const auto move = p.Movement();
            const float gap = Real(move + 16) - p.direction * z;
            // Choose a response once per incoming shot. Vary the timing and
            // height, and occasionally leave the ball for a deeper teammate.
            // A miss at the net still gives everyone behind a chance.
            const auto turn = game.hits + game.points * 5 + completed_matches * 7;
            const auto depth = static_cast<unsigned>(p.depth);
            const bool leave = turn % 5 == 0 ? depth < 2 : turn % 3 == 0 && depth == 0;
            // Let a late player react to where the ball was, and an early
            // one anticipate it. Offset the three rackets by five ticks so
            // that a whole team doesn't always react in sync.
            const float lead = float((turn * 7 + p.seat * 5) % 15) - 6.f;
            if (!leave && speed > 0 && speed < 8 && gap > 3 && gap < 10 + lead * speed) {
                const float aim = p.direction * (x + lead * (x - game.previous_x));
                const int power = 48 + 6 * (turn % 4);
                sample.accel[0] += aim < Real(move + 8) ? -power : power;
                if (turn % 7 == 0) sample.accel[2] += 76;
                else if (turn % 3 == 1) sample.accel[2] -= 40;
            }
        }
        auto& motion = game.computer_motion[p.seat];
        motion.Observe(sample, probe::kRestAccel);
        game.controls[p.seat] = motion.Take();
    }
    game.previous_x = x;
    game.previous_z = z;
}

// Generate button and accelerometer reports for the test. Never move the
// ball, force an overlap, change the score or call the contact routines.
void ScriptedFrame(const MatchState& state) {
    static std::array<Motion, 6> motion{};
    static float previous_x = 0, previous_z = 0;
    if (game.ready_frames == 1) {
        // Recheck after every formation change. In the underlying doubles
        // match the CPU pair can get weaker settings on a new point.
        for (const auto& p : game.players) {
            if (!HasHumanSkill(p.actor)) Fail("All six positions must use the human settings.");
        }
    }
    const bool rally = state.phase == 9 && game.ball && game.hitter;
    const bool missing = !game.lobs[0] || !game.lobs[1] || !game.AllReturned();
    // Give the opening rally room to develop. After that keep trying
    // longer if a particular player or depth still needs a return. This
    // only decides when the test stops swinging. A real match has no cap.
    const unsigned rally_limit = game.points == 1 ? 24 : missing ? 17 : 9;
    const float x = rally ? Real(game.ball + 8) : 0;
    const float z = rally ? Real(game.ball + 16) : 0;
    for (const auto& p : game.players) {
        const auto seat = p.seat;
        WiimoteSample sample{.accel = probe::kRestAccel, .has_accel = true};
        if (game.server == seat && !game.hitter) {
            if (state.phase == 8 && game.ready_frames % 105 == 60) sample.buttons = 0x0800;
            if (game.toss_frame && game.frame - game.toss_frame == 28) sample.accel[0] += 60;
        }
        if (rally && game.players[*game.hitter].team != p.team && game.hits < rally_limit &&
            game.frame - p.last_swing > 30) {
            // Let successive shots go deeper even when a front player could
            // intercept. Give priority to any position still missing a return.
            const float local_z = p.direction * z;
            const float dz = p.direction * (z - previous_z);
            const auto mv = p.Movement();
            const auto gap = Real(mv + 16) - local_z;
            const bool pass_lob = game.hits > 1 && game.players[*game.hitter].stroke.lift > 0.8f &&
                                  !game.lobs[p.team] && p.depth != Depth::Back;
            const bool waiting = pass_lob || (game.returns[seat] && game.position_returns[Index(p.team, p.depth)] &&
                                              (game.hits + game.points) % 3 > static_cast<unsigned>(p.depth));
            if (!waiting && dz > 0 && dz < 8 && gap < 10 + 5 * dz && gap > 3) {
                const auto projected = p.direction * (x + 5 * (x - previous_x));
                sample.accel[0] = projected < Real(mv + 8) ? 72 : 184;
                // Try a high stroke from the baseline until the other team
                // has sent a lob back. Let the normal flight decide the result.
                if (p.depth == Depth::Back && !game.lobs[p.team ^ 1]) {
                    sample.accel[2] = 238;
                } else if (game.points >= 2 && !game.position_returns[Index(p.team ^ 1, Depth::Front)]) {
                    sample.accel[2] = 112;
                }
            }
        }
        motion[seat].Observe(sample, probe::kRestAccel);
        game.controls[seat] = motion[seat].Take();
    }
    previous_x = x;
    previous_z = z;
}

// One row per player per active frame. Keep all coordinates in that
// player's frame of reference, even after the teams have changed ends.
// Player numbers follow the remotes, positions follow the rotation.
bool RecordRally() {
    static const auto start = Clock::now();
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();
    const auto server = game.server ? *game.server + 1 : 0;
    const auto hitter = game.hitter ? *game.hitter + 1 : 0;
    const auto age = game.toss_frame && !hitter ? game.frame - game.toss_frame + 1 : 0;
    for (const auto& p : game.players) {
        const auto move = p.Movement();
        const auto x = game.ball ? p.direction * Real(game.ball + 8) : 0;
        const auto y = game.ball ? Real(game.ball + 12) : 0;
        const auto z = game.ball ? p.direction * Real(game.ball + 16) : 0;
        std::printf("%lld,%u,%u,%u,%u,%s,%u,%u,%u,%u,%.3f,%.3f,%.3f,%.3f,%.3f,%u,%u,%u,%.3f,%.3f,%.3f\n",
                    static_cast<long long>(us), completed_matches + 1, game.points, game.frame,
                    p.seat + 1, seats[Index(p.team, p.depth)], server, age, game.hits, hitter,
                    Real(move + 8), Real(move + 16), x, y, z, game.swings[p.seat],
                    game.contacts[p.seat], game.returns[p.seat], p.stroke.power, p.stroke.lift, p.stroke.spin);
    }
    return std::fflush(stdout) == 0 && !std::ferror(stdout);
}

// Initial setup and reconnection share the same claim rules. Keep polling
// the other devices, even while the last player is still pairing.
Result WaitForPlayers(bool paused) {
    using namespace std::chrono_literals;
    const auto previous = view.screen;
    std::array<RestCalibration, seats.size()> calibration;
    auto next_scan = Clock::now(), next_draw = next_scan;
    auto conflict_until = Clock::time_point::min();
    auto deadline = next_scan + 60s;
    bool ready = false, first_scan = true;
    size_t prompted = seats.size() + 1, last_count = seats.size() + 1;
    if (paused) std::fputs("[six] Paused. Press + to resume or HOME to quit.\n", stderr);
    for (;;) {
        auto now = Clock::now();
        if (now >= next_scan) {
            if (!OpenMissing(remotes, options.devices, first_scan && !paused)) return Result::Failed;
            first_scan = false;
            now = Clock::now();
            next_scan = now + 1s;
        }
        bool resume = false;
        // Computer seats never open a device or wait for a claim. Human
        // seats stay human after a disconnect, even in a mixed match.
        for (unsigned seat = 0; seat < seats.size(); ++seat) {
            view.ready[seat] = view.assigned[seat] = view.Computer(seat);
        }
        view.can_claim = false;
        view.connected = 0;
        for (size_t i = 0; i < remotes.size(); ++i) {
            auto& remote = remotes[i];
            if (!ReadInput(remote, now)) {
                calibration[i] = {};
                continue;
            }
            ++view.connected;
            if (!remote.seat) {
                view.can_claim = true;
                continue;
            }
            view.assigned[remote.index] = true;
            if (paused && !remote.rest) {
                for (const auto& report : remote.reports) calibration[i].Observe(report, now);
                remote.rest = calibration[i].Pose(now);
            }
            if (!remote.rest) continue;
            view.ready[remote.index] = true;
            // Consume input while paused so held buttons and pre-pause
            // swings cannot affect the next point.
            for (const auto& report : remote.reports) remote.motion.Observe(report, *remote.rest);
            resume |= remote.motion.Take().pause;
        }
        if (HomePressed(remotes)) return Result::Quit;
        const auto& assigned = view.assigned;
        const size_t vacant = std::find(assigned.begin(), assigned.end(), false) - assigned.begin();
        view.next_seat = vacant;
        const bool connecting = !paused && view.connected < remotes.size();
        view.screen = paused ? Screen::Pause : connecting ? Screen::Connect :
                      vacant < seats.size() ? Screen::Claim : Screen::Calibrate;
        if (connecting) {
            if (last_count != view.connected) {
                std::fprintf(stderr, "[six] %u of %u connected. Pair your remotes and check hidraw access.\n",
                             view.connected, view.players);
                last_count = view.connected;
                deadline = now + 60s;
            }
            prompted = seats.size() + 1;
        } else if (vacant < seats.size()) {
            last_count = seats.size();
            if (prompted != vacant) {
                if (paused)
                    std::fprintf(stderr, "[six] Reconnect and press A+B for Player %zu.\n", vacant + 1);
                else
                    std::fprintf(stderr, "%s: press A+B on your remote.\n", seats[vacant]);
                prompted = vacant;
                deadline = now + 60s;
            }
            bool conflict = false;
            if (auto* candidate = Claimant(remotes, conflict)) {
                if (!Assign(*candidate, vacant)) return Result::Failed;
                if (paused) std::fprintf(stderr, "[six] Player %zu, release A+B and hold still.\n", vacant + 1);
                conflict_until = Clock::time_point::min();
            } else if (conflict) {
                std::fputs("[six] Multiple claims. Release A+B and try one at a time.\n", stderr);
                conflict_until = now + 2s;
            }
        } else if (!paused) {
            if (prompted != seats.size()) {
                std::fputs("Release A+B and hold your remotes still.\n", stderr);
                prompted = seats.size();
                calibration = {};
                deadline = now + 60s;
            }
            for (size_t i = 0; i < remotes.size(); ++i) {
                auto& remote = remotes[i];
                for (const auto& report : remote.reports) calibration[i].Observe(report, now);
                remote.rest = calibration[i].Pose(now);
                view.ready[remote.index] = remote.rest.has_value();
            }
        } else {
            prompted = seats.size();
        }
        view.conflict = now < conflict_until;
        const bool release = !connecting && vacant < seats.size() && NeedsRelease(remotes);
        if (release && !view.release && !view.conflict)
            std::fputs("[six] Let go of A and B, then press them together.\n", stderr);
        view.release = release;
        const bool all_ready = std::all_of(view.ready.begin(), view.ready.end(), [](bool r) { return r; });
        if (all_ready && (!paused || (ready && resume))) break;
        if (!ready && all_ready)
            std::fprintf(stderr, "[six] %s ready. Press + to resume.\n", view.players == 6 ? "Six" : "All");
        ready = all_ready;
        if (!present_lobby && !paused && now >= deadline) {
            std::fputs("[six] Timed out setting up the remotes.\n", stderr);
            return Result::Failed;
        }
        if (present_lobby && now >= next_draw) {
            if (!present_lobby()) return Result::Quit;
            next_draw = now + 33ms;
        }
        std::this_thread::sleep_for(2ms);
    }
    if (options.rumble)
        for (auto& remote : remotes) remote.client.EnableRumble();
    view.screen = previous;
    if (paused) std::fputs("[six] Resumed.\n", stderr);
    return Result::Playing;
}

Result MatchMenu() {
    using namespace std::chrono_literals;
    view.screen = Screen::MatchMenu;
    std::fputs("[six] Player 1, choose a match. Left or right changes length, 1 toggles rotation, "
               "2 toggles FPS, + checks swings, A starts.\n", stderr);
    if (view.CanSplit()) std::fputs("[six] B changes teams. Player numbers and LEDs stay the same.\n", stderr);
    auto next_draw = Clock::now();
    for (;;) {
        const auto now = Clock::now();
        bool missing = false;
        uint16_t pressed = 0;
        for (auto& remote : remotes) {
            const auto seat = remote.index;
            if (!ReadInput(remote, now)) {
                if (seat < view.practice.size()) view.practice[seat] = {};
                missing = true;
                continue;
            }
            for (const auto& report : remote.reports) remote.motion.Observe(report, *remote.rest);
            const auto control = remote.motion.Take();
            if (control.home) return Result::Quit;
            if (view.screen == Screen::Practice) {
                auto& check = view.practice[seat];
                const bool calibrating = check.calibration.has_value();
                const auto before = check.swings;
                check.Update(control, remote.motion, remote.reports, *remote.rest, now);
                if (calibrating && !check.calibration)
                    std::fprintf(stderr, "[six] Player %zu reset their grip.\n", seat + 1);
                if (check.swings > before)
                    std::fprintf(stderr, "[six] Practice swing from player %zu, %s.\n",
                                 seat + 1, check.last->backhand ? "backhand" : "forehand");
            }
            if (remote.index == 0) pressed = control.pressed;
        }
        if (missing) {
            const auto result = WaitForPlayers(true);
            if (result != Result::Playing) return result;
            continue;
        }
        if (pressed & 0x0010) {
            if (view.screen == Screen::MatchMenu) {
                view.practice = {};
                view.screen = Screen::Practice;
                std::fputs("[six] Swing check. B resets your grip, Player 1 presses + to go back.\n", stderr);
            } else {
                view.screen = Screen::MatchMenu;
                std::fputs("[six] Back to match setup.\n", stderr);
            }
        } else if (view.screen == Screen::MatchMenu) {
            view.ChooseFormat(pressed);
            if (view.CanSplit() && (pressed & 0x0400)) {
                const auto order = view.Lineup();
                std::fprintf(stderr, "[six] Starting positions, Red %u %u %u, Blue %u %u %u.\n",
                             order[0] + 1, order[1] + 1, order[2] + 1,
                             order[3] + 1, order[4] + 1, order[5] + 1);
            }
            if (pressed & 0x0800) {
                std::fprintf(stderr, "[six] Starting best of %u, rotation %s, FPS %s.\n",
                             view.best_of, view.rotating ? "on" : "off", view.show_fps ? "on" : "off");
                return Result::Playing;
            }
        }
        if (now >= next_draw) {
            if (!present_lobby()) return Result::Quit;
            next_draw = now + 33ms;
        }
        std::this_thread::sleep_for(2ms);
    }
}

} // namespace

const six::MatchView& View() { return view; }

MatchFrame CurrentFrame() {
    return {completed_matches + 1, game.points, game.frame};
}

void SetTiming(double fps, double play_seconds) {
    view.fps = fps;
    active_seconds = play_seconds;
}

Result Start(Mode selected, Options& settings, PresentLobby present) {
    mode = selected;
    options = settings;
    present_lobby = present;
    view.players = settings.players;
    view.split = false;
    remotes = std::span{devices}.first(settings.players);
    view.best_of = settings.best_of;
    view.rotating = settings.rotate;
    view.show_fps = settings.show_fps;
    view.scripted = selected == Mode::Scripted;
    if (options.rally_csv) {
        std::puts("elapsed_us,match,point,frame,player,position,server,toss_age,hits,hitter,"
                  "player_x,player_z,ball_x,ball_y,ball_z,swings,contacts,returns,power,lift,spin");
    }
    if (selected == Mode::Scripted) return Result::Playing;
    if (view.players < seats.size())
        std::fprintf(stderr, "[six] %u remotes, %zu computer players.\n", view.players, seats.size() - view.players);
    const auto result = WaitForPlayers(false);
    if (result != Result::Playing) return result;
    if (settings.match_menu) {
        if (!present_lobby) return Result::Failed;
        const auto response = MatchMenu();
        if (response != Result::Playing) return response;
        settings.best_of = view.best_of;
        settings.rotate = view.rotating;
        settings.show_fps = view.show_fps;
        options = settings;
    }
    view.screen = Screen::Loading;
    if (present_lobby && !present_lobby()) return Result::Quit;
    for (auto& remote : remotes) remote.last_report = Clock::now();
    std::fprintf(stderr, "[six] Setup with %u remotes, best of %u, rotation %s\n",
                 settings.players, settings.best_of, settings.rotate ? "on" : "off");
    std::fputs("[six] Server presses A to toss, then swings. Return to your rest pose between shots. + pauses, HOME exits.\n", stderr);
    return Result::Playing;
}

Result WaitForResume() { return WaitForPlayers(true); }

Result Loading(Setup step) {
    view.step = step;
    // Keep reports fresh and HOME responsive through the automated menus.
    return mode == Mode::Remotes ? ReadRemotes(false) : Result::Playing;
}

Result Frame(const MatchState& state) {
    ++game.frame;
    if (state.phase == 8) ++game.ready_frames;
    else game.ready_frames = 0;
    if (state.in_play && (!game.active || !game.server)) Fail("Missing players at the start of a point.");
    if (options.rally_csv && state.in_play && !RecordRally()) {
        std::fputs("[six] Cannot write rally CSV.\n", stderr);
        return Result::Failed;
    }
    if (state.phase == 9 && game.ball && game.hitter && !game.net_height &&
        game.players[*game.hitter].direction * Real(game.ball + 16) <= 0)
        game.net_height = Real(game.ball + 12);
    if (mode == Mode::Remotes) {
        if (game.server && !view.Computer(*game.server)) {
            // Rotation changes the on-court position, never the player number.
            const auto& server = game.players[*game.server];
            const auto position = seats[Index(server.team, server.depth)];
            if (game.ready_frames == 30)
                std::fprintf(stderr, "[six] Player %u at %s, press A to toss.\n", server.seat + 1, position);
            if (game.toss_frame && !game.hitter && game.frame - game.toss_frame == 23)
                std::fprintf(stderr, "[six] Player %u at %s, swing now!\n", server.seat + 1, position);
        }
        const auto result = ReadRemotes(state.in_play);
        if (result != Result::Playing) return result;
        if (state.in_play && !game.finished && view.players < seats.size()) ComputerFrame(state);
    }
    if (mode == Mode::Scripted && game.active && !game.finished) {
        if (game.frame > 18000 * options.best_of) Fail("Scripted match did not reach results in time.");
        ScriptedFrame(state);
    }
    // Preserve the final score while the original menu prepares a replay.
    if (!game.finished) view.score = state;
    view.step = Setup::Court;
    view.screen = game.active ? Screen::Play : Screen::Loading;
    view.server = game.server;
    view.shots = game.hits;
    view.longest = game.longest;
    view.toss_age = 0;
    if (game.server && game.toss_frame && !game.hitter &&
        Read(game.players[*game.server].actor + 200)) {
        view.toss_age = game.frame - game.toss_frame + 1;
    }
    for (const auto& p : game.players) {
        view.positions[Index(p.team, p.depth)] = p.seat;
        view.swinging[p.seat] = p.last_swing && game.frame - p.last_swing < 14;
    }
    if (game.finished) {
        view.screen = Screen::Results;
        view.play_again = game.play_again;
        if (mode == Mode::Scripted && !game.play_again)
            return Clock::now() < game.dismiss_results ? Result::Playing : Result::Finished;
        if (state.phase == 13 && ++game.results_frames >= 60 && game.play_again)
            return Result::Rematch;
        return Result::Playing;
    }
    if (state.phase != 12 || !(state.team0_games || state.team1_games)) return Result::Playing;

    game.finished = true;
    view.screen = Screen::Results;
    view.returns = game.returns;
    view.play_again = false;
    ++completed_matches;
    if (std::max(state.team0_games, state.team1_games) != options.best_of / 2 + 1)
        Fail("Game count does not match the selected match length.");
    if (mode == Mode::Remotes) {
        using Seconds = std::chrono::duration<double>;
        using Milliseconds = std::chrono::duration<double, std::milli>;
        for (unsigned i = 0; i < view.players; ++i) {
            const auto& t = game.inputs[i];
            std::fprintf(stderr, "[six] Input in match %u for Player %u, %zu reports in %.3f s, "
                         "longest gap %.1f ms at frame %u across %u polls, slowest poll %.1f ms, %u gaps over 100 ms\n",
                         completed_matches, i + 1, t.reports, Seconds(t.active).count(),
                         Milliseconds(t.longest).count(), t.gap_frame, t.gap_polls,
                         Milliseconds(t.longest_poll).count(), t.over_100ms);
        }
    }
    for (unsigned i = 0; i < seats.size(); ++i) {
        std::fprintf(stderr, "[six] %s, %u swings, %u contacts, %u returns\n",
                     seats[view.StartingPosition(i)], game.swings[i], game.contacts[i], game.returns[i]);
    }
    if (mode == Mode::Scripted && !game.AllReturned()) {
        std::fputs("[six] Scripted match missed a return position.\n", stderr);
        return Result::Failed;
    }
    std::fprintf(stderr, "[six] Deep lob returns, Red %u, Blue %u\n", game.lobs[0], game.lobs[1]);
    std::fprintf(stderr, "[six] Longest rally %u shots in %u points\n", game.longest, game.points);
    if (mode == Mode::Scripted && (!game.lobs[0] || !game.lobs[1])) {
        std::fputs("[six] Both back players must return a lob.\n", stderr);
        return Result::Failed;
    }
    std::fprintf(stderr, "[six] Match %u, Red %u - Blue %u, final game %u-%u in %u frames\n",
                 completed_matches, state.team0_games, state.team1_games,
                 state.team0_points, state.team1_points, game.frame);
    if (mode == Mode::Scripted) {
        // Finish the current match before stopping. A single process keeps
        // the graphics device and audio queue live across all the rematches.
        game.play_again = (options.check_rematch && completed_matches == 1) ||
                          active_seconds < options.minutes * 60.;
        if (game.play_again) return Result::Playing;
        if (!present_lobby) return Result::Finished;
        // Leave the stats on screen long enough to read in a local demo.
        // No extra wait for headless tests or the middle of a rematch.
        game.dismiss_results = Clock::now() + std::chrono::seconds{4};
        return Result::Playing;
    }
    std::fputs("[six] Press A to play again with these remotes or HOME to quit.\n", stderr);
    return Result::Playing;
}

const TranslatedFunctionInfo* Lookup(uint32_t address) {
    static constexpr TranslatedFunctionInfo hooks[] = {
        {.address = 0x801FB4A8, .rawCpuInvoker = ResultsMenu},
        {.address = 0x802449E8, .rawCpuInvoker = MatchLength},
        {.address = 0x80221664, .rawCpuInvoker = CreatePlayers},
        {.address = 0x802210D0, .rawCpuInvoker = LoadModels},
        {.address = 0x80220F88, .rawCpuInvoker = InitializePlayers},
        {.address = 0x80220D34, .rawCpuInvoker = BeginPoint},
        {.address = 0x80220D88, .rawCpuInvoker = ExtendRoster<func_80220D88, func_8021CB60>},
        {.address = 0x80220DF0, .rawCpuInvoker = ExtendRoster<func_80220DF0, func_8021CBF4>},
        {.address = 0x80220E44, .rawCpuInvoker = ExtendRoster<func_80220E44, func_8021CC18>},
        {.address = 0x80220E98, .rawCpuInvoker = ExtendRoster<func_80220E98, func_8021D194>},
        {.address = 0x80220EEC, .rawCpuInvoker = ExtendRoster<func_80220EEC, func_8021D200>},
        {.address = 0x80220AD4, .rawCpuInvoker = ExtendRoster<func_80220AD4, AddCandidate>},
        {.address = 0x80220A60, .rawCpuInvoker = ExtendRoster<func_80220A60, RemoveCandidate>},
        {.address = 0x80220B38, .rawCpuInvoker = ExtendRoster<func_80220B38, func_8021C0DC>},
        {.address = kSelectIntercept, .rawCpuInvoker = ChooseDepth},
        {.address = kMovePlayer, .rawCpuInvoker = MoveOnCourt},
        // Four guest slots include two CPU opponents. All six people
        // need the human power, lift, spin and movement ranges.
        {.address = kSetPlayerSkill, .rawCpuInvoker = SetHumanSkill},
        {.address = 0x8021A3BC, .rawCpuInvoker = Controller},
        {.address = 0x80219F0C, .rawCpuInvoker = Serve},
        {.address = 0x80219DE8, .rawCpuInvoker = ReturnShot},
        {.address = 0x8021C1D4, .rawCpuInvoker = Contact},
        {.address = 0x80249B08, .rawCpuInvoker = DrawNames},
        {.address = 0x80243990, .rawCpuInvoker = DrawDoublesScore<func_80243990>},
        {.address = 0x80242EB0, .rawCpuInvoker = DrawDoublesScore<func_80242EB0>},
    };
    for (const auto& hook : hooks) if (hook.address == address) return &hook;
    return nullptr;
}

} // namespace sportscompiled::tennis::mod
