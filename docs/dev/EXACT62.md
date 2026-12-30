# Checking Original (62 Hz) one step at a time

Run `build.bat` and then `tools\harness\exact62\build.bat` from the repository root. Both extra DLLs stay in `build/exact62`. The ordinary build, installer and release have no dependency on them.

## What matched on PC 1.0.1.0

**All 5,622 recorded player steps matched the reference bit for bit** with Original (62 Hz) and Automatic mouse smoothing. At 2560×1440, each pair used the same lab profile and identical viewport events dispatched by step. A match includes position, velocity, view, physics, move and its timer, health, Reaction Time and weapon. Step numbers start at zero.

| Route | Preset and FPS limit | Matching player steps |
| --- | --- | ---: |
| Edge time trial | Frames and Ultra, each uncapped, 500, 144 and 60 | 341/341 in each of eight runs |
| Side jump chain | Frames 144 | 620/620 |
| Office time trial | Frames 500 | 1,824/1,824 |
| Rooftop Action, Edge story, seeded random input | Frames 144 | 450/450 |

Edge passed checkpoint one at step 106. Office reached the first of two checkpoints at 594 and included a left wall run, wall kick at 1,745 and jump at 1,797. Office reused the earlier repeat reference with the identical tape. Neither trial was completed.

**The whole world never matched on a step.** Moving actors were out of phase and recorded random draws differed, as they did between reference runs. On Rooftop Action at least one of six bots differed on 448 steps, starting with a patrol cop's Y at step 2 (`C4FC01A9` versus `C4FC01A8`). Positions later diverged by up to 376 game units. A runner could notice enemy placement. Elapsed trial clocks differed by up to 3.82 microseconds on Office. No result here guarantees identical submitted times, enemy encounters, other chapters, physical input or events arriving between steps.

### Isolating the changes

* Automatic uses the game's smoothing flag in Original 62. The game truncates turns without carrying fractions, including in the preview. On Edge, forced Off and Automatic with the game flag clear each matched the smoothing-disabled reference on 341/341 steps. Forced On also matched the enabled reference on 341/341. These controls are separate from the table.
* Loading the reference at 144 Hz before readiness and starting the tape on ready step 81 for Office or 48 for Rooftop Action instead of 63 left each starting Z unchanged. Office gave `458BEAC9` and Rooftop Action `45CEE933`. Before the matrix fix the mod gave `458BEACA` and `45CEE932`.
* Disabling groups of modules on Office narrowed the difference to performance modules, then to the group containing FastTick, then to `[FastTick] MatrixMath=0` alone. With just the new mouse behavior, the chain still matched only 541/620 steps. Y velocity first differed at 540 (`C16951DF` versus `C169513E`). Original 62 now restores the game's matrix multiply and inverse together. Both can round differently and the tests did not separate the two operations. Every frame keeps its optimized functions.

### Input outside the tape

In Original 62, MouseSpeed and EvenMouse leave turns alone. The default stick settings bypass shaping, LateInput is off and quick keys are unassigned. Original 62 also stops translating Wooting key depth into a virtual stick and leaves digital keys active. RawMouse still collects and sums device counts without scaling them. This can affect delivery or prevent lost counts. The tapes start at the viewport and cannot establish identical hardware polling or device timing.

### Cost of the new defaults

One separate before/after pair used the same ready Edge scene, Frames uncapped, Original 62, 2560×1440. In about 5.4 seconds per sample, average FPS went from 1,182.75 to 1,178.26, 1% low from 656.53 to 649.87 and mean frame time from 0.8455 to 0.8487 ms. A single pair cannot establish a throughput change. With the game's smoothing active, free look cannot preview raw turns as early. Synthetic mouse input to finished picture averaged 6.55 ms (95th percentile 11.67 ms, 310 samples), previously 2.85 ms (3.29 ms, 647 samples). These measurements exclude hardware and scanout.

### Earlier results

With the former default Off and fractional carry, each Edge run matched 137/341 steps before yaw and Y diverged. A side jump became a wall climb at step 75. Smoothing alone left a one-unit yaw error. Omitting MouseTurn exposed the chain and Office differences above. Picture-based dispatch also delivered different event counts on some steps. The new comparisons use step dispatch.

Earlier repeat references on Edge, Office and Subway matched all 2,615 player steps despite world differences. A deliberate one-unit yaw error at Edge step 100 produced exactly one mismatch (`BFA1` versus `BFA2`).

## Builds

* **reference** links the proxy, loader, script lookup, viewport and hook helpers with Start, Events and a test recorder. Two inert stubs replace crash reporting and preset migration. No Rate, Engine62, input enhancements, movement, rendering, physics or user interface modules are linked.
* **legacy** uses the full development build with its fixed timer, at EngineRate 0, one picture per step. This is a weaker control because player modules still run. The extra recorder replaces Play in this build and in the candidate.
* **engine62** uses the same player modules with EngineRate 62, the normal picture timer and the normal engine scheduler. The harness uses Engine62's existing Play callbacks immediately around each world call. A launch with a real frame limit takes real time. Changing the clock to accelerate it would also change the code under test.

## Reference write list

The executable on disk never changes. These are the in-process writes to the game image for version 1.0.1.0. MinHook checks the entire expected prefix and writes a five-byte jump. Destinations depend on the load address. The import check uses the loader's resolved address. The fixed clock substitutes for pacing only after the game's own first update.

| Address | Expected | Replacement or purpose |
| --- | --- | --- |
| 011C8150 | 56 8B F1 8B 0D A4 BC FF 01 | E9 rel32, engine entry for Start and initialization |
| 00B38A30 | 51 53 8B 5C 24 24 55 | E9 rel32, block external keys |
| 00B38BF0 | 53 55 56 57 8B D9 33 FF | E9 rel32, block external axes |
| 00404140 | 55 8B EC 83 EC 18 F6 05 20 86 F9 01 01 | E9 rel32, fixed timer |
| 00ECD737 | E8 F4 E0 C8 FF | Keep E8, replace the four displacement bytes at 00ECD738 to bracket UWorld::Tick |
| 01A8B7C8 | Four-byte MSVCR80 rand pointer | Four-byte observer pointer |
| 02027FA8, 01F98618 | Current and previous time | Eight bytes each, previous time plus 1/62 |
| 01F723E0 | Delta time | Eight bytes, 1/62 |

The reference can use `--loading-rate` in place of 62 for the two time writes above until the level is ready. The recorder logs the floating-point control word, MXCSR and the smoothing flag. Only an explicit `--game-smoothing true` or `false` fixture can change the game flag. The lab INI alone did not reliably change the loaded value. After checking the property offset the recorder sets bit `0x800` at `PlayerInput + 0xE4` to the requested value if necessary before the first event. The default reference leaves this field alone.

The observer checks the srand import at 01A8B614 and calls it once with 62001 on the game thread immediately before the tape. This changes the CRT thread's random state. It calls the game's rand for every draw, recording the results only inside the game thread's world call. Other threads, custom generators and draws made while loading are outside the comparison. Start uses the menu command and Enter. Inputs go directly to the original viewport handlers. The game performs its own state changes. No position or checkpoint is written.

## Reproduce

Use the isolated lab environment, with UNBOUND_LAB and GAME_TURN set and a valid turn. Each tag needs a new directory. Run `python tests/exact62_test.py` without the game first.

```text
python tools/harness/exact62/run.py a reference
python tools/harness/exact62/run.py b reference
python tools/harness/exact62/run.py c engine62 --limit 144 --quality frames
python tools/exact62.py compare build/exact62/runs/a/trace.txt build/exact62/runs/b/trace.txt --steps 341
python tools/exact62.py compare build/exact62/runs/a/trace.txt build/exact62/runs/c/trace.txt --steps 341
```

Keep the ready line, DLL hash, module list and identical input.txt files with each pair. Comparison checks the tapes and their step counts when both files are present. The runner copies only lab fixtures to its private instance. Pass the same renderer and city data paths to candidate runs. Preset links come from the menu table. Check the loaded graphics settings and any fallback in the log. Do not use these runs for performance comparisons.

Use `--input` to replay a tape, demo or JSON file. Use `--mouse smooth` or `--mouse off` to force smoothing on or off in the mod, or `--mouse stock` to omit MouseTurn. These are diagnostic controls. They leave the player's settings alone. These viewport events bypass device polling and raw mouse handling.

The default edge route exercises running, turning and jumping. Use office with TT_CranesD01_p for a longer route, mouse for an axis sweep, chain for strafe, jump, coil, wall, attack and roll attempts, random with a seed for repeatable fractional times, or idle for a stationary control. A list of attempted inputs does not prove a successful trick. Check the move sequence and the race counters. With --pictures the candidate samples input once per picture. Otherwise both sides dispatch at the first step on or after each timestamp. By default a tape starts on the 63rd consecutive ready step (`--settle-steps 63`) and keeps its ordinal across pawn loss.

## Read the trace

Step numbers start at zero. The # line gives the raw float dt and cumulative number of events sent. Each @ line records event number, dispatch time and next step. P is the player, B a bot, M an InterpActor (including movers used for doors and lifts), F a fractured mesh and G a GameBreakableActor. The latter records CurrentBreakableStep. Object paths identify actors in the persistent level and visible streamed levels. A missing actor is a difference. These proxies do not enumerate every possible scripted door or prove which glass particles are visible.

Vectors, rotations and timers use eight hexadecimal digits per 32-bit word. The player rotation is the controller view. T stores elapsed race time, counts, relative checkpoint and finish times and checkpoint identities. The ! line preserves absolute float clock words. These can have different origins and are reported separately. R is the ordered list of observed draws. Comparison uses no tolerance and reports the first difference and number of differing steps for each group. The player count requires a present player on both sides. The equal count includes all groups except absolute timestamps and dispatch diagnostics.

## Side-by-side video

`run.py --frames N` saves a 1280×720 picture after every Nth step and after the last one to `frames.raw` in the run folder, on both sides. `tools/tas_video.py` puts two such runs next to each other with the inputs and makes an MP4 with ffmpeg. ffmpeg comes from `--ffmpeg`, `FFMPEG`, PATH or `%UNBOUND_LAB%\tools`. One picture takes 2.76 MB. At 8x a video picture spans 8.3 steps, so `--frames 2` is plenty. Use `--frames 1` for slow motion.

```text
python tools/harness/exact62/run.py office_ref reference --level TT_CranesD01_p --route office --frames 2 --timeout 240
python tools/harness/exact62/run.py office_u engine62 --level TT_CranesD01_p --route office --limit 144 --renderer <d3d9.dll> --city <map packs> --frames 2 --timeout 240
python tools/tas_video.py make build/exact62/runs/office_ref build/exact62/runs/office_u build/v1/office_8x.mp4 --stills 0 912 1823
python tests/tas_video_test.py
```

Options for `make` are `--speed` (default 8), `--fps` (60), `--size 1920x1080` and `--stills STEP...`. The panel lights a key for every video picture whose steps held or tapped it. It also shows the mouse path and the step. The count "player position, view and speed: N of N steps identical" comes from the two traces with no tolerance. The tool stops if a trace sent an event at a different step than the tape says. The video says "same recorded inputs". Enemies and random draws are not compared. `tas_video.py synth TAPE OUT.raw --every N` writes test pictures with the step number in them.

* **Capture.** `frames.cpp` reads the back buffer at Present on the render thread. The GPU scales it to 1280×720 and a worker thread writes the file. The render thread can still be busy with the previous engine tick. So the step is named in the step's After callback, before its tick draws. Each engine tick draws one picture. At the end of every tick the game thread waits until the render thread has shown as many pictures as there were ticks, up to 2 s in the reference and 250 ms in the candidate. The next Present then belongs to the next tick. The Play module drives this once per engine tick, through PlayPictures in the candidate. Without `UNBOUND_Harness_Frames` nothing is hooked and no tick waits. Neither DLL ships. `run.py --frames` sets `UNBOUND_Graphics_HDR=off` and, in the candidate, `HighPrecision=0`, whose back buffer holds floating point values. Such a back buffer stops the capture with an error.
* **Why slow capture leaves the run alone.** In the reference, `Clock()` advances the game clock by exactly 1/62 s per engine tick and `World` runs one step per tick. Inputs go out by step number in `Before`. Time spent reading pictures never reaches dt or the input schedule. In the candidate the clock stays real, but Engine62 turns it into whole steps of 1/62 s and inputs still go out by step number. A slow picture only means more steps per picture.
* **Where that fails.** With five or more steps due, a picture longer than about 65 ms, Engine62 runs one long step. Its dt then shows in the trace and in the player count. The candidate drops a picture after 20 ms rather than wait for the disk. Streaming, asynchronous loading, PhysX threads and sound follow real time in both builds and can land on another step. `--pictures` sends keys by real time, so `--frames` refuses it.
* **What the right picture shows.** It is the first picture Unbound draws after the step. At high frame rates Original (62 Hz) can draw the player up to one step behind the simulation, so the two sides can differ by up to 16 ms. A step that shares its picture with a later step has no own picture. The video shows the latest earlier one, and the log counts these. In the Office captures a single mouse turn at step 620 shows in the original game's picture of step 622 and in Unbound's of step 620. The turn at 1,242 shows at 1,242 on both sides. The trace has the new view at 620 on both sides. The on-screen trial timer read 0.08 s more on Unbound throughout Office and up to 0.01 s more on the chain. Neither is part of the player check.

**Your own run.** A complete time trial played by a person is far better material than the 29 second Office tape. No recorder existed, so `capture.cpp` has a record mode. `run.py <tag> engine62 --record --level TT_CranesD01_p --renderer ... --city ... --timeout 900` starts the candidate with real input. Wait for the countdown and play the trial once. Retries and level restarts do not replay. From the tape's first step, the 63rd ready step as in a replay, it keeps every viewport event the game receives with the step it counts in. It writes them in the tape format to `input.txt` two seconds after the finish, or after `UNBOUND_Harness_RecordSteps` (default 15 minutes). It also writes the live trace. Only the game window delivers these events. Keys pressed before the first step are not in the tape. The recorder exists only in the exact62 harness DLLs. Then replay `input.txt` with `--input` on both sides with `--frames 2` and make the video. Comparing the live trace with the candidate replay shows whether the replay reproduces the run. Events that arrive before a picture with several steps count in its first step, in the live game and in the tape.

## TAS inputs

`python tools/exact62.py import path.demo tape.txt --hz 62` reads the x86 [MTAS format](https://github.com/MarnSchokker/mtas/tree/master/DLL) versions 1 and 2, including the optional trailing frame allocation. Supply the actual source rate. Use a JSON input for [memenu](https://github.com/connorfrancey/memenu/blob/HEAD/src/tas/replay.cpp) exports, including variable frame times. This reads input events only. Camera keyframes are rejected. Neither reader executes a start command or restores a saved position, random state or sync snapshot. Match the map, starting pose and bindings independently. The first tape line counts steps. Each subsequent line gives time in seconds, key, event index (down, up, repeat, double, axis), value, axis delta time and controller flag. A zero axis interval uses the dispatch interval.
