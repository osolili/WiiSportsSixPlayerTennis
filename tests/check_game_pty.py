"""Linux integration test with independent report streams, no Bluetooth or root."""

import argparse
from contextlib import ExitStack
import os
from pathlib import Path
import pty
import select
import subprocess
import tempfile
import termios
import time
import tty


SEATS = ["red-front", "red-middle", "red-back", "blue-front", "blue-middle", "blue-back"]
ORDER = [3, 0, 5, 2, 1, 4]
SLICE = [(84, 0), (72, 32), (60, 52)]
TOPSPIN = [(84, 0), (0, 72), (-70, 0), (0, -65), (55, 0)]


class Rally:
    """Read the game's CSV and send normal accelerometer reports over the six TTYs."""

    def __init__(self, order):
        self.order = order
        self.previous = {}
        self.attempted = set()
        self.returned = set()
        self.counts = [0] * 6
        self.positions = set()
        self.spin = set()
        self.pending = b""
        self.header = None
        self.match = 1

    def verify(self):
        if len(self.order) == 3:
            assert {0, 1, 2} <= self.returned, self.returned
            assert self.returned & {3, 4, 5}, self.returned
            print(f"PASS match {self.match} with returns from all three remotes and a CPU opponent")
            return
        assert self.returned == set(range(6)), self.returned
        assert self.positions == set(range(6)), self.positions
        assert {-1., 0., 1.} <= self.spin, self.spin
        print(f"PASS match {self.match} with slice, flat and topspin returns")
        print("PASS independent returns by six players at all six positions")

    def read(self, stream, fds):
        self.pending += os.read(stream, 65536)
        while b"\n" in self.pending:
            line, self.pending = self.pending.split(b"\n", 1)
            fields = line.decode().strip().split(",")
            if self.header is None:
                self.header = fields
                assert self.header[0] == "elapsed_us", fields
                continue
            row = dict(zip(self.header, fields, strict=True))
            match = int(row["match"])
            if match != self.match:
                assert match == self.match + 1
                self.verify()
                self.match = match
                self.previous.clear()
                self.returned.clear()
                self.positions.clear()
                self.spin.clear()
                self.counts = [0] * 6
            player, hitter = int(row["player"]) - 1, int(row["hitter"]) - 1
            hits = int(row["hits"])
            frame, point = int(row["frame"]), int(row["point"])
            position = SEATS.index(row["position"])
            team, depth = divmod(position, 3)
            assert team == player // 3
            x, z = float(row["ball_x"]), float(row["ball_z"])
            previous = self.previous.get(player)
            self.previous[player] = (frame, x, z)
            count = int(row["returns"])
            if count > self.counts[player]:
                self.returned.add(player)
                self.positions.add(position)
                self.spin.add(float(row["spin"]))
            self.counts[player] = count
            if player >= len(self.order):
                continue
            if not hits or team == hitter // 3 or not previous or previous[0] != frame - 1:
                continue
            key = (row["match"], point, hits, player)
            missing = len(self.returned) < 6 or len(self.positions) < 6
            if key in self.attempted or hits >= (17 if missing else 5):
                continue
            if player in self.returned and position in self.positions and (hits + point) % 3 > depth:
                continue
            dz = z - previous[2]
            gap = float(row["player_z"]) - z
            if not (0 < dz < 8 and 3 < gap < 10 + 5 * dz):
                continue
            self.attempted.add(key)
            hand = -1 if x + 5 * (x - previous[1]) < float(row["player_x"]) else 1
            device = self.order[player]
            rest = 114 + 2 * device
            # Send lower shots if the opposing front player has yet to
            # reach a volley. Only the game's own contact counts as a hit.
            low = point >= 2 and (1 - team) * 3 not in self.positions
            # Exercise both spin decisions through raw motion reports, then
            # a straight stroke. The first sample picks the racket hand.
            if -1 not in self.spin:
                path = SLICE
            elif 1 not in self.spin:
                path = TOPSPIN
            else:
                path = [(32, 0), (56, -42 if low else 0)]
            for dx, dz in path + [(0, 0)]:
                os.write(fds[device], bytes([0x31, 0, 0, rest + hand * dx, 128, 154 + dz, 253]))


def attach(path, stack):
    master, slave = pty.openpty()
    stack.callback(os.close, slave)
    tty.setraw(slave)
    # One complete report per read, as with hidraw. 0xfd terminates each
    # record after its 6 input bytes. No sample below contains that byte.
    attributes = termios.tcgetattr(slave)
    attributes[3] = termios.ICANON
    for code in (termios.VEOF, termios.VERASE, termios.VKILL, termios.VEOL2):
        attributes[6][code] = b"\0"
    attributes[6][termios.VEOL] = b"\xfd"
    termios.tcsetattr(slave, termios.TCSANOW, attributes)
    os.set_blocking(master, False)
    path.unlink(missing_ok=True)
    path.symlink_to(os.ttyname(slave))
    return master


def check(opts):
    order = [1, 2, 0] if opts.trio else ORDER
    count = len(order)
    drop = [2] if opts.trio else [2, 5]
    grip = 1 if opts.trio else 3
    with ExitStack() as cleanup:
        root = Path(cleanup.enter_context(tempfile.TemporaryDirectory()))
        paths = [root / str(n) for n in range(count)]
        fds = [attach(path, cleanup) for path in paths]
        cleanup.callback(lambda: [os.close(fd) for fd in fds if fd is not None])
        cmd = [str(opts.binary.resolve(strict=True)), "--disc-dir", str(opts.disc.resolve(strict=True)),
               "--six-player"]
        if opts.trio:
            cmd.extend(["--players", "3"])
        if opts.menu:
            cmd.extend(["--match-menu", "--best-of", "3", "--frame-stats"])
        else:
            cmd.append("--rotate")
        for path in paths:
            cmd.extend(["--wiimote", str(path)])
        if opts.render:
            cmd.extend(["--render", "--audio"])
            if not opts.full_rate:
                cmd.append("--half-rate")
        rally = Rally(order) if opts.rally else None
        output = subprocess.DEVNULL
        if rally:
            cmd.append("--rally-csv")
            output = subprocess.PIPE
        proc = cleanup.enter_context(subprocess.Popen(cmd, stdout=output, stderr=subprocess.PIPE))
        cleanup.callback(lambda: proc.kill() if proc.poll() is None else None)
        log = b""
        stderr = proc.stderr.fileno()
        streams = [stderr, proc.stdout.fileno()] if rally else [stderr]
        deadline = time.monotonic() + 420
        due = 0
        claim = server = expected_server = None
        infinity = float("inf")
        menu_at, configured = infinity, False
        practice, grip_reset, back_to_menu = [], False, False
        first_interval_limit = None
        claim_at = pause_at = resume_at = toss_at = swing_at = exit_at = again_at = infinity
        paused = resumed = matches = points = serves = replays = 0
        swings, lost, reassigned = set(), set(), set()
        held, release_prompts = None, 0
        release_at = infinity
        measured = []
        while proc.poll() is None:
            now = time.monotonic()
            if now > deadline:
                raise TimeoutError("Did not resume and serve in time")
            for fd in select.select([*streams, *[f for f in fds if f is not None]], [], [], 0.003)[0]:
                if rally and fd == proc.stdout.fileno():
                    rally.read(fd, fds)
                    continue
                if fd != stderr:
                    os.read(fd, 4096)
                    continue
                log += os.read(stderr, 4096)
                while b"\n" in log:
                    raw, log = log.split(b"\n", 1)
                    line = raw.decode(errors="replace")
                    print(line, flush=True)
                    if line.startswith("[six] Player 1, choose a match."):
                        menu_at = now
                    if line.startswith("[six] Practice swing from player "):
                        practice.append((int(line.split()[5].strip(",")), line.split()[6].strip(".")))
                    if line == f"[six] Player {grip + 1} reset their grip.":
                        grip_reset = True
                    if line == "[six] Back to match setup.":
                        back_to_menu = True
                    if line.startswith("[six] Starting best of"):
                        assert line == "[six] Starting best of 1, rotation on, FPS on.", line
                        configured = True
                    if "Tennis present intervals (" in line and resumed and first_interval_limit is None:
                        first_interval_limit = float(line.split("max ")[-1].split()[0])
                    if ": press A+B" in line:
                        claim = order[SEATS.index(line.split(":")[0])]
                        claim_at = now + 0.14
                    if line.startswith("Release A+B"):
                        claim = None
                    if "tennis scene enter returned" in line:
                        again_at = infinity
                    if line == "[six] Selected Play Again.":
                        replays += 1
                    if line.startswith("[six] Point"):
                        points += 1
                        words = line.split()
                        expected_server = f"[six] Player {words[4]} at {words[-1]}"
                    if line.endswith(", press A to toss."):
                        assert line.split(",")[0] == expected_server, line
                        server = order[int(line.split()[2]) - 1]
                        if not paused:
                            pause_at = now + 0.04
                        else:
                            toss_at = now + 0.2
                    if line.startswith("[six] Paused."):
                        paused += 1
                        pause_at = infinity
                    if line.startswith(("[six] Six ready.", "[six] All ready.")):
                        if not lost:
                            # Drop streams while paused. The others
                            # should never be asked to claim or calibrate again.
                            for player in drop:
                                index = order[player]
                                os.close(fds[index])
                                fds[index] = None
                        else:
                            resume_at = now + 0.35
                    if line.startswith("[six] Lost Player "):
                        seat = int(line.split()[3].rstrip(".")) - 1
                        lost.add(seat)
                        index = order[seat]
                        fds[index] = attach(paths[index], cleanup)
                        if seat == drop[0]:
                            # Wake this remote with the claim buttons down.
                            # The game should explain how to make a fresh press.
                            held = index
                    if line.startswith("[six] Reconnect and press A+B for "):
                        seat = int(line.split()[-1].rstrip(".")) - 1
                        claim = order[seat]
                        claim_at = now + 1.3
                    if line.startswith("[six] Let go of A and B"):
                        assert paused and held == claim, line
                        release_prompts += 1
                        # Holding through many polls must not repeat the hint.
                        release_at = now + 0.6
                        claim_at = now + 1.2
                    if line.startswith("Assigned ") and paused:
                        reassigned.add(int(line.split()[2]) - 1)
                        claim = None
                    if line.startswith("[six] Resumed."):
                        resumed += 1
                        resume_at = infinity
                        toss_at = now + 0.3
                    if line.endswith(", swing now!"):
                        assert line.split(",")[0] == expected_server, line
                        toss_at = infinity
                        swing_at = now
                    if "First swing from" in line:
                        swings.add(int(line.split()[-1]) - 1)
                    if line.startswith("[six] Input in match "):
                        words = line.split()
                        assert int(words[8]) > 0 and float(words[11]) > 0, line
                        measured.append((int(words[4]), int(words[7].rstrip(","))))
                    if "served at depth" in line:
                        serves += 1
                        if not rally and (matches or not opts.rematch):
                            exit_at = now + 0.35
                    if line.startswith("[six] Match "):
                        matches += 1
                        if opts.rematch and matches == 1:
                            again_at = now + 0.4
                        else:
                            exit_at = now + 0.35
            if now < due:
                continue
            due = now + 0.01
            for i, fd in enumerate(fds):
                if fd is None:
                    continue
                buttons = 0
                test_swing = test_z = 0
                if (i == held and now < release_at) or (i == claim and now >= claim_at):
                    buttons = 0x0C00
                if menu_at <= now and not configured:
                    # The last player cannot start or change a match. Hold each button
                    # through multiple polls to catch repeated toggles.
                    elapsed = now - menu_at
                    if i == order[-1] and .1 < elapsed < .3:
                        buttons = 0x0802
                    if i == order[0]:
                        if .5 < elapsed < .7:
                            buttons = 0x0001
                        if .8 < elapsed < 1.0:
                            buttons = 0x0200
                        if 1.1 < elapsed < 1.3:
                            buttons = 0x0100
                        if 2.0 < elapsed < 2.2 or 3.9 < elapsed < 4.1:
                            buttons = 0x0010
                        if 2.5 < elapsed < 2.7 or elapsed > 4.5:
                            buttons = 0x0800
                    if i == order[grip] and 2.3 < elapsed < 2.5:
                        buttons = 0x0400
                    if 3.0 < elapsed < 3.2:
                        player = order.index(i)
                        # Spread warm-up motions over multiple polls.
                        path = ([(44 + 8 * i, 0)], SLICE, TOPSPIN)[player % 3]
                        index = min(int((elapsed - 3.) / .024), len(path) - 1)
                        test_swing, test_z = path[index]
                        if player % 2:
                            test_swing *= -1
                if i == order[1] and (now >= pause_at or now >= resume_at):
                    buttons = 0x0010
                if (i == server and now >= toss_at) or (i == order[0] and now >= again_at):
                    buttons = 0x0800
                if i == order[-1] and now >= exit_at:
                    buttons = 0x8000
                x = 114 + i * 2 + test_swing + (60 if swing_at <= now < swing_at + 0.12 else 0)
                report = bytes([0x31, buttons & 255, buttons >> 8, x, 128, 154 + test_z, 253])
                try:
                    os.write(fd, report)
                except BlockingIOError:
                    pass
        print((log + proc.stderr.read()).decode(errors="replace"))
        assert proc.returncode == 0, proc.returncode
        assert configured == opts.menu
        if opts.menu:
            assert sorted(practice) == [(i + 1, "backhand" if i % 2 else "forehand") for i in range(count)], practice
            assert grip_reset and back_to_menu
            print("PASS simultaneous warm-up swings, grip reset and setup controls")
        assert paused == resumed == 1
        assert release_prompts == 1 and now >= release_at
        assert lost == reassigned == set(drop)
        assert swings == set(range(count)) and serves >= 1, swings
        assert replays == int(opts.rematch)
        if opts.rematch:
            assert matches == (2 if rally else 1) and points >= 5 and serves >= 5
        if rally:
            assert matches == rally.match == 1 + int(opts.rematch)
            assert measured == [(m + 1, p + 1) for m in range(matches) for p in range(count)], measured
            if opts.menu:
                # The two replaced remotes take several seconds to reclaim.
                # A pre-pause frame must not start the first resumed interval.
                assert first_interval_limit is not None and first_interval_limit < 2000, first_interval_limit
            rally.verify()
        print(f"PASS pause, reconnect, calibrate, serve, swings on {count} remotes and HOME")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("disc", type=Path)
    parser.add_argument("--render", action="store_true")
    parser.add_argument("--menu", action="store_true", help="Choose a rotating match on the TV")
    parser.add_argument("--full-rate", action="store_true", help="Draw every frame when rendering")
    parser.add_argument("--rematch", action="store_true")
    parser.add_argument("--trio", action="store_true", help="Exercise three remotes against three CPUs")
    parser.add_argument("--rally", action="store_true", help="Play a full match through the TTYs")
    options = parser.parse_args()
    if (options.menu or options.full_rate) and not options.render:
        parser.error("--menu and --full-rate need --render")
    check(options)
