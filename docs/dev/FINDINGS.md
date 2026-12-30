# Measurements

## Final comparison (commit after c1db096)
Flyby, game time 11 to 20 s, 2560x1440, 7950X3D (8 cores), RX 7900 XTX, PhysX effects on. Ours with the shipped `unbound.ini`, HDR and all graphics upgrades on.

| | average FPS | 1% low | 0.1% low | median | slowest 1 % from | runs |
|---|---:|---:|---:|---:|---:|---:|
| game as bought | 42.6 | 35.1 | 34.9 | 22.62 ms | 28.20 ms | 1 |
| with UnhobbleX only | 207.7 | 147.9 | 84.1 | 4.81 ms | 5.61 ms | 1 |
| Framerate Independence 0.9.0 and UnhobbleX | 317, 337, 317 | 90, 91, 90 | 56, 57, 62 | 1.65 to 1.72 ms | 9.86 to 10.42 ms | 3 |
| this mod, UnhobbleX still there | 661, 652, 635 | 399, 391, 363 | 282, 259, 266 | 1.46 to 1.51 ms | 2.29 to 2.49 ms | 3 |
| this mod alone | 647 | 395 | 276 | 1.51 ms | 2.30 ms | 1 |
| this mod, 4x multisampling | 585 | 358 | 271 | 1.67 ms | 2.59 ms | 1 |

Input delay of the old setup is unknown: the measurement lives in our DLL.

## Two crashes after dying
`PhysXCore.dll+180CF1` writing 98C20000 and `PhysXCore.dll+E3FB3` writing B8D87BE6, both from the start of the next physics step, right after a restart. First case:
PhysX wrote the state of 17 particles into buffers the engine had just freed.

- The exe talks to PhysX through its own layer (NxdScene and friends, 0x145xxxx to 0x147xxxx). While a step runs, changes to bodies go into a list. For glass, cloth and
  soft bodies there is no list. Creating and releasing is refused, other changes are only reported and then made in the middle of the calculation.
- The original waits for all steps in every frame, so this cannot happen there. `EffectsOffGameThread`, ours, made it possible. The restart then freed memory PhysX still used.
- Proof: restart in the middle of flying glass, effects computed almost all the time (`EffectsRate=600`, one core). Without the fix the layer reports "Attempt to write to cloth
  during simulation in function setMeshData" and "Attempt to release fluid during simulation". With it neither appears, and the restart waits twice, 9 ms in all.
  The crash itself did not come back in 11 such restarts of the old build, so the messages are the proof, not a crash that went away.

Fix in `src/phys/effects.cpp`: ten functions of that layer let the running step end first. `[Harness] RefuseChanges=1` switches that off for the comparison. What the layer and PhysX
complain about goes to `unbound.log` ("PhysX says"), every text once.

## Crash at the end of a level (`src/phys/quick_shapes.cpp`)
`PhysXExtensions.dll` sits between PhysX and the game's memory manager. While the game thread prepares a collision shape, it hands out pieces of one small scratch pool, ignores `free`, and starts over with the next shape. Other threads are supposed to go straight to the game's memory manager, but the library checks `GetCurrentProcess()` and `GetCurrentThread()`, which return the same two pseudo-handle constants on every thread. In the original game no other thread allocates during shape loading. With `EffectsOffGameThread`, cloth and glass run beside the game thread and received pool memory that was reused or exhausted, crashing in cloth self-collision at the end of a level (`PhysXCore.dll+F0026`, "Reallocation during acceleration").

`QuickShapes` (`src/phys/quick_shapes.cpp`) patches the six-entry allocator table in `PhysXExtensions.dll` on the first engine tick (after verifying the DLL size, timestamp and original slots) so only the game thread uses the pool and every other thread calls the game's memory manager. Tested offline against the game's own `PhysXExtensions.dll` (`tests/quick_shapes_test.cpp`) and in the game: the end of Flight with glass bursts, its cutscene and the change to Jacknife ran without a crash several times. The crash itself was seen once in play and could not be repeated on purpose.

## The comparison video
Whole flyby from 1.6 to 29 s, recorded with OBS (1440p60, encoder on the second card), the same counter on all three. Lowest and highest second:

| | lowest second | highest second | game steps per second |
|---|---:|---:|---|
| original as bought, its limit of 62 FPS on | under 30 | 63 | same as FPS |
| Framerate Independence 0.9.0 without its limit, and UnhobbleX 0.0.2 | 194 | 753 | 60 to 64 |
| this mod | 430 | 769 | same as FPS |

`tools/panel` builds that counter as a DLL of its own for games without this mod. It patches no game code: steps are counted by the changes of the level's clock.
A soldier stood on another one's head in the flight with the two old mods, so that comes from the game.

## Particles on several cores
UnhobbleX against `src/phys/cores.cpp` against one core: 651, 658, 672 average, 385, 398, 410 1% low. No difference in frame rate, because the effects already run
beside the game. The glass itself gains: the longest gap between two of its steps is 9 to 17 ms instead of up to 90 ms on one core.
`[Physics] EffectsCores=0` (`unbound.ini` only, restart required) sets the worker thread count (`0` = automatic: two fewer than the logical processors the game may use, with more than six of them four fewer but at least 4, always 1 to 12; `ReserveFrameCores=0` = always two fewer, see [FRAME_COMMANDS.md](FRAME_COMMANDS.md); `1` = one thread as stock; up to `32`).
`[Physics] OwnPhysX=1` (`unbound.ini` only, restart required) loads the `PhysXCore.dll` shipped with the game instead of an installed PhysX System Software.

## Older numbers

Machine: 7950X3D (game on 8 cores), RX 7900 XTX, 2560x1440 window. Scene: hidden flyby
`escape_p?Loadcheckpoint=ChaseFlyby?Causeevent=startflyby`, game time 11 to 20 s (glass and particles), one run each unless noted.
Installed for every run: UnhobbleX 0.0.2 PhysX loader with 12 threads.

| Case | Average FPS | 1% low | Median ms |
|---|---|---|---|
| stock engine logic, native D3D9 | 218.6 | 152.3 | 4.54 |
| the same, all 16 cores allowed | 224.0 | 158.4 | 4.45 |
| the same, PhysX effects off in the game settings | 687.1 | 317.5 | 1.41 |
| rate core, stock physics | 215.6 | 152.7 | 4.64 |
| particles fixed at 62 Hz, single-buffered | 286.7 | 109.9 | 3.01 |
| particles and cloth at 62 Hz, single-buffered | 318.2 | 138.4 | 2.82 |
| double-buffered scene only | 256.2 | 155.3 | 3.77 |
| double-buffered, effects at 62 Hz | 336.0 | 160.9 | 2.81 |
| the same, never waiting for effects | 342.6 | 160.2 | 2.87 |

Renderers, whole flyby 1 to 31 s: native 349.5 average, 1% low 126.9. D3D9On12 217.3 and 38.5. DXVK 406.8 and 72.9, but its window
was behind another one for most of the run, so that number does not count yet.

Same window with effects physics off the game thread and at 62 Hz: DXVK 3.2.1 with compiled shaders 459.9 and 451.3 average, 1% low 228.3
and 254.8. Native D3D9 in the same build 342.6 and 364.2, 1% low 160.2 and 177.2.
The first DXVK run after an install compiles shaders and hitches (0.1% low 15 to 44).

The pictures match. Desktop captures made DXVK look too bright: the game runs in real full screen and sets a brightness curve, which native
D3D9 applies in the display hardware (invisible to a capture) and DXVK applies to the image. Compare pictures with `Harness_Shots` only.

Not a result: 600+ FPS was only the first seconds of the flyby.

# How the engine runs physics

`UWorld::Tick` starts all PhysX scenes at 0xAC2DA0 and waits at 0xABF610. Settings are in `WorldInfo.PhysicsTimings` (+0xDA8).
Particles use a variable step, so they cost one full step per rendered frame. Cloth and soft bodies are fixed at 50 Hz in the stock game.
`WorldInfo.bSupportDoubleBufferedPhysics` lets the game thread wait for the primary scene only. It is off in this level.

## Mouse at high frame and report rates
Turn per mouse count, `tools`-driven test (SendInput, one count per report), time trial map, 1440p, correct value 28.0:

| | 8000 reports/s | 250 reports/s |
|---|---:|---:|
| stock code, 575 FPS | 10.0 | 43.5 |
| stock code, 62 FPS | 28.2-28.9 | 28.0 |
| ours, 595 FPS | 28.0 | 28.0 |
| ours, 62 FPS | 28.0 | 28.0 |

Causes: `PlayerInput.SmoothMouse` scales movement by this frame's time over the average, the DirectInput buffer holds 1023 values, and
`TdPlayerController.UpdateRotation` cuts the turn to whole units every tick.
`[Input] RawMouse=1` (default `1`, restart required) reads `WM_INPUT` directly (`0` leaves DirectInput in place). `[Input] MouseSmoothing=auto` follows the game's smoothing flag in Original 62 and turns smoothing off in Every frame. Values `0` and `1` force Off and On. Only Every frame carries fractional turns.

## Curtains
Cloth only leaves the main physics scene when a hardware check (0xF8C2B0) succeeds, although its own scene also exists on the CPU.
Flyby 11-20 s, 1440p, Vulkan, effects on: 453 to 675 and 647 average, 1% low 246 to 299 and 282, wait per frame 1450 to 17 us.
`[Physics] ClothOffGameThread=1` (`unbound.ini` only, restart required) moves cloth into its compartment on the CPU when no PhysX card is present.
`[Physics] AllClothOffGameThread=1` (default 1, `unbound.ini` only, restart required) includes cloth marked not to use a compartment when `ClothOffGameThread=1`.
`[Physics] SmoothCloth=1` (default 1, `unbound.ini` only, restart required) glides cloth vertices and normals between two effects steps (`src/phys/cloth_glide.cpp`).

## Movement at any simulation rate
Same key presses in the time trial map EdgeA01, player position compared with the 62 Hz run (`Harness_Play`).

| | 62 Hz | 144 Hz | 500 Hz | 1000 Hz |
|---|---:|---:|---:|---:|
| first jump, time in the air (s) | 0.790 | 0.792 | 0.792 | 0.792 |
| first jump, distance | 497.4 | 497.2 | 496.3 | 496.3 |
| wall climb after the second jump, height | 129.2 | 129.9 | 130.0 | 130.0 |
| speed along a wall hit at 20 degrees, after 3 s | 402 | 405 | 403 | 399 |
| run and slide, total distance | 459.2 | 461.9 | 463.3 | 463.5 |

Before the fixes the speed along the wall was 379 at 250 Hz and 362 at 1000 Hz, and the climb reached 157 to 172.
`[Rate] SmoothAnimation=1` (default `1`, live on the UNBOUND page; `src/rate/anim_curve.cpp`) fits bounded Catmull-Rom curves between stored non-root animation keys and leaves root motion and player movement bit-for-bit unchanged (`0` = original straight lines). For high-rate speedrun windows see [TRICKS.md](TRICKS.md) (`[Rate] StockWindows=1`), and for the optional 62 steps a second reference mode see [ENGINE62.md](ENGINE62.md) (`[Rate] EngineRate=62`).

### Steep roofs above 62 steps
On roofs too steep to walk (`TdMove_RumpSlide`), steering only runs when the previous falling step touched the roof, and each contact rebuilds speed from the step's displacement. Above 62 Hz short steps barely penetrate the roof and touch it only intermittently, leaving almost no steering and random speeds between 529 and 914 units/s where the original has 739 to 750.

`src/rate/pawn_physics.cpp` (`Slide`, plus 3D normal clipping in `Unbounce` and scaled push-zone velocity in falling sweeps) accounts for speed gained during free ticks between contacts, and `src/rate/moves_native.cpp` (`RoofContact`) bridges steering for up to two stock ticks between real contacts while restoring the fall-origin height (`+0x72C`) on bridged steps. Measured in the game after 1.45 s: sideways 161 units (62 Hz: 158), down 658 (62 Hz: 648).

## Speed lost on curbs, stairs and pipes
Seen in time trials: an earlier version of this mod treated a face the player climbs as a wall, and the speed towards it was removed.
Time trial TutorialA01, the ledge at 5 s: original 679 to 673 units per second, the earlier mod build 679 to 27.
Measured with the game's own walking and collision code outside the game (`tests/walk_test.cpp all 0 1`): distance after 4 s of running / speed then.

| | 62 Hz | 144 Hz | 500 Hz | 1000 Hz |
|---|---:|---:|---:|---:|
| curbs of 15 units, original | 2626 / 688 | 2501 / 646 | 1787 / 351 | 1479 / 275 |
| curbs of 15 units, now | same | 2630 / 688 | 2630 / 688 | 2630 / 688 |
| stairs up, steps of 15, original | 2230 / 547 | 1933 / 435 | 1496 / 356 | 1079 / 224 |
| stairs up, steps of 15, now | same | 2234 / 547 | 2237 / 547 | 2237 / 547 |

What else costs speed at high rates, in the original too, and is handled now:
- Every step pushes the player 0.1 unit back, whatever the time. Now a share of a stock tick, but only if the way is free. Scaling the push itself let
  the player walk through a wall that is hit almost head-on.
- Bevelled curbs, pipes and low lips: a short move ends on the bevel, which is too steep to stand on, and the player is thrown back or falls. The step
  now looks one stock tick ahead and keeps its height for the rest of that tick.
- The foot of a slope too steep to walk threw the player back (-736 units per second at 500 Hz).
- After a rounding error the player touches a wall exactly. Then the game can move it neither up nor down, and the next tick lifts it again. Move out first.
- Both physics loops drop a rest of time below 0.0003 s. Without any limit a rest from rounding becomes a tick of its own, and distance / time turns the
  player around at an edge. The limit now follows the frame time, 1.9 % of it as at 62 Hz.
- Exactly at a face the game takes the player for stuck in it and puts it 1 unit out and 1 unit up (`MoveActor`). At 600 Hz the view trembled 20 times a
  second in front of one wall in CranesA01. Now it moves back 0.1 first and then up: range 0.95 to 0.10 unit.
- The view after a step eases by at least one unit per tick: 226 ms at 62 Hz, 48 ms at 500. Now 216 to 226 ms at every rate.

In the game, the same key presses in eight time trials at 62, 600 and 1000 Hz: distance and speed within 1 % until the first wall, no drift along walls.

## Effects physics ran 15 times a second
PhysX does not use a compartment's maxSteps as a limit: it waits until that many steps are due and runs them together. With 4, glass and cloth
got a new position every 64.5 ms. With 1 it is every 16.1 ms, and the 1% low of the flyby rose from 273-294 to 309-312.
See DEBRIS.md for how pieces move between those steps.

## Soldiers
Flyby logged with and without the AI fixes, 12 characters, 21 s: nobody ever stood above another, no failed landings. The launch upwards of a
wedged soldier after 150 failed landings (2.4 s at 62 FPS, 0.33 s at 450) is now timed. `HookProcessLanded` in `src/rate/ai.cpp` applies the same failed-landing pacing (launching at 150 and killing after 300, which took 0.6 s at 500 Hz instead of 4.9 s at 62 Hz) to a wedged player (`TdPlayerPawn`); the player change has been checked with offline tests only.

### Soldiers walked too slowly
Seen in the comparison video, where the original runs at its own limit of 62. The office of the flyby, 5 to 13 s, all soldiers, fixed step:

| | runs | speed while walking | path per second |
|---|---:|---:|---:|
| original at 62 | 5 | 172 | 148 |
| original at 600 | 2 | 93 | 104 |
| this mod at 600 before fix | 2 | 106 | 113 |
| fixed build at 600, first count | 3 | 173 | 138 |
| the same at 600, counted again | 8 | 161 (+-5) | 136 |
| original at 62, counted again | 8 | 173 (+-1) | 148 |

The original takes a fixed share (0.07, or 0.035) of the speed across the walking direction away on every tick. At 500 Hz nothing is left of it, so a
soldier that changes direction starts from zero. It also turns in fixed steps of 1/300 s, so at 500 FPS 40 % of the frames had no turn. Both now follow
the time (`src/rate/turning.cpp`), as do the direction of the legs and the sway of weapon and hands, which stopped short of their target.
`[Rate] SmoothTurning=1` (default 1, `unbound.ini` only, restart required) switches these turning, sway and crowd height fixes (`0` = original).
A comparison with the original has to use the original at 62, and several runs: what the soldiers decide is random.

**Still open:** the eight runs show soldiers 7 % slower than the original (it was 38 %). The first count of three runs happened to look equal. The cause
of the rest is not known, and it is outside the 1 % this mod aims for.

## Faster threads, finer shadows, glass flicker (flyby 11-20 s, 1440p, Vulkan)

| Build | average | 1% low | 0.1% low | slowest |
| --- | --- | --- | --- | --- |
| before (FastTick off) | 559 | 213 | 88 | 18.4 ms |
| FastTick on (other work on the PC) | 673 | 203 | 59 | 22.0 ms |
| plus FastDraw, Quality | 715 | 309 | 265 | 4.2 ms |
| the same, FastDraw off | 650 | 287 | 244 | 4.3 ms |
| the same, Quality off | 700 | 300 | 248 | 4.4 ms |

The first two ran while other programs were busy, so compare only within a block.

Glass flicker: recorded pictures in a row (`Harness_Burst`) and counted pixels that change for a single picture. No piece ever disappears.
What sparkles is the crackle pattern on lying pieces, finer than a pixel, and hard edges. Blinking pixels on the floor per picture at 14.5 s:
260 original filtering, 334 with a mip bias of -0.5 on everything, 100 with softness 1.5 on the glass textures only.

Soldiers: eight logged runs, positions never above one another (largest difference 8 units while touching). Drawn bodies are logged from now on.

## Vertical Sync changed on its own (2560x1440, 500 Hz with variable refresh, no limit)
Pictures a second over 2 to 4 s, one run each. The change is made by the options page's own function (`@vsync` in `src/harness/tour.cpp`), in the last row on the page itself.

| | pictures a second, in this order |
| --- | --- |
| before, started with off | off 917, changed to on 934 |
| before, started with on | on 500, changed to off 500, after a change of window mode 847, changed to on 847, after a change of window mode 500 |
| now, Vulkan, race start, playing | off 919, on 500, off 934, on 500 |
| the same, paused | on 500, off 927, on 500, off 930 |
| now, Direct3D 9 in a window | off 632, on 499, off 640, on 500 |
| main menu, saved on the Video page, before | off 1201, on 1124 |
| the same, now | off 1198, on 500 |

One reset per change (2 to 26 ms with Vulkan, 65 to 210 ms with Direct3D 9), none when the same value or other rows of the page are saved. A change made while a level loads waits until it is loaded. The same with `Borderless=0`, HDR, live mirrors and all buildings.
The page's function also takes the quality levels anew from the game's lists. If that changes something while the clock stands still, the reset leaves a live mirror empty until the clock runs. Only the test command can do that: the page's own rows are greyed out in the pause menu.
Not from this change, the build before does the same: Direct3D 9 in full screen ignores Vertical Sync here (667 when started with it on), and Vulkan in a window with it on shows 60.

## Edge smoothing, ambient shading and the game's own anti-aliasing (flyby 11-20 s, 1440p, Vulkan, two runs each)

| Setting | average | 1% low | blinking pixels at 14.5 s, whole picture / floor |
| --- | --- | --- | --- |
| no smoothing, MaxMultisamples=1 | 650, 665 | 268, 310 | 539 / 96 |
| our smoothing | 668, 674 | 371, 337 | 624 / 195 |
| our smoothing + MaxMultisamples=4 | 618, 613 | 290, 306 | 316 / 34 |

MaxMultisamples=8 without ours: 522 / 295. The first version of the smoothing passed its tests and did nothing in the game: it looked for the
end of a step only 8 pixels far and skipped every line one pixel thick. Steps on nearly straight edges are 30 pixels long here. Now 32, with tests at
2 and 5 degrees and for thin lines. `effects.cpp` logs once what each effect works on.
Best picture: anti-aliasing 4x in the game's Video page plus our smoothing.
