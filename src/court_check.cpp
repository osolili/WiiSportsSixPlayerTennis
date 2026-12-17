// Host-side six-player input check for system-paired Linux Wii Remotes.
#include "remote_court.h"

#include <charconv>
#include <string_view>

namespace {
using namespace std::chrono_literals;
using namespace six;

constexpr auto swing_window = 250ms;

void RecordSample(Remote& remote, const WiimoteSample& report, Clock::time_point now, long long us) {
    std::printf("%lld,%s,%u,", us, remote.seat, static_cast<unsigned>(report.buttons));
    ++remote.reports_recorded;
    remote.motion.Observe(report, *remote.rest);
    if (remote.motion.Take().swing) remote.last_motion = now;
    if (!report.has_accel) {
        std::puts(",,");
        return;
    }
    const auto& accel = report.accel;
    std::printf("%u,%u,%u\n", unsigned(accel[0]), unsigned(accel[1]), unsigned(accel[2]));
}

bool Record(std::span<Remote> court, std::chrono::seconds timeout, bool individual) {
    std::puts("elapsed_us,seat,buttons,accel_x,accel_y,accel_z");
    std::fputs(individual ? "Swing each remote once, in any order. You can do this by yourself.\n" :
                            "Swing together now. Return to your starting pose before each retry.\n", stderr);
    const auto start = Clock::now();
    for (auto& remote : court) remote.last_report = start;
    std::optional<Clock::time_point> finish;
    for (;;) {
        if (!Poll(court) || HomePressed(court)) return false;
        const auto now = Clock::now();
        const auto us = std::chrono::duration_cast<std::chrono::microseconds>(now - start).count();
        for (auto& remote : court) {
            const auto gap = now - remote.last_report;
            remote.longest_gap = std::max(remote.longest_gap, gap);
            if (finish && gap > 500ms) {
                std::fprintf(stderr, "%s: input paused for over 500 ms after the swing.\n", remote.seat);
                return false;
            }
            if (!remote.reports.empty()) remote.last_report = now;
            const bool seen = remote.last_motion.has_value();
            for (const auto& report : remote.reports) RecordSample(remote, report, now, us);
            if (individual && !seen && remote.last_motion)
                std::fprintf(stderr, "Player %zu (%s) swing detected.\n", remote.index + 1, remote.seat);
        }
        if (std::ferror(stdout)) return false;
        if (finish) {
            if (now >= *finish) return true;
        } else if (std::all_of(court.begin(), court.end(), [&](const Remote& r) {
                       return r.last_motion && (individual || now - *r.last_motion <= swing_window);
                   })) {
            if (individual) {
                std::fputs("All swings detected. Checking that input stays connected for five seconds.\n", stderr);
                finish = now + 5s;
                continue;
            }
            const auto first = std::min_element(court.begin(), court.end(), [](const Remote& a, const Remote& b) {
                return a.last_motion < b.last_motion;
            });
            const auto span = std::chrono::duration_cast<std::chrono::milliseconds>(now - *first->last_motion);
            std::fprintf(stderr, "Six motion onsets received within %lld ms. Recording five more seconds.\n",
                         static_cast<long long>(span.count()));
            finish = now + 5s;
        } else if (now - start >= timeout) {
            std::fputs(individual ? "Timed out waiting for a swing on each remote.\n" :
                                    "Timed out waiting for six motion onsets within 250 ms.\n", stderr);
            return false;
        }
        std::this_thread::sleep_for(2ms);
    }
}
// Test the claimed seat order after recording, so neither the motor nor
// the diagnostic itself can contaminate the accelerometer capture.
bool CheckRumble(std::span<Remote> court) {
    bool success = true;
    for (size_t seat = 0; seat < court.size(); ++seat) {
        auto& r = *std::find_if(court.begin(), court.end(), [seat](const auto& remote) {
            return remote.index == seat;
        });
        r.client.EnableRumble();
        const bool sent = r.client.PulseRumble();
        std::fprintf(stderr, "Player %zu (%s): rumble %s\n", seat + 1, seats[seat],
                     sent ? "requested" : "unavailable");
        success &= sent;
        const auto next = Clock::now() + 400ms;
        while (Clock::now() < next) {
            if (!Poll(court) || HomePressed(court)) return false;
            std::this_thread::sleep_for(2ms);
        }
    }
    return success;
}
} // namespace

int main(int argc, char** argv) {
    constexpr auto usage = "Usage: court-check [--individual 1-6] [--timeout SECONDS] [--rumble] > rally.csv\n";
    int seconds = 60;
    bool rumble = false, set_timeout = false, individual = false;
    size_t count = seats.size();
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        std::fputs(usage, stdout);
        return 0;
    }
    for (int i = 1; i < argc; ++i) {
        if (!individual && std::string_view(argv[i]) == "--individual" && i + 1 < argc) {
            const std::string_view people = argv[++i];
            if (people.size() != 1 || people[0] < '1' || people[0] > '6') {
                std::fputs(usage, stderr);
                return 2;
            }
            individual = true;
            count = people[0] - '0';
            continue;
        }
        if (!rumble && std::string_view(argv[i]) == "--rumble") {
            rumble = true;
            continue;
        }
        if (set_timeout || std::string_view(argv[i]) != "--timeout" || i + 1 >= argc) {
            std::fputs(usage, stderr);
            return 2;
        }
        set_timeout = true;
        const std::string_view arg = argv[++i];
        const auto end = arg.data() + arg.size();
        const auto [ptr, ec] = std::from_chars(arg.data(), end, seconds);
        if (ec != std::errc{} || ptr != end || seconds < 1) {
            std::fputs(usage, stderr);
            return 2;
        }
    }
    Court devices;
    const auto court = std::span{devices}.first(count);
    const std::chrono::seconds timeout{seconds};
    if (!Connect(court) || !ClaimSeats(court, timeout) || !Calibrate(court, timeout)) return 1;
    const auto start = Clock::now();
    const bool success = Record(court, timeout, individual);
    const auto elapsed = std::chrono::duration<double>(Clock::now() - start).count();
    for (const auto& remote : court) {
        const auto gap = std::chrono::duration<double, std::milli>(remote.longest_gap).count();
        std::fprintf(stderr, "%s: %lu reports (%.1f/s), longest gap %.1f ms, motion %s\n",
                     remote.seat, remote.reports_recorded, remote.reports_recorded / elapsed, gap,
                     remote.last_motion ? "seen" : "missing");
    }
    if (std::fflush(stdout) != 0 || std::ferror(stdout)) {
        std::perror("writing capture");
        return 1;
    }
    return success && (!rumble || CheckRumble(court)) ? 0 : 1;
}
