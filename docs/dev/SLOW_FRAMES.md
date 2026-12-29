# Slow frames

Scene: `escape_p` flyby, game time 11 to 20 s, game on cores 0-7 (7950X3D, SMT off, so 8 real cores), other programs running.
Recorder: `src/harness/slow.cpp`, two runs. Times in microseconds.

| Game thread, per frame | middle 40 % | slowest 5 % | slowest 1 % |
|---|---:|---:|---:|
| run a: whole frame | 1570 | 3062 | 3512 |
| run a: executing | 1313 | 1410 | 1562 |
| run a: not executing | 256 | 1652 | 1950 |
| run b: whole frame | 1617 | 3871 | 4628 |
| run b: executing | 1373 | 1499 | 1551 |
| run b: not executing | 244 | 2372 | 3077 |

"Executing" is `QueryThreadCycleTime` divided by the 4.2 GHz counter. So a slow frame is hardly ever a frame with more work: the thread
is off its core. At least 1.4 ms of that lies outside the wait for the render thread in both runs. The render thread looks the same: 1300 to 2020 and 3150 us executing, 215 and 285 to 1600 and 1450 us not. Pure arithmetic, like the texture scan (32 us), then
takes 1.8 and 3.2 ms once in a while. In run b the time off the core is highest in the frame that receives new effects results and the
one after it.

Not shown by these recordings: whether the thread lost its core to another one or slept on a lock (the memory manager has one for everybody).
Priorities only help with the first.

## Why the threads are off their core (tutorial gameplay, 12 s)
| core | busy | interrupts and driver calls | how many per second |
|---|---:|---:|---:|
| 0 | 93 % | 31 % | 42,300 |
| 1 to 7 | 15 to 69 % | under 2 % | 3,900 to 14,300 |

Windows had given the game's main thread core 0 as its preferred one, and the renderer's queue thread too. Interrupted time does not count as executing, and
a thread stopped that way is not "ready" either, so neither recording could show it: the game thread was ready without a core in only 0.8 % of 1,050 looks.
`AvoidInterruptedCore` keeps the frame's threads on the other cores. **Not measured yet**: average, 1 % low and input delay with 0, 1 (a wish to Windows) and 2 (a ban).

## What made them rarer
Flyby, 11 to 19.5 s, 2560x1440, four runs of each version taking turns. The slowest pictures of one run and the next differ a lot, so look at the range.

| Version | Average | 1 % low (range) | 0.1 % low | 99th percentile |
|---|---:|---:|---:|---:|
| earlier installed baseline (three runs, 8 to 20 s) | 609 | 333 (295-356) | | 2.51 ms |
| before this pass | 698 | 387 (347-431) | 230 | 2.20 ms |
| cheaper shading and edge smoothing, light on characters, core and effects threads | 757 | 434 (359-482) | 234 | 1.92 ms |
| and the scene's depth read directly | 789 | 457 (417-515) | 284 | 1.85 ms |
| and `0003-queries.patch` in the renderer | 820 | 474 (447-492) | 375 | 1.90 ms |

- **Renderer, `third_party/dxvk/0003-queries.patch`.** The game asks about 200 times per picture whether an object is hidden. DXVK prepared every one of these
  questions with a call into the driver, which took a third of the time between the last draw call and the start on the card (0.28 -> 0.19 ms). Now 256 are
  prepared at once, as soon as the card is done with all of them. And the end of a picture is reported before the renderer cleans up after it, not after.
- **Renderer, `third_party/dxvk/0004-memory.patch`.** Shader constants went to system memory first, and the card's copy queue moved 213 KB of them in 23 pieces
  per picture while the picture waited. Where the processor reaches all of the video memory (resizable BAR) they are now written there directly. And new video
  memory comes in steps of 32 MB in place of 256 for everything smaller than 8 MB: Windows clears it first, which stopped the card for 6 to 9 ms.
  One time trial, four runs each, 7.5 s from the start: 874 -> 888 FPS, 1 % low 351 (292-404) -> 381 (368-400). Input delay 4.21 and 4.16 ms.
- **Threads for effects, `src/phys/cores.cpp`.** Small steps woke seven threads that pushed the frame's threads off their cores. Now one thread per 1.5 ms of
  work. A burst of glass still gets all of them. `[Physics] ReserveFrameCores=1` also leaves up to four logical processors for the frame and graphics driver (26 to 32 s heavy part in Frames: 1 % low 518 to 760 FPS, see [FRAME_COMMANDS.md](FRAME_COMMANDS.md)).
- **Cores that Windows interrupts, `src/core/smooth.cpp`.** Besides core 0 (33 %) core 1 loses 13 % to device work here, which the measurement at the start of
  the game did not always find. It is repeated 5 s into every level, and cores count from 5 % on.
- **Light on characters**, see [PARALLEL.md](PARALLEL.md).

### Eight time trials, before and after that pass
2560x1440, on the spot while turning slowly, 20 s that begin 3 s after the start, real time, two runs each taking turns. Nobody runs in them, so nothing new is loaded.

| Level | Average | 1 % low | 0.1 % low | 99th percentile |
|---|---:|---:|---:|---:|
| Tutorial | 637 -> 748 | 375 -> 519 | 210 -> 370 | 2.30 -> 1.74 ms |
| Mall | 683 -> 793 | 420 -> 519 | 186 -> 370 | 1.95 -> 1.73 ms |
| Escape | 726 -> 836 | 478 -> 544 | 302 -> 359 | 1.85 -> 1.63 ms |
| Factory | 665 -> 790 | 389 -> 525 | 153 -> 404 | 2.02 -> 1.77 ms |
| Convoy | 686 -> 804 | 427 -> 535 | 187 -> 320 | 1.92 -> 1.66 ms |
| Stormdrain | 658 -> 776 | 423 -> 551 | 250 -> 351 | 2.04 -> 1.65 ms |
| Cranes | 721 -> 830 | 464 -> 541 | 260 -> 361 | 1.89 -> 1.64 ms |
| Edge | 738 -> 917 | 438 -> 582 | 192 -> 380 | 1.86 -> 1.52 ms |

## Repeated drops and their causes
Method: `UNBOUND_Harness_Slow` shares the frame clocks, a program outside stops the render thread every 120 us while a picture is late and writes down where
it is, with names from the renderer's symbols. Drops that come at the same moment of the flight in every run have a cause that can be removed; the scattered ones
are mostly other programs. No recording program was open.

| Where in the flight | How long | Cause | What was done |
|---|---|---|---|
| first camera turn (6.1 to 6.9 s), 27 s | 2.5 to 7 ms | DXVK copies a managed texture to the card when it is first drawn, on the render thread | copied ahead, at most a tenth of the time since the last picture, in pieces of 256 KB |
| 3.0 and 7.6 s | 2 to 3 ms | a cached shader is read from disk in hundreds of small reads | one read per shader |
| 3.2 and 10.8 s | 2.5 to 4 ms | new large textures are filled with zeros and then overwritten; old views are unmapped on the render thread | fresh memory is not cleared again, a background thread unmaps |
| 24.2 s | 2.7 ms | the pipeline table stays locked while a pipeline part is built | built outside the lock |

| 3.0, 10.6, 24.2, 36.8, 37.6, 41.4 to 42.2, 56.4 s | 2.5 to 4.5 ms | a combination of shaders and drawing state is used for the first time, the pipeline is linked in the middle of the picture | every combination is remembered in a file beside the shader cache (`.dxvk.bin.pipelines`, at most 2,048, checksums, only for the same driver and renderer) and built in the background at the next start |

Two more finds: the last shaders of a session never reached the cache file, because the game ends without telling the renderer; they are now written after 0.2 s
of quiet. And DXVK asked about 55,000 times per flight to move the screen's own pictures in memory, which never works.

Before (`4772512`) and after (`dc7f529`, with the character upgrades on), three flights each in turns, 2560x1440, no recording.
1 % low in FPS, in brackets the pictures over 2.5 ms per flight:

| Part of the flight | Before | After |
|---|---|---|
| first camera turn, 5.5 to 7.5 s | 423 (7) | 804 (0) |
| 1 to 12 s | 482 (21) | 649 (1) |
| 12 to 26 s | 626 (0) | 604 (1) |
| 26 to 32 s, the heavy part | 479 (5) | 476 (4) |
| 32 to 59 s | 619 (3) | 579 (3) |
| 1 to 59 s | 559 (30) | 569 (9) |

Average 941 and 943, 0.1 % low 354 and 424. The 1 % low of the whole flight hardly moves, because the heavy part sets it. Single flights lie between 513 and 657,
and the same version gave 515 in one session and 559 in another, so only compare flights that were made in turns. Still scenes in 19 places of all chapters: average 781
before and 769 after (the character upgrades), 1 % low 600 and 597. No place averages below 638.

Input delay, six pairs of runs with 6,200 movements each: 3.93 ms with the second round, 3.94 ms with the third. Everything together against the version before, two runs each: 3.94 and 3.93 ms. A time trial with recorded input gives the same movement bit for bit.
Memory after the flight: 1,962 MB before, 1,935 MB after. Open: around 1.1 s after the start of a level; for 26 to 32 s, where the scene is heavy, see [FRAME_COMMANDS.md](FRAME_COMMANDS.md).

The renderer's changes are in `third_party/dxvk/0005-no-stalls.patch`. `DXVK_PIPELINES_AHEAD=0` and `d3d9.uploadAhead = 0` switch the two larger ones off,
`DXVK_FRAME_TIMES=<csv>` writes down where the renderer's time goes.

## Pictures of 10 ms after a break
**Cause: Steam's overlay.** `gameoverlayrenderer.dll` sits between the renderer and the graphics driver and takes its picture from a second program of Steam. If
the last one is more than 120 ms old, it waits up to 10 ms for the next one, inside every single call that shows a picture. In 54 s with long pictures made on
purpose, all 46 calls over 9 ms contained exactly this wait (`WaitForSingleObject`, limit 10 ms, result "time is up", mean 9.97 ms), in a second run 110 of 113. Normally Steam's program
answers after one to five pictures. Anti-Lag 2 has nothing to do with it (55 cases without, 44 with).

**What was done, `[Render] NeverWaitForOverlay=1` (`src/render/overlay_wait.cpp`, default `1`, `unbound.ini` only, restart required; `0` or `[Modules] OverlayWait=0` leaves the overlay untouched).** For this one wait the overlay only looks whether something is there. If not
it draws what it had, as it does anyway between two of its pictures. Its other waits stay, and this one stays too while the overlay is open. If Steam changes its
overlay so that the wait is not found, the log says so and nothing is touched. Direct3D 9 of Windows (`Backend=native`) has the same wait and the same cure.

| Test | Before | After |
|---|---|---|
| long pictures of 20 to 130 ms, game thread, render thread or both, Anti-Lag 2, limit 500 and late input on and off (8 combinations) | 171 rows of 10 ms pictures after 750 | 0 after 762 |
| Steam's program kept silent for 10 s of every 20 (`UNBOUND_Harness_OverlaySilent`) | 11 stretches of 0.44 to 0.53 s in 70 s | 0 |
| the same with `Backend=native`, 55 s | 9 stretches | 0 |

The overlay opens after 282 to 348 ms (before 300 to 349), is gone after 159 to 172 ms (before 162 to 184) and looks the same. Single pictures without it appear
while it is open, with the change (27 of 9,438) and without it (24 of 9,361).

Level loads were not affected (32 loads, none held up). If Steam's program is silent altogether, the overlay's limit grows to 15 ms: 14.6 ms per picture for
4.9 s, then it switches itself off (`UNBOUND_Harness_OverlayGone`); with the change nothing of it is left. Flyby with the counters, both repairs and the default
settings against the version before, 15 flights each in turns: average 925 and 926, 1 % low 520 (445-583) and 513 (459-573), 0.1 % low 415 and 408, all within
the scatter (standard error of the difference 5, 14 and 15). Input delay 3.61 and 3.42 ms before, 3.54 and 3.50 ms after. Limits of 62, 144 and 500 hold exactly.

## Stuck at an even 100 pictures a second
Three recordings showed 10.17, 10.91 and 10.11 ms per picture for 33 s, for 11 s until the recording ended, and for 20 s from the first picture on, while the card needed 1.5 ms and the render thread 1.0 ms. One of them began in the
second in which the game got the focus back and ended when it lost it again. The overlay is not the cause: its pictures drift, these hang on an exact clock.

**Cause: the screen stays at its slowest rate.** Measured with PresentMon (part of AMD's driver package) beside the renderer's own times, while a small program took the
focus away and gave it back. As long as another window lies over the game, Windows puts the picture together itself. After that the game's pictures go to the screen directly, and
the screen's refresh follows the game (FreeSync). It begins as slow as the last picture was and gets 0.5 ms faster with each one, for example 8.4, 7.9, 7.4 .. 2.0 ms. If a picture takes
long in just this moment, the refresh begins at its slowest, 10.1 to 10.2 ms, and then sometimes stays there:

| | usual | stuck |
|---|---:|---:|
| refresh of the screen | 2.0 ms and less | 10.1 to 10.2 ms |
| picture handed over until it is seen | 1.7 ms | 30.2 ms |
| waiting inside `vkAcquireNextImageKHR` | 0.02 ms | 9.6 ms |

All three images are waiting for the screen, the screen takes one per refresh, and the game gets a free image only once per refresh. So it looks to the screen like a game
with 98 pictures a second, and nothing changes until the direct way is left again. It is worse than 98 pictures a second, because the input is 28 ms older.
Seen after 4 of 1,231 returns of the focus, and after 17 of 871 when the game had up to four pictures of 15 to 45 ms just then (`UNBOUND_Harness_HitchFront`). It also comes
with the first pictures after the start. Long pictures without a change of the focus (about 6,300 in all rhythms) did not do it.

**What did not help** in that state: waiting, 45 ms without a picture, a picture with vertical sync, a new swapchain, telling Windows that the window's frame changed. What always ended it is
leaving the game: Windows then runs the screen at 2 ms again within 0.25 s. Everything that only makes Windows put the picture together for a moment, while the game stays in
front, is another throw of the dice. The screen mostly stays at 10.2 ms meanwhile, and the direct way that follows begins at the full rate or is stuck again:

| Windows puts the picture together for | free afterwards | stuck again |
|---|---:|---:|
| up to 0.25 s (window moved or one line shorter, a small window on top) | 6 | 8 |
| 0.5 s (a small window on top) | 5 | 2 |

**The way out, `[Render] FreeStuckPace=1` (`src/rate/pace.cpp`, rules in `pace.h`; default `1`, `unbound.ini` only, restart required; `0` keeps only the log line below, `[Modules] Pace=0` disables both).** After eight such pictures in a row, 0.08 s, a window of 2 x 2 points that nobody can see lies over the
game for 0.5 s. The game keeps the focus and runs at its full pace again, no picture is queued or held back. A picture is then seen after 22 ms instead of 30, and after 1.7 ms once the screen is free. One try is **no cure**: in 2 of 7 cases the screen was stuck again. So the same
is tried again as soon as 0.3 s of evenly held pictures show that it did not help, five times at most in one stretch. There are pauses of 1, 2, 4 s if the state comes back soon, and no more tries after three stretches in which nothing helped. With
that rule 27 of 27 stuck screens came free in six runs of 420 s with 1,350 returns of the focus (long pictures at the return): 11 with the first try, 4 with the second, 4 with the third, 8 with the fourth. The longest
took 2.6 s (4.7 s when the next try came only after 1 s). Seen from outside, the game made 725 to 753 pictures a second 12 s later each time. What holds the pictures decides whether a try helped, not their length, so a frame limit or a slow card is no failure.

It only acts when the
game is in front and fills the screen, never with vertical sync, and not when the screen gets faster by itself or was never faster. It did nothing in runs with limits of
62 and 144, the main menu, a card at its limit (8x MSAA, every sample shaded), level loads, vertical sync with 19 changes of the focus, and Anti-Lag 2, limit and late input switched every 1.3 s
between long pictures. In a time trial it acted twice, both times rightly: with the first pictures and after a return. HDR on or off makes no difference to the cause.

**Not tried:** giving the focus to a window of our own for 0.25 s. That is what leaving the game does and should always work, but the game would probably lose the keys that are held down.

**The log line.** The renderer counts all the time how long the calls take that hand over, show and get back a picture (`0009-pace.patch`), and the game thread adds its
own waits. Twelve or more long pictures in a row in which nobody worked, 0.25 s or longer, give one line that begins with "pace: stuck for": which call held them, how
even they were, since when the game was in front and which windows lay over it. If it goes on for more than 2 s there is a line at once, because a game that is ended has no end of the
stretch to tell. A slow card is not a stuck pace: Anti-Lag then holds the game back on purpose (6.4 of 6.8 ms with 8x MSAA and every sample shaded).

## Recording programs
OBS that runs as administrator raises its own priority on the graphics card ("D3D11 GPU priority setup success" in its log) and pushes in front of the game.
Flight, 1 % low, recording: 232 FPS on average over 14 runs with administrator rights, 363 over 5 runs without them; 440 to 460 without a recording.
Display Capture and Game Capture cost the same. A higher priority class of the game on the card changed nothing. For numbers: measure without a recording program.

## What is left
- **The first 0.1 s of a level**: every texture in view is copied and every shadow drawn for the first time, four to six pictures of 5 to 20 ms. They weigh
  so much that a measurement of 7.5 s from the start shows a 1 % low of 380 where the 20 s after them show 580. Say which part was measured.
- **Single pictures of 3 to 7 ms**: about three in 10 s before `0005-no-stalls.patch`, one in 10 s over 2.5 ms with it (see above).
- **Recording programs**: with OBS open and not recording, pictures with a long time on the card come in a rhythm of 60 and 120 Hz. Outside those moments the
  1 % low of the flyby is 8 to 10 % higher.

A crash turned up in these runs, once in several hundred starts: the render thread read the world's settings while a level change took the world away. It is
in the original, see `src/render/world_change.cpp`.

Tried without a gain: one queue for drawing and copying, no overlays in the game (393 and 393), a higher priority for the process on the graphics card, threads tied to one core each, priority 15,
one more picture in the queue, DXVK without memory defragmentation (450 and 474).

## Settings
All in `[Smooth]` (`unbound.ini` only, restart required), for tests `UNBOUND_Smooth_<name>`. `[Modules] Smooth=0` turns off everything but SpreadEnemyWork.

| Setting | Default | What it does |
|---|---|---|
| FrameThreadPriority | 2 | 1 or 2: game, render and DXVK threads (cs, submit, queue, frame, descriptor) rank that much above normal while the game is in front and has 6 or more cores, and PhysX workers lose the lift Windows gives a thread that wakes up. 0 = as before. Measured with 2, four runs each: 1% low 358 to 394 instead of 279 to 344 FPS, input delay 5.1 instead of 5.3 ms |
| AvoidInterruptedCore | 1 | 1 (a wish to Windows) or 2 (a ban), 0 = off. The frame's threads leave the cores where Windows works for devices more than 5 % of the time, and always the first one, as long as 5 are left. Measured for 0.8 s after threads start or the game comes to the front, and for 2 s five seconds into a level |
| PhysicsThreadPriority | 0 | -2 to 1 for PhysX workers. Below 0 they can be stopped while they hold the memory manager's lock, so measure first |
| PhysicsThreadCores | 0 | PhysX workers may only use this many cores, the last ones of the process. 0 = all |
| TextureDetailPerSecond | 1 | The 3 MB of texture detail the game may start per frame become 3 MB per 1/62 s, counted since the streamer last ran, so it also fits FastTick.TextureStreamingRate (62 runs a second, each with nearly the stock amount). The texture that crosses the limit still starts, as in the original: at 650 FPS (0.29 MB per frame) larger textures go one per frame, and their total per second is not held at 62 x 3 MB. Full amount after a level change |
| ShortCleanUpSteps | 1 | Clean-up of deleted objects reads the clock after each object, not after 100. The time it may take per frame is already shared out by src/rate/loading.cpp. The pass before it (FinishDestroy) still looks every 10 objects |
| SearchUnusedWhenStill | 1 | The search for unused objects stops the game for 4 to 6 ms, every 60 s in the original. It comes when the picture has not moved for 2 s, from 54 s on. While the player keeps moving it waits, for up to 180 s in all and only while 700 MB of addresses are free. The first version searched after 20 s and half a second of rest, which triggered 18 of 25 searches in a play session |
| LogLongWork | 1 | Logs how long that search and the removal of a level part took |
| ShadersAtLoad | 0 | Creates shaders when a level loads. Costs memory in a 32-bit process and loading time |
| LogInBackground | 1 | The log goes through memory to a thread of its own. Killed right after logging, the game can lose the last lines (5 of 40 trials). Lines that start with ERROR, and those of the second after, wait for the disk |
| SpreadEnemyWork | 1 | Crowds, riot police, the AI manager, pursuit and failed landings do their 62 steps per second in different frames |

## Checked and left alone
- Shader creation in the flyby: 5 calls, 0.4 ms together. Nothing to gain there, maybe on the first visit to a level.
- Texture copies: 96 in 9 s, the worst 2.7 ms at the same place in both runs. A single large texture still arrives in one piece.
- Search for unused objects, level parts coming and going: none in the 9 s. LogLongWork shows them in real play. The game's own pause menu
  already starts a search.
- Enemy steps on the same frame: no bump visible in the recording (12 characters). Expect little in this scene.
- The effects step: starting it costs the game thread about 50 us. The frame that receives the results executes 110 to 180 us more.
  Moving the start does not remove that work.
- Removing a level part in small steps: the engine leaves half-removed state behind between steps. Too risky without a measured gain.
- Log line, measured outside the game: 12.6 us directly, 5.3 us queued. A small cause.

## Before and after: earlier preset build (`19c4019`) against release (`ff10642`)

Whole flyby (level second 11 to 55), 2560x1440, no frame limit, not recorded, three flights each in turns. A flight
counted only with the whole level loaded and the game in front. Delay: from the mouse movement to the finished picture, level second 56 to 62.

| | average | 1 % low (each flight) | 0.1 % low | frame time | second 26 to 32: average / 1 % low | delay |
|---|---|---|---|---|---|---|
| Frames, earlier build | 1075 | 442 (456, 441, 430) | 201 | 0.930 ms | 975 / 220 | 2.44 ms |
| Frames, release (`ff10642`) | 1090 | 574 (578, 583, 561) | 435 | 0.917 ms | 1022 / 531 | 2.40 ms |
| Ultra, earlier build, reflections of the glass at 2 | 772 | 413 (452, 382, 405) | 302 | 1.295 ms | 759 / 325 | 3.78 ms |
| Ultra, release (`ff10642`), reflections of the glass at 2 | 771 | 474 (457, 463, 500) | 367 | 1.297 ms | 767 / 414 | 3.80 ms |
| Ultra, release (`ff10642`), all buildings (its default) | 581 | 401 (395, 401, 407) | 335 | 1.720 ms | 518 / 375 | 4.26 ms |
| Frames, release (`ff10642`), Game engine at 62 steps | 1130 | 475 (478, 476, 471) | 398 | 0.885 ms | 1047 / 455 | 6.38 ms |

The measured build has the repaired glass (DEBRIS.md). It lacks only the limit for made-up time (`MadeUp`), which was added afterwards. The older build
loses shards in skipped steps and throws some out twice, so the two do not draw the same number of pieces.
