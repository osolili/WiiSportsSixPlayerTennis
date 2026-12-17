"""Exercise the live six-remote path in a guest with no other HID devices."""

from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack
import os
from pathlib import Path
import select
import struct
import subprocess
import sys
import time

from check_court_uhid import CLAIM_ORDER, SEATS, create_remote, make_remotes, read_output


def check(binary, disc):
    with ExitStack() as cleanup:
        fds = make_remotes(cleanup, len(SEATS) - 1)
        teardown = cleanup.enter_context(ThreadPoolExecutor(max_workers=1))
        child = cleanup.enter_context(subprocess.Popen(
            [str(binary.resolve(strict=True)), "--disc-dir", str(disc.resolve(strict=True)), "--six-player"],
            stderr=subprocess.PIPE, stdout=subprocess.DEVNULL))
        cleanup.callback(lambda: child.kill() if child.poll() is None else None)
        stderr = child.stderr.fileno()
        streaming = set()
        interrupted = set()
        recovered = set()
        pending = b""
        log = ""
        claim = None
        server = None
        pulses = []
        finish_by = None
        swings = set()
        served = False
        toss = False
        swinging = False
        lost_fd = removal = None
        rejoining = resumed = resume = False
        next_report = 0
        deadline = time.monotonic() + 900
        while child.poll() is None:
            if time.monotonic() >= deadline:
                raise RuntimeError(f"Timed out before a live serve and HOME exit.\n{log}")
            for fd in select.select([stderr, *fds], [], [], 0.005)[0]:
                if fd != stderr:
                    output = read_output(fd)
                    if output[:1] == b"\x10":
                        assert swinging and fd == lost_fd, (output, fds.index(fd), log)
                        pulses.append(output)
                    if output == bytes.fromhex("12 04 31"):
                        streaming.add(fd)
                        if fd in interrupted:
                            recovered.add(fd)
                        if fd == lost_fd and rejoining:
                            claim = fds.index(fd)
                            press_at = time.monotonic() + 0.3
                    continue
                pending += os.read(stderr, 4096)
                while b"\n" in pending:
                    raw, pending = pending.split(b"\n", 1)
                    line = raw.decode()
                    log += line + "\n"
                    if ": press A+B" in line:
                        claim = CLAIM_ORDER[SEATS.index(line.split(":")[0])]
                        press_at = time.monotonic() + 0.15
                    elif line.startswith("Release A+B"):
                        claim = None
                        # Two remotes stop their accelerometer streams
                        # during setup. Preserve the other four seats.
                        for i, data in [(0, "20 00 00 10 00 00 90"), (3, "30 00 00")]:
                            interrupted.add(fds[i])
                            streaming.discard(fds[i])
                            report = bytes.fromhex(data)
                            os.write(fds[i], struct.pack("<IH", 12, len(report)) + report)
                    elif line.startswith("[six]"):
                        print(line, flush=True)
                        if line.startswith("[six] 5 of 6 connected.") and len(fds) == 5:
                            fd = os.open("/dev/uhid", os.O_RDWR | os.O_NONBLOCK)
                            cleanup.callback(os.close, fd)
                            fds.append(fd)
                            create_remote(fd, 0x0330, "Nintendo RVL-CNT-01-TR", b"02:00:00:00:00:06")
                        elif line.endswith(", press A to toss."):
                            server = SEATS[int(line.split()[2]) - 1]
                            assert line.split(",")[0].split()[-1] == server
                            # Lose the server during the first point. Preserve
                            # the other five seats, even if hidraw IDs change.
                            lost_fd = fds[CLAIM_ORDER[SEATS.index(server)]]
                            streaming.remove(lost_fd)
                            removal = teardown.submit(os.write, lost_fd, struct.pack("<I", 1))
                        elif line.startswith("[six] Lost "):
                            assert f"Lost Player {SEATS.index(server) + 1}." in line, log
                            rejoining = True
                        elif line.endswith(", release A+B and hold still."):
                            claim = None
                        elif line.startswith("[six] Six ready."):
                            assert rejoining, log
                            resume = True
                        elif line.startswith("[six] Resumed."):
                            resumed = True
                            resume = False
                            toss = True
                        elif line.endswith(", swing now!"):
                            toss = False
                            swinging = True
                        elif "First swing from" in line:
                            swings.add(SEATS[int(line.split()[-1]) - 1])
                        elif "served at depth" in line:
                            player = SEATS.index(server) + 1
                            assert line.startswith(f"[six] Player {player} {server} served at depth "), log
                            served = True
                            finish_by = time.monotonic() + 1.0
            now = time.monotonic()
            if rejoining and removal is not None and removal.done():
                removal.result()
                removal = None
                create_remote(lost_fd, 0x0306, "Nintendo RVL-CNT-01", b"02:00:00:00:00:07")
            if now < next_report:
                continue
            next_report = now + 0.02
            for i, fd in enumerate(fds):
                if fd not in streaming:
                    continue
                buttons = 0
                if i == claim and now >= press_at:
                    buttons = 0x0c00
                if resume and i == CLAIM_ORDER[1]:
                    buttons = 0x0010
                if toss and i == CLAIM_ORDER[SEATS.index(server)]:
                    buttons = 0x0800
                if (served and swings == set(SEATS) and i == CLAIM_ORDER[-1] and
                        (len(pulses) >= 2 or now >= finish_by)):
                    buttons = 0x8000  # HOME on the sixth claimed remote
                x = 118 + i + (60 if swinging else 0)
                report = bytes([0x31, buttons & 255, buttons >> 8, x, 128, 154])
                os.write(fd, struct.pack("<IH", 12, len(report)) + report)
        log += (pending + child.stderr.read()).decode()
        assert child.returncode == 0 and resumed and served and swings == set(SEATS), log
        assert len(interrupted) == 2 and interrupted == recovered, log
        assert "[six] 5 of 6 connected." in log, log
        assert pulses == [b"\x10\x01", b"\x10\x00"], (pulses, log)
        print("PASS late sixth remote, two mode resets, replaced server, six independent swings, "
              "live serve, server-only rumble on/off and HOME", flush=True)


if __name__ == "__main__":
    check(Path(sys.argv[1]), Path(sys.argv[2]))
