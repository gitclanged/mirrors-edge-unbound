# Game engine

Choose **Options → UNBOUND → Speedrun → Game engine** or set `[Rate] EngineRate` in `unbound.ini` (live; `[Modules] Engine62=0` omits the mode and its row on restart). Both presets leave this choice alone. Cancel a preview to undo it. For speedruns, **Original 62 a second** is the reference; with **Every frame** and `[Rate] StockWindows=1` ([TRICKS.md](TRICKS.md)), the tricks stay doable with slightly different chances.

| Value | Choice | Behaviour |
|---|---|---|
| 0 | Every frame | Default. One game step per frame with Unbound’s timing corrections. |
| 62 | Original 62 a second | The world advances in steps of 1/62 s. The renderer keeps its independent frame limit. |

At 62, movement keys can wait up to one step (16.13 ms). At high frame rates the displayed position also trails the simulation by up to one step. Free look previews accumulated mouse counts and the right stick each picture. Aim assistance, mouse smoothing and moves that constrain the view can limit the preview. The mode is experimental. A matching movement replay alone cannot establish equivalence of complete runs.

## Timing and drawing

* `engine62.cpp` switches on the game thread between engine calls. A byte mismatch blocks the switch. `step_hooks.cpp` restores the original movement, AI, physics-rate, animation, speedrun-trick (`StockWindows`) and `MoveTiming` paths. `DrawTrackProgress` and `DrawStarRating` keep their fractional HUD updates.
* With up to four steps due, each call receives 1/62 s. When five or more are due, one long call consumes the full interval including the pending fraction and breaks the pose pair. The game clamps game time to 0.4 s after time dilation. The original single-precision game, real and audio clocks run in fixed mode.
* HUD saturation and real-time fades receive the actual step length. Reaction Time keeps the stock aiming filter. Priority loading, purge and streaming volumes use world time. Static loading and adding levels use picture time. During a hitch the stick integrates already-previewed input once, and the game uses its original effects timing limits.
* The menu, pause, travel and missing-player fallback service the engine once per picture. The selected timing corrections remain disabled there until the mode is switched off.
* Only the draw sees temporary camera and clock values. The render thread gets the latest displayed interval for motion blur even after the game clock is restored. A teleport bit alone can mean wall contact or a ledge grab. Distance and camera cuts invalidate discontinuous poses.
* `engine62_scene.cpp` checks object, proxy and scene identities before submitting saved poses. Hands and weapons follow the displayed eye. Moving lights, rigid bodies and other meshes use world space. Loose bodies retain the effects module’s predicted transform. CPU cloth holds the newest skeleton between steps while ClothGlide can still update the fabric.
* Moving sprites shift both positions together to preserve direction. Each component can redraw only the shared mesh buffers it consumed in the step. If any owned buffer cannot be rebuilt, the previous complete copy stays visible. The game builds shards once per picture, so before a further step in the same picture `ShardsAgain` makes them due again. No emitter tick runs for an extra picture. Special PhysX sprites, trail history and untracked or rebuilt components can advance only on steps.

## Verification

For a comparison with a separate build containing no player modules, see [the step-by-step test](EXACT62.md). With Automatic smoothing and the original matrix functions, all 5,622 recorded player steps matched. Enemy positions and trial clocks still differed. The older movement comparisons below retained Unbound's input handling on both sides.

Use `build.bat`, `test.bat` and `python tools/check.py`. In a fully loaded level, compare `Harness.Play` CSV rows against the original movement routines at 1/62. Use `Harness.StepTrace` separately to check displayed positions and bones. `Harness.Delay` times mouse input to the finished picture. With `DelayKey=1` it times synthetic strafe input to the first picture after the receiving step. Neither includes scanout or panel response. See [input delay](INPUT_DELAY.md).

`Harness.PlayPictures=1` sends the keys of the script as in real play. Each one goes through the viewport key handler at the first picture whose real time has reached the moment of its line, so with EngineRate 62 it can arrive anywhere between two steps. Without the switch the keys go out at the step itself. The rows stay one per world step. For each key the log gives the moment of the line, the time of the picture, the step in which the key counted and the share of that step that had passed at the moment of the line. At the end it gives the largest difference between the PC's clock and the clock of the steps. `mouse <right> <up>` lines send single mouse movements the same way. With a fixed `Harness.Step` every picture is a step and a key goes out with the first step at or after its moment, as in the original. Test builds also support `pad`, `place`, `lift`, `speed`, `slopes` and `heights` commands in `src/harness/play.cpp` (see [TRICKS.md](TRICKS.md) and [MOVES_AUDIT.md](MOVES_AUDIT.md)).

On TT_EdgeA01_p, a replay through the first of seven checkpoints matched the original movement routines on all 341 rows at 30, 144, 200, 500 and uncapped FPS, including rotation. A separate probe compared the original float clocks against 144 FPS and uncapped. Race elapsed time, player distance and checkpoint counts matched on every step. Absolute world start times differed. The control kept Unbound’s input and renderer.

Keys at any moment between two steps count as in the original (208 tries, 21,550 rows, position, speed, physics and move equal in all, view direction one unit off in 37; before the clock repair). The kick glitch hits exactly when the jump counts 52 steps after the attack, at every rate. So a player whose timing is off by 5, 10 or 20 ms (standard deviation) hits it in 75, 53 and 31 % of the tries in the original and in this mode without a frame limit, by calculation in 71, 52 and 30 % at 144 FPS, where a key waits for its picture, and in 89, 58 and 31 % with one step per picture and `StockWindows=1`.

With forced 100 and 300 ms hitches, the single world updates took 106.37 and 310.71 ms of game time including pending fractions. Around each hitch the difference between race elapsed time and the PC clock over roughly four seconds was +0.24 and +0.42 ms at 62, and +0.01 and −0.03 ms at 0. The comparison averages samples in 0.9 s windows centred two seconds either side of each hitch.

Before Automatic smoothing, mouse input averaged 2.79 ms to a finished picture in fixed mode, 95% below 3.17 ms. Strafe input averaged 10.33 ms, 95% below 17.64 ms. During a Factory ledge grab at 200 FPS, 273 intervening pictures changed yaw despite the persistent teleport flag. In a Reaction Time sweep the median aiming fraction was 0.100 per step, up from 0.0088.

The following pictures used the earlier build with the drawing fixes, before the clock and effects-wait changes. In the 2560×1440 flight, the mean absolute Laplacian in the rightmost 400 pixels at 24, 27 and 30 s changed from 11.92, 7.05 and 8.18 to 5.53, 3.80 and 4.61. The default mode measured 5.53, 3.81 and 4.52. During the 27 s glass break, the average horizontal motion of shards against the street stayed positive in all four phases of a 248 FPS test. The earlier build reversed in one phase.

On TT_EdgeA01_p the pause background returned to full colour in 0.50 s. The earlier timer was still running after 8.70 s. The final build paused and resumed but that run showed no saturation effect to time. The largest isolated dip in checkpoint-arrow crop brightness fell from 1.89 to 0.02 at 144 FPS and from 5.86 to 0.02 uncapped. The 144 comparison covers the first 21 pictures before the view moves off the arrow.

ChaseFlyby, Frames preset, 2560×1440 HDR, uncapped, Anti-Lag 2 active, 20 parts loaded, seconds 11–59. The first two rows average paired runs in 0, 62, 62, 0 order. The last two compare the fourth run with the unmodified baseline build immediately afterwards.

| Build and setting | FPS | 1% low | Mean ms | Worst ms |
|---|---:|---:|---:|---:|
| Final, 0 | 1114.53 | 606.96 | 0.897 | 3.59 |
| Final, 62 | 1148.50 | 467.63 | 0.871 | 6.12 |
| Final, 0 (fourth run) | 1118.12 | 603.10 | 0.894 | 3.08 |
| Baseline without Engine62, 0 | 1111.86 | 606.91 | 0.899 | 2.73 |

The 62-mode low still misses the 500 FPS goal. The single default pair cannot establish the cost of the render-thread comparison.

A separate Frames profile of ChaseFlyby at 2560×1440 before the repairs covered seconds 11–36. The 1,550 pictures with a step averaged 1.076 ms and the 26,401 others averaged 0.884 ms. World work took 0.832 ms while render waiting fell by 0.668 ms. Particle work and physics synchronization depend on step state. Moving them earlier could change gameplay.

When the effects of the last step are still running, a world step waits for them for at most 1 ms. After that it leaves the physics step out and hands its time to the next one, as the default mode does. Waiting to the end looked harmless in the flight, where the longest frames were 3.67 and 3.74 ms with it and 3.18 and 4.49 ms without. In the Office trial (TT_CranesD01_p) the first window falls on a place with many triangles, and one step of the effects takes 7 to 23 ms there. In the 7 s after the break the full wait gave a 1 % low of 19 FPS with 74 pictures of 17 to 85 ms, the short one 601 FPS with 2.4 ms as the longest picture. With the short wait the same keys gave the same position, speed, physics and move as the original movement routines in all 1,824 rows, through the glass and the kick glitch over the drop. Meanwhile loose objects and shards move in larger steps, up to 81 ms apart. New shards wait for the next step ([DEBRIS.md](DEBRIS.md)): at 30 FPS, where every second step was left out, the flight throws out 12,100 pieces, 12,082 with the full wait and 6,566 before that repair.

With two to four steps in one picture (always at 30 FPS) the game would build its shards only for the first one and draw none. `ShardsAgain` prevents that. Compared at 30 FPS in the flight at 27 s: before no shards on the roof, now they are there (556 to 681 bright points in a picture, 690 to 862 in the default mode, the spray is random).

A complete trial, saved times and ghosts still need verification: on the Office course a script reached the first of two checkpoints, at 9.60 s with the original movement routines and in this mode. Switching the mode in the middle of a kick, a wall run and a roll left no wrong move, and the trick worked again in the new mode (28 kicks, 6 switches). Other open checks include physical controller input, alt-tab, cutscene skips, a lift ride and extended play.
