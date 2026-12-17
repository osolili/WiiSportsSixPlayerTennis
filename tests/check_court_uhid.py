"""Exercise court-check through six kernel HID devices in an isolated Linux guest."""
import csv
import os
from pathlib import Path
import select
import struct
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack

port = Path(os.environ.get("SPORTSCOMPILED_DIR", Path(__file__).resolve().parent / "../../WiiRecompMasterDir"))
sys.path.insert(0, str(port / "tests"))
from check_wiimote_uhid import create_remote, read_output

SEATS = ("red-front", "red-middle", "red-back", "blue-front", "blue-middle", "blue-back")
CLAIM_ORDER = (3, 0, 5, 2, 1, 4)
BUTTONS = (1, 2, 4, 8, 16, 256)


def send_report(fd, player, claim, moved, playing):
    buttons = 0x0c00 if claim else BUTTONS[player] if playing else 0
    x = 118 + player + (50 if moved else 0)
    report = bytes([0x31, buttons & 255, buttons >> 8, x, 128, 154])
    os.write(fd, struct.pack("<IH", 12, len(report)) + report)


def make_remotes(cleanup, count):
    fds = []
    for player in range(count):
        fd = os.open("/dev/uhid", os.O_RDWR | os.O_NONBLOCK)
        cleanup.callback(os.close, fd)
        fds.append(fd)
        tr = player % 2
        create_remote(fd, 0x0330 if tr else 0x0306, "Nintendo RVL-CNT-01" + ("-TR" if tr else ""),
                      f"02:00:00:00:00:{player + 1:02x}".encode())
    # A hidraw node can appear while hid-wiimote is still probing.
    # Wait for the kernel's initial player-1 LED write before measuring
    # the application's LED assignment on pre-paired devices.
    ready_devices = set()
    deadline = time.monotonic() + 25
    while len(ready_devices) != count or len(list(Path("/dev").glob("hidraw*"))) != count:
        if time.monotonic() >= deadline:
            raise RuntimeError(f"Expected {count} initialized devices, got {len(ready_devices)}. "
                               "Load hid-wiimote and use a guest without other hidraw devices.")
        for fd in select.select(fds, [], [], 0.02)[0]:
            if read_output(fd)[:1] == b"\x11":
                ready_devices.add(fd)

    return fds


def run_check(program, mode):
    individual = mode == "individual"
    order = (1, 2, 0) if individual else CLAIM_ORDER
    count = 5 if mode == "missing" else len(order)
    with ExitStack() as cleanup:
        fds = make_remotes(cleanup, count)
        capture = cleanup.enter_context(tempfile.TemporaryFile(mode="w+"))
        # hid-wiimote can take several seconds to finish removing a UHID device.
        teardown = cleanup.enter_context(ThreadPoolExecutor(max_workers=1))
        removal = None
        timeout = "20" if mode == "disconnect" else "4"
        args = [program, "--timeout", timeout]
        if individual:
            args.extend(["--individual", "3"])
        if mode == "together" or individual:
            args.append("--rumble")
        child = cleanup.enter_context(subprocess.Popen(args, stdout=capture, stderr=subprocess.PIPE))
        cleanup.callback(lambda: child.kill() if child.poll() is None else None)
        stderr_fd = child.stderr.fileno()
        streaming = set()
        leds = {fd: [] for fd in fds}
        pulses = []
        log = ""
        pending = b""
        next_player = None
        press_at = calibration_at = motion_at = None
        next_report = 0
        deadline = time.monotonic() + 50
        while child.poll() is None:
            if time.monotonic() >= deadline:
                raise RuntimeError(f"{mode} stalled\n{log}")
            ready, _, _ = select.select([stderr_fd, *fds], [], [], 0.005)
            for fd in ready:
                if fd != stderr_fd:
                    cmd = read_output(fd)
                    if cmd == bytes.fromhex("12 04 31"):
                        streaming.add(fd)
                    if cmd[:1] == b"\x11":
                        leds[fd].append(cmd[1])
                    if cmd[:1] == b"\x10":
                        pulses.append((fds.index(fd), cmd))
                    continue
                pending += os.read(fd, 4096)
                while b"\n" in pending:
                    raw, pending = pending.split(b"\n", 1)
                    line = raw.decode()
                    log += line + "\n"
                    if ": press A+B" in line:
                        next_player = order[SEATS.index(line.split(":")[0])]
                        press_at = time.monotonic() + 0.15
                    if line.startswith("Release A+B"):
                        calibration_at = time.monotonic()
                    if line.startswith(("Swing together", "Swing each")):
                        if mode == "calibration-moving":
                            assert time.monotonic() >= calibration_at + 0.65, log
                        motion_at = time.monotonic() + 0.15
            now = time.monotonic()
            if now < next_report:
                continue
            next_report = now + 0.01
            for player, fd in enumerate(fds):
                if fd not in streaming:
                    continue
                claim = player == next_player and now >= press_at and calibration_at is None
                delay = player * 0.65 if individual else (0.6 if mode == "late" and player == 5 else 0)
                moved = motion_at is not None and now >= motion_at + delay
                if mode == "calibration-stale":
                    # Keep the final claimant pressed until red-back's baseline has expired.
                    if player == order[-1] and player == next_player:
                        claim = press_at <= now and (calibration_at is None or now < calibration_at + 0.8)
                    if player == 5 and calibration_at is not None and now >= calibration_at + 0.4:
                        continue
                if mode == "calibration-moving" and player == 5 and motion_at is None and calibration_at is not None:
                    elapsed = now - calibration_at
                    moved = elapsed < 0.65 and int(elapsed / 0.04) % 2 == 0
                if mode == "stall" and player == 5 and motion_at is not None and now > motion_at + 0.3:
                    continue
                if mode == "disconnect" and player == 5 and moved:
                    streaming.remove(fd)
                    removal = teardown.submit(os.write, fd, struct.pack("<I", 1))  # UHID_DESTROY
                    continue
                send_report(fd, player, claim, moved, motion_at is not None)
        log += (pending + child.stderr.read()).decode()
        expected = [(player, cmd) for player in order for cmd in (b"\x10\x01", b"\x10\x00")]
        assert pulses == (expected if mode == "together" or individual else []), (pulses, log)
        if mode == "missing":
            assert child.returncode == 1 and "Found 5 of 6" in log, log
        elif mode == "calibration-stale":
            assert child.returncode == 1 and "red-back: no steady, released accelerometer baseline" in log, log
            assert "Swing together" not in log, log
            capture.seek(0)
            assert not capture.read(), log
        elif mode == "disconnect":
            removal.result(timeout=20)
            assert child.returncode == 1 and "Lost red-back" in log, log
        else:
            if mode == "late":
                assert child.returncode == 1 and "Timed out waiting for six motion" in log, log
            elif mode == "stall":
                assert child.returncode == 1 and "red-back: input paused" in log, log
            elif individual:
                assert child.returncode == 0 and "All swings detected" in log, log
                assert log.count("swing detected.") == count, log
            else:
                assert child.returncode == 0 and "Six motion onsets" in log, log
            assert len(streaming) == count, streaming
            # Linux can enumerate the devices in any order. The final LEDs
            # must identify the claimed seat on the actual physical device.
            for seat, mask in enumerate((16, 32, 64, 128, 48, 192)[:count]):
                history = leds[fds[order[seat]]]
                assert history and history[-1] == mask, (seat, history)
            capture.seek(0)
            seen = set()
            previous = -1
            for row in csv.DictReader(capture):
                player = order[SEATS.index(row["seat"])]
                assert int(row["elapsed_us"]) >= previous, row
                previous = int(row["elapsed_us"])
                assert int(row["buttons"]) in (0, BUTTONS[player]), row
                assert int(row["accel_x"]) in (118 + player, 168 + player), row
                if int(row["accel_x"]) == 168 + player and int(row["buttons"]) == BUTTONS[player]:
                    seen.add(player)
            assert seen == set(range(count)), (seen, log)
            if mode in ("together", "calibration-moving"):
                assert previous >= 5_000_000, previous
                print(log[log.index("Six motion onsets"):].strip(), flush=True)
        print(f"PASS {mode}", flush=True)


if __name__ == "__main__":
    program = str(Path(sys.argv[1]).resolve(strict=True))
    for mode in ("individual", "together", "calibration-moving", "calibration-stale", "late", "stall", "disconnect", "missing"):
        run_check(program, mode)
