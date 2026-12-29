# Rules for anyone working on this repository, human or AI

Unbound ships as a proxy `dinput8.dll` for Mirror's Edge (2008, `MirrorsEdge.exe` 1.0.1.0, 32-bit Unreal Engine 3).
Keep controls responsive, prompts accurate and the UI sharp.

## What must stay true
- By default the frame rate is uncapped. Every frame runs one real game step. Players can set a frame rate limit.
- The optional **Original (62 Hz)** mode steps the world at 62 Hz. Rendering stays independent of that choice.
- Support 30, 62, 144, 500, 1000 FPS and beyond. Never hard-code 500 as a limit or a special case.
- Aim for distance, height and timing within 1% of the 62 Hz reference. See [known exceptions](docs/SPEEDRUN.md#remaining-differences-and-unverified-tricks).
- Use elapsed time (`dt`) for rate fixes. In **Every frame** mode, never interpolate the player or skip ticks.
- Keep input delay low. Never queue frames or add waits to input, movement or the camera. Measure input delay before
  and after changes to frame timing, threads or presentation. AMD Anti-Lag 2 is optional where the renderer supports it.
- Check the original bytes before every patch. On a mismatch, log it and leave that site alone.
- Keep slow or blocking work out of `DllMain`. `Module::early` installs hooks only. The sole exception is a startup retry
  of up to 32 ms if another program locks `unbound.ini`. Early hooks need the player's settings before installation.

## Layout
- `src/core` loader, hooks, settings, log. `src/<area>` one file per fix; a file registers itself with `UB_MODULE`. Stay in your files.
- A test run counts only if the level is complete: `lab.ready(p)`, or the line ` start: ready, ` in the log. Half-loaded levels still count frames.
- `tools/check.py` offline checks. `tools/lab.py` starts isolated test runs. `docs/` guides for players, `docs/dev/` engineering notes.

## Before you say something is done
1. `build.bat` builds with no errors and no new warnings in `src`.
2. `python tools/check.py` passes. It compares every patch with the real game file. Report missing game checks as skipped.
3. If behaviour changed: a measurement before and after, same scene, with average FPS, 1 % low and frame time. State what you did not test.

## Never
- Commit decompiled game code, game files, or code from GPL projects (Mirror's Edge Tweaks is GPL: method only, no code).
- Replace a file in a game folder without a backup and a note on how to undo it.
- Publish, push, or contact an author without the maintainer's approval.

## Commits
Small, one topic, message says why. Generated changes are reviewed and tested before they are merged.
