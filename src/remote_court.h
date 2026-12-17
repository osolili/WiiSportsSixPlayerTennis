#pragma once

#include "court.h"
#include "stroke.h"

#include <chrono>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace six {
using court_check::Clock;
using court_check::RemoteAccel;
using court_check::RestCalibration;
using court_check::WiimoteSample;
using court_check::a_and_b;
using sportscompiled::probe::WiimoteClient;
using sportscompiled::probe::WiimoteInput;

enum class ClaimButtons { Unknown, Released, Held };

struct Remote {
    WiimoteClient client;
    std::vector<WiimoteSample> reports;
    const char* seat = nullptr;
    ClaimButtons claim = ClaimButtons::Unknown;
    std::optional<RemoteAccel> rest;
    size_t index = seats.size();
    Motion motion;
    std::optional<Clock::time_point> last_motion;
    unsigned long reports_recorded = 0;
    Clock::time_point last_report{};
    Clock::duration longest_gap{};
};

using Court = std::array<Remote, seats.size()>;
using Devices = std::array<std::string_view, seats.size()>;
// Open named devices first so an automatic slot cannot steal a controller
// requested by path. Keep existing connections (and assigned seats) intact.
inline bool OpenMissing(std::span<Remote> court, const Devices& devices, bool first_scan) {
    std::vector<std::string> claimed;
    for (const auto& remote : court)
        if (remote.client.IsConnected()) claimed.push_back(remote.client.DevicePath());
    for (const bool automatic : {false, true}) {
        for (size_t i = 0; i < court.size(); ++i) {
            auto& r = court[i];
            const auto spec = devices[i];
            if (r.client.IsConnected() || automatic != (spec.empty() || spec == "auto")) continue;
            if (!r.client.Open(spec, static_cast<uint8_t>(i), claimed, WiimoteInput::Motion)) {
                if (first_scan && !automatic) {
                    std::fprintf(stderr, "Cannot open Wii Remote %zu (%.*s).\n", i + 1,
                                 static_cast<int>(spec.size()), spec.data());
                    return false;
                }
                continue;
            }
            if (!r.client.IsConnected()) continue;
            claimed.push_back(r.client.DevicePath());
            r.last_report = Clock::now();
        }
    }
    return true;
}

inline bool Connect(std::span<Remote> court) {
    if (!OpenMissing(court, {}, true)) return false;
    const auto count = std::count_if(court.begin(), court.end(), [](const Remote& r) {
        return r.client.IsConnected();
    });
    if (static_cast<size_t>(count) == court.size()) return true;
    std::fprintf(stderr, "Found %td of %zu remotes. Check pairing and hidraw access, then retry.\n", count, court.size());
    return false;
}

inline bool Poll(std::span<Remote> court) {
    for (auto& remote : court) {
        remote.client.Poll(remote.reports);
        if (!remote.client.IsConnected()) {
            std::fprintf(stderr, "Lost %s. Reconnect and restart to claim positions again.\n",
                         remote.seat ? remote.seat : "an unassigned remote");
            return false;
        }
    }
    return true;
}

inline bool HomePressed(std::span<const Remote> court) {
    for (const auto& remote : court)
        for (const auto& report : remote.reports)
            if (report.buttons & 0x8000) return true;
    return false;
}

inline Remote* Claimant(std::span<Remote> court, bool& conflict) {
    Remote* candidate = nullptr;
    conflict = false;
    for (auto& remote : court) {
        if (remote.seat) continue;
        for (const auto& report : remote.reports) {
            const auto held = report.buttons & a_and_b;
            if (!held) {
                remote.claim = ClaimButtons::Released;
                continue;
            }
            // A may still be down after waking the remote. Require a
            // fresh press, and tell the player if we need a release first.
            if (remote.claim != ClaimButtons::Released) {
                remote.claim = ClaimButtons::Held;
                continue;
            }
            if (held != a_and_b) continue;
            remote.claim = ClaimButtons::Held;
            if (candidate && candidate != &remote) conflict = true;
            candidate = &remote;
        }
    }
    return conflict ? nullptr : candidate;
}

inline bool NeedsRelease(std::span<const Remote> court) {
    for (const auto& remote : court)
        if (!remote.seat && remote.claim == ClaimButtons::Held) return true;
    return false;
}

inline bool Assign(Remote& candidate, size_t i) {
    if (!candidate.client.SetPlayerLeds(static_cast<uint8_t>(i))) {
        std::fprintf(stderr, "Could not set LEDs for Player %zu.\n", i + 1);
        return false;
    }
    candidate.seat = seats[i];
    candidate.index = i;
    std::fprintf(stderr, "Assigned Player %zu to %s\n", i + 1, candidate.client.DevicePath().c_str());
    return true;
}

inline bool ClaimSeats(std::span<Remote> court, std::chrono::seconds timeout) {
    for (size_t i = 0; i < court.size(); ++i) {
        const auto seat = seats[i];
        std::fprintf(stderr, "%s: press A+B on your remote.\n", seat);
        const auto deadline = Clock::now() + timeout;
        bool conflict = false, held = false;
        for (;;) {
            if (Clock::now() >= deadline) {
                std::fprintf(stderr, "Timed out waiting for %s to claim.\n", seat);
                return false;
            }
            if (!Poll(court) || HomePressed(court)) return false;
            auto* candidate = Claimant(court, conflict);
            const bool release = !candidate && NeedsRelease(court);
            if (conflict) {
                std::fprintf(stderr, "Multiple claims for %s. Release the buttons and try one at a time.\n", seat);
            } else if (release && !held) {
                std::fputs("Let go of A and B, then press them together.\n", stderr);
            } else if (candidate) {
                if (!Assign(*candidate, i)) return false;
                break;
            }
            held = release;
            std::this_thread::sleep_for(std::chrono::milliseconds{2});
        }
    }
    return true;
}

inline bool Calibrate(std::span<Remote> court, std::chrono::seconds timeout) {
    std::fputs("Release A+B and hold your remotes still.\n", stderr);
    std::array<RestCalibration, seats.size()> calibrations;
    const auto deadline = Clock::now() + timeout;
    for (;;) {
        if (!Poll(court) || HomePressed(court)) return false;
        const auto now = Clock::now();
        for (size_t i = 0; i < court.size(); ++i) {
            for (const auto& report : court[i].reports) {
                calibrations[i].Observe(report, now);
            }
            court[i].rest = calibrations[i].Pose(now);
        }
        if (now >= deadline) break;
        if (std::all_of(court.begin(), court.end(), [](const Remote& r) { return r.rest.has_value(); }))
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds{2});
    }
    std::fputs("Timed out waiting for steady Wii Remote baselines.\n", stderr);
    for (const auto& remote : court) {
        if (!remote.rest) std::fprintf(stderr, "%s: no steady, released accelerometer baseline\n", remote.seat);
    }
    return false;
}

} // namespace six
