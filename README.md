# Wii Sports Six-Player Tennis

Play three on three, with a front, middle and back player on each team. The game moves the players. Each of the six people controls one racket with a Wii Remote. The match uses the court, physics, scoring and assets from your own USA Revision 1 copy of Wii Sports.

The [December 2027 goal](https://github.com/osolili/SportsCompiled/blob/main/docs/roadmap.md) is to take a Raspberry Pi to a friend's house and play a full match and a rematch with six people, six remotes and TV audio at **60 displayed FPS**. Test on a physical Pi 4 first, then switch back to stock doubles on the same installation.

The separate native executable already runs on Linux x86-64 and in ARM64 emulation. Tests have reached results with all six players returning the ball. A physical Raspberry Pi, six radio links and the timing of real swings still need testing. This is an experimental local mod for SportsCompiled.

## Play with fewer controllers

From the private Pi bundle, open `pi-first-game.md` for the [three-remote tutorial](https://github.com/osolili/SportsCompiled/blob/main/docs/pi-first-game.md). Run the following commands one at a time in a desktop terminal. Only the one-time system setup uses sudo.

```sh
./play.sh pi-test
sudo sh scripts/setup-wiimotes.sh
./play.sh pair 3
./play.sh check-motion 3
./play.sh party --players 3
```

For a timing report, use `./play.sh pi-test --players 3` after pairing. Finish the match and press HOME at results. The new `summary.json` includes frame timing, sound and per-player input gaps even if you rotate. `./play.sh party` remains the usual way to play without saving a report.

Red gets the three remotes. The computer plays Blue. Use 1 through 6 for the number of human players, filling Red first in the order shown below. In a solo game, try `./play.sh party --players 1 --rotate` to play every position. Computers watch the incoming ball, choose a racket hand and vary their timing, strength and lift. They use the same motion detector and hit checks. A computer never takes over a lost remote, and a live match has no rally length limit.

## Play

Run these commands **in SportsCompiled**, next to `play.sh`, or in the private Pi bundle built from both projects. See [Build from source](#build-from-source) if you have a fresh checkout.

```sh
./play.sh demo --rotate --fps
./play.sh party
./play.sh stock --wiimote auto --wiimote auto --sensor-bar above
```

The demo plays a scripted match without any controllers. The second command waits for six. The last command returns to the ordinary game with two remotes. Choose `above` or `below` to match your powered sensor bar for stock menus. The six-player launcher takes you directly to Tennis, so it only needs motion and buttons.

1. [Pair the remotes and allow hidraw access](https://github.com/osolili/SportsCompiled/blob/main/docs/wii-remotes-linux.md). Leave enough room to swing and use the wrist straps. You can launch before all six paired remotes wake up.
2. Start with A and B released. When the screen asks for your position, press **A+B** together. Claim one at a time. Check the four LEDs against the table below. If two people claim together, release both sets of buttons and retry.
3. Release A+B and hold your starting pose still. When all six are ready, Player 1 chooses the match length with left and right, toggles rotation with **1** and the FPS counter with **2**, then starts with **A**. Look for your player number before each toss.
4. The indicated server presses **A** to toss, then swings. Look for your number and LEDs at the bottom of the screen. The top strip shows **F**ront, **M**iddle and **B**ack. When rotation is on, your player number and LEDs stay the same. Time your own return as the ball reaches your player. Return to your starting pose between strokes. A teammate deeper on the court can still play a missed shot.
5. Press **+** to pause. A lost or silent remote pauses the match too. Wake it with **A** and let go of both buttons. Press **A+B** together to reclaim the missing player's seat, release and hold still. When everyone is ready press **+** to resume. At results press **A** for a rematch. **HOME** exits.

At setup, Player 1 can press **+** to check everyone's swing. Match your number and blue lights to a row. Swing and return to your starting grip until your row says **Ready**. It shows the last forehand or backhand and how much power the game assigned. To change just your grip, press **B**, release it and hold still. This clears your practice count. Player 1 presses **+** again to return to setup. These practice swings never affect the score.

**Try a spin return.** Start with a straight motion for a flat shot. A short curved stroke can produce slice and a longer rolling motion can add topspin. Look for **Slice** or **Topspin** next to your power in warm-up. The mod measures how the acceleration changes during your swing. It needs at least three distinct samples for spin. The thresholds have been tested with simulated motions and still need tuning with physical remotes.

| Number | Initial position | LEDs |
| --- | --- | --- |
| 1 | Red front | 1 |
| 2 | Red middle | 2 |
| 3 | Red back | 3 |
| 4 | Blue front | 4 |
| 5 | Blue middle | 1 and 2 |
| 6 | Blue back | 3 and 4 |

Use `./play.sh six --best-of 3 --rotate --fullscreen --fps` to skip match setup. The allowed lengths are `1` (default), `3` or `5`. Add `--match-menu` to change the defaults from the couch. Without rotation, players keep their positions. With rotation they move from front to middle to back to front after each point. Each player keeps their number and LEDs. The guest game's serving side and score determine who tosses next. There is no separate six-person Mii picker.

Each successful serve or return gives the hitter a short pulse on supported system-paired remotes. Use `./play.sh check-six --rumble > controllers.csv` to test the motors in player order after recording motion. The supplied device rule covers the remote's force feedback device. Reinstall it and reconnect the remotes if you used an older version. Play continues without feedback if Linux cannot access the motor. Pass `--no-rumble` to `party` or `six` to disable it.

To test sustained play, run `./play.sh benchmark --sports six --rotate --best-of 3 --minutes 30 --fullscreen`. This plays scripted matches until at least 30 minutes of active play have elapsed, then finishes the last match. Menus, replays outside active play and match setup take extra time.

The FPS counter averages completed presentations over a second of play. Use `--frame-stats` to compare that rate with game updates and check the largest gap. Party enables both. Use `--half-rate` to skip alternate match draws while continuing to process input and sound. Use `--mute` for a silent run. You can repeat `--wiimote SPEC` to select particular devices. Unspecified slots use automatic discovery. Named devices open first. Seat assignment always follows the claims on screen.

## Build from source

Keep both checkouts side by side. The scripts look for SportsCompiled in `../WiiRecompMasterDir`. Set `SPORTSCOMPILED_DIR` if yours is elsewhere. From SportsCompiled, [verify and translate the executable](https://github.com/osolili/SportsCompiled/blob/main/docs/port-plan.md#reproduce-the-local-translation), [extract the disc](https://github.com/osolili/SportsCompiled/blob/main/docs/startup-probe.md#mount-a-local-disc) and configure the [Aurora renderer](https://github.com/osolili/SportsCompiled/blob/main/runtime/renderer/README.md). Keep the disc, translated code, binaries and captures local.

From **this repository**, build the game. The build directory argument is relative to SportsCompiled. The script selects all translated functions and links the C++ mod as `six-player-tennis`. The ordinary `startup-probe` executable remains available.

```sh
./build-game.sh --aurora-build work/rspe01_01/renderer-build
port=${SPORTSCOMPILED_DIR:-../WiiRecompMasterDir}
"$port/play.sh" demo --best-of 3 --rotate --check-rematch
```

The headless version needs the translation and extract, with no display or Vulkan. These commands exercise the stock-compatible routines, then test the six-player game.

```sh
./build-game.sh --check
port=${SPORTSCOMPILED_DIR:-../WiiRecompMasterDir}
game=$port/work/rspe01_01/native-probe/six-player-tennis
disc=$port/work/rspe01_01/disc
"$game" --check-tennis-targets
"$game" --disc-dir "$disc" --check-tennis-targets
"$game" --disc-dir "$disc" --check-six-player --rotate --check-rematch
python3 tests/check_game_pty.py "$game" "$disc" --rally --rematch
python3 tests/check_game_pty.py "$game" "$disc" --trio --rally --rematch
```

The scripted game supplies button and motion samples to the swing logic. It requires a return by every player and in every position, a deep lob returned by each side and a valid match winner. On the opening point the script tries to sustain a rally for 24 shots. A miss still ends the rally. Live matches have no shot limit. The last test uses six independent pseudo-terminals to exercise the live controller path, including pause, a two-controller disconnect, rejoining, rotation, returns, rematch and exit. Add `--render --menu --full-rate` with the Aurora executable to test TV setup and simultaneous practice swings as well.

## Edit the match

The port recovers selected doubles routines in `runtime/tennis/` and compares them to the local translation. This mod supplies the extra players and rules through `runtime/tennis/match_mod.h`. Regeneration of the local translation leaves the edits in both projects intact.

All six players use the human skill settings. This keeps power, lift and spin ranges equal even when a player inherits a CPU opponent's model or switches ends. The scripted match checks the settings before each point. The game receives the lobby's match length through its own button handler and `Play Again` through its results handler.

Movement uses the port's C++ version of `0x802181D8`. Each middle player has an independent depth range. Front players can move out to 33 court units from the net. Middle players recover at 72 and can approach to 65. After a return they aim for the gap between their two teammates, with a limit on lateral movement. These settings leave more space for the net player to volley.

| Source | What to change |
| --- | --- |
| [court.h](src/court.h) | Movement zones, prediction ranking, lob thresholds and rotation. Movement bounds are independent of the lines used to score the point. |
| [tennis_mod.cpp](src/tennis_mod.cpp) and [game_calls.h](src/game_calls.h) | Creation of the two extra middle players, guest calls, player ownership, point setup, hits and rematches. Six host inputs remain separate from the guest's four controller slots. |
| [remote_court.h](src/remote_court.h), [rest_calibration.h](src/rest_calibration.h) and [stroke.h](src/stroke.h) | Claims, steady pose, swing onset, forehand or backhand, power, lift and the swing arc. |
| [shot.cpp in SportsCompiled](https://github.com/osolili/SportsCompiled/blob/main/runtime/tennis/shot.cpp) | Direction from the racket face and tilt, adjustments for depth, speed from the hitter's power and lift, the change of coordinates at the far end of the court and the spin vector. Edit the inputs in `ReturnShot` in this mod to keep adjustments specific to 3v3. |
| [match_view.h](src/match_view.h) and [tennis_overlay.cpp](src/tennis_overlay.cpp) | Lobby, setup, player labels, score, serve prompts, FPS counter, reconnect and results. |

To trace a match from the SportsCompiled directory, use `mkdir -p work` and `./play.sh six --rotate --rally-csv > work/match.csv`. The same flag works with `demo`. Each active frame records player number and current position separately, server, toss age, last hitter, player and ball coordinates, swings, contacts, returns, power, lift and swing spin (negative for slice, positive for topspin). Coordinates use each player's side of the court. Diagnostics stay on stderr. Disable CSV output for frame-rate measurements.

## Check six controllers on Linux

The court check uses SportsCompiled's Linux Wii Remote backend. It runs without a disc, display or IR bar. Build it with a C++20 compiler on desktop Linux or 64-bit Raspberry Pi OS. The build looks for the port in `../WiiRecompMasterDir`. Set `SPORTSCOMPILED_DIR` to the port checkout if it lives elsewhere.

Pair and connect six Wii Remotes or Wii Remote Plus controllers and give your desktop user read/write access to their hidraw nodes. Run these commands from this repository. [Linux pairing and permissions](https://github.com/osolili/SportsCompiled/blob/main/docs/wii-remotes-linux.md)

```sh
./build.sh
mkdir -p work
./build/court-check > work/rally.csv
```

1. Start with A and B released. When your position appears in the terminal, press both buttons on your remote. Red claims front, middle and back, then Blue does the same. Each remote can claim one position.
2. Release the buttons and hold your starting pose. The check waits for 200 ms of steady acceleration from each remote, with all three axes within 12 counts of the starting sample and no gap over 100 ms between samples. If calibration times out, the terminal names the positions that still need a baseline. At the swing prompt, swing together. To retry, return to the starting pose first.
3. After all six motion onsets arrive within 250 ms, the check records five more seconds. Keep moving or pressing buttons to see each player's input in the CSV. The terminal reports each position's report count, mean reports per second and longest gap between host reads. Exit status 0 indicates all six inputs passed. A disconnect or a gap over 500 ms during the five-second follow-up fails the check. The default wait for each claim, calibration and the group swing is 60 seconds. Use `--timeout SECONDS` to change it.

To test three remotes on your own, use `./build/court-check --individual 3 > work/rally.csv`. This waits for one swing on each remote in any order. The simultaneous six-person check keeps its 250 ms limit.

The CSV contains one row per decoded report from the swing prompt onward, with elapsed microseconds, court position, decimal Wii button mask and three accelerometer bytes. Reports drained in one poll share a host timestamp. A motion onset is a departure of at least 32 counts on any axis from the released starting pose. Returning within 12 counts on all axes arms another onset. These thresholds measure host input delivery. In-game racket contact and Bluetooth performance on a physical Pi still need separate tests.

### Run the controller tests

Run `./build.sh --test` with a native compiler to verify calibration, movement zones, handoffs, rotation and swing logic with synthetic samples. It needs no controllers or special device access.

In an isolated Linux guest with `hid-wiimote`, `evdev` and `uhid` loaded, run the following with access to `/dev/uhid` and its hidraw and input event devices. Use a guest with no other hidraw devices. The test uses the companion SportsCompiled test fixture to create three virtual remotes of each model. It claims in a different order from device creation, compares every captured row with the sending player's input and checks six motor start/stop pairs in player order.

```sh
python3 tests/check_court_uhid.py ./build/court-check
```

All eight integration cases passed on 64-bit Raspberry Pi OS in QEMU's Pi 4 model. They cover three remotes swung one at a time, six coordinated swings, movement during calibration, a remote going silent before calibration completes, a sixth onset arriving 600 ms late, a silent stream after the swing, a disconnected remote and a five-remote startup.

To test live startup in that same isolated guest, run `python3 tests/check_game_uhid.py "$game" "$disc"` with the headless paths from above. It starts with five devices, adds a sixth, replaces the server's controller and resumes. All six swing. Only the server's replacement should receive the pulse and stop commands. Passing virtual tests establishes software behavior. Use the standalone check and a real match to assess the physical setup.
