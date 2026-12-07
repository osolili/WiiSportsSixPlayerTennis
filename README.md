# Wii Sports Six-Player Tennis

The goal is to play a full game of Wii Sports Tennis with six people in the same room, each swinging their own Wii Remote. Each team has a front player, a middle player, and a third player deeper in the backcourt. The game moves the players into position and each person times their own swing, as in the original Tennis. This repository holds the design for that mode. The first hardware target is a Raspberry Pi 4 running 64-bit Linux with a TV and a powered IR bar.

## From a WBFS dump to a modded game

1. The player supplies a WBFS dump from their own legally obtained copy of Wii Sports. The first supported target is USA Revision 1 (`RSPE01_01`). SportsCompiled already documents how to extract and verify that revision's executable locally. [Extraction and verification](https://github.com/osolili/SportsCompiled/blob/main/docs/port-plan.md)
2. SportsCompiled translates the PowerPC executable into C++ that can be compiled for the host. To edit Tennis at a high level, we still need to recover the relevant types and behavior from the verified game. The first deliverable is readable C or C++ for a small part of Tennis, with named players, teams and court positions, plus a repeatable way to substitute it for the translated routine in a local build.
3. First build that recovered routine with the original doubles behavior. Once it passes the same gameplay checks as the unmodified translation, apply this repository's original C++ changes to the editable Tennis code and rebuild. Keep the rest of the game on the existing translation while recovering more routines as needed. The mod should survive regenerating the local source from a fresh dump.
4. Build a native executable and load assets extracted from the same dump. Keep the disc, extracts, generated game source, and game-containing binaries on the player's machine. This repository is for the mod's original code, build instructions, and tests. Use `work/` for local game-derived files and `build/` for build outputs.

The broader porting goal is to make recovered game systems editable in C or C++ and compile them for multiple devices. A small doubles-compatible change on Linux x86-64 and ARM64 would demonstrate that workflow before we take on the entire Tennis mode.

## What we can build on

| Dependency | Existing evidence | What we need for this mod |
| --- | --- | --- |
| Native Tennis | SportsCompiled's scripted one-player Single Game serves, scores, and reaches results on desktop. [Tennis checks](https://github.com/osolili/SportsCompiled/blob/main/docs/startup-probe.md#check-a-scripted-tennis-match-serve-point-and-game) | Capture original doubles rallies to compare player selection, automatic movement, racket contact and scoring as routines are recovered. |
| Source recovery | The port uses function addresses from the matching decompilation of this revision to guide translation. [Port plan](https://github.com/osolili/SportsCompiled/blob/main/docs/port-plan.md) · [ogws](https://github.com/doldecomp/ogws) | Identify where Tennis predicts the ball's path, chooses a player to intercept it, and moves that player. Verify each interpretation against observed rallies. |
| Physical controllers | The Linux port has Wii Remote input and its virtual Bluetooth device has four slots. Physical pairing remains a hardware test. [Input status](https://github.com/osolili/SportsCompiled/blob/main/STATUS.md) | Demonstrate six independent host input streams, then map them to six Tennis players. Audit the four-slot assumptions in the guest input path, player setup and match state. Test pointer selection with the IR bar and swings from motion reports. |
| Raspberry Pi 4 | ARM64 Bowling scored under QEMU. The graphical run used the development PC's GPU. [Pi 4 checks](https://github.com/osolili/SportsCompiled/blob/main/docs/raspberry-pi-4.md) | Play stock Tennis on a physical Pi with a real remote and IR bar. Record resolution, median and 95th-percentile frame times, audio continuity and swing response during a rally. Repeat under six-player load. |

## Building the third layer

**Start with one decision in doubles.** Replay a short shot and a deep lob from fixed inputs. Trace the predicted intercept, which teammate moves, and where they meet the ball. Replace the smallest routine responsible for that decision with readable C++ and compare its decisions, contact timing and resulting score on the same inputs. This gives us a concrete place to add a third candidate.

**Give all three teammates useful court space.** Start with three depth zones on each side, with the new player behind the existing pair. Measure the available space behind the baseline and adjust starting positions, movement bounds, camera framing and court geometry where needed. Keep playable movement space and the lines used for calling balls in or out independently configurable. Exercise short volleys, shots between zones and deep lobs. When two players can reach a shot, the movement logic needs a stable choice and a handoff when the first player can no longer reach it.

**Carry six identities through a match.** Extend team selection, remote assignment, player creation, serve and receive order, side changes and results. Each remote must drive only its assigned racket, even when two teammates swing together. A useful early hardware test is to connect six remotes on the target Pi and log each one's buttons and motion during simultaneous swings. That can run independently of court changes and will show whether the chosen Bluetooth setup can sustain all six.

**Finish on the couch.** Six people choose sides, serve, rally, score, change ends when the rules call for it, and reach results in a rendered game on the Pi 4. Include a rally where the new back player on each side can return a lob. Compare frame times and input response with stock Tennis on the same Pi, resolution, and display. Record the measurements alongside the players' assessment of whether swings feel on time. Keep the original doubles mode available as the baseline.
