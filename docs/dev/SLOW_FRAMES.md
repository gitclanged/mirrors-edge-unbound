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

## Steam's window behind the game
On 30 December every flight had 250 to 320 pictures over 4 ms, spread over the whole flight, with the graphics card late (`wait_render`). The evening before
there were none to two. Builds of both days did the same, so it was not the code: Steam's own window stood open on the same screen, behind the game. Steam keeps
drawing it (about 1.2 cores and 3 % of the card, on all cores) although nobody can see it. Escape flight, 2560x1440, Frames, uncapped, no recording:

| Steam's window | Build | Flights | Average | 1 % low | Pictures over 4 ms |
|---|---|---:|---:|---:|---:|
| open behind the game | 29 December | 1 | 1034 | 272 | 256 |
| open behind the game | 30 December | 3 | 1037 | 267 | 268 to 274 |
| minimized | 29 December | 1 | 1102 | 570 | 47 |
| minimized | 30 December | 1 | 1108 | 570 | 43 |

A high priority for the game on the graphics card (`D3DKMTSetProcessSchedulingPriorityClass`, class 4) changed nothing: 1039 and 259. The mod does not touch
other programs. For measurements minimize Steam, for playing see [Troubleshooting](../TROUBLESHOOTING.md#frame-drops-with-steams-window-open).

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

## The last frames over 2 ms (0.9.0)

Frames preset, the 58 s flight, level second 5 to 58, about 58,000 frames each, versions flown in turns. Four to seven frames per flight are longer than 2 ms.

| What | Flights | Result |
|---|---|---|
| Chase music at 31.6 s, 5.8 MB copied in one go (1.5 to 2.0 ms) | 3 before, 21 after | in 3 of 3 before, in none after. `src/sound/big_waves.h` lets OpenAL Soft play the decoded wave from where it is. A recording of the output has the same samples and level |
| Particle systems released one frame later | 3 | no difference, taken out. A release takes 330 to 575 us, a burst of 575 new particles 370 to 430 us |
| Main physics thread one priority higher, effects threads lower | 6 against 9 | 3 4 3 15 6 6 frames against 5 5 3 6 4 7 6 6 4, not proven, taken out |
| High priority for our queue on the graphics card (`VK_KHR_global_priority`) | 3 against 3 | 12 10 10 against 6 6 4, one frame of 17 ms, taken out |

What is left: a teleported helicopter (40.21 s, 1.3 to 2.2 ms of physics) and the removal of a whole squad (18.91 s, 1 ms), both in the original as well; physics waits of 1 to 2.5 ms at 47 to 54 s; and now and then a wait of 1 to 6 ms for the graphics card, at a different place in every flight, cause unknown.

## Periodic object searches

A still view can hide a hitch until the player moves the mouse. In the Escape flight a search at about 61 s
stopped the game thread for 4.75 ms. Most of that time went into following references. Even a search that
found nothing to delete took about 3 ms in Edge.

Baseline at 2560×1440, Frames, uncapped. The flight used the normal 60 s interval. The other two runs used
short intervals in their isolated TdEngine.ini. Only searches after the ready line count. Times are medians
in microseconds. Begin includes releasing the work list and returning from the collector. Actors includes
the rest of the world wrapper. Each column has its own median.

| Scene | Interval | Searches | Old purge | Mark | Begin | Actors | Total | Objects considered | Dead |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Escape flyby | 60 s | 1 | 0 | 4113 | 633 | 3 | 4749 | 53463 | 3054 |
| Edge time trial, run and jump | 1.2 s | 14 | 0 | 2957 | 85 | 1 | 3045 | 38972–38978 | 0–5 |
| Mall, checkpoint Mall | 2 s | 10 | 0 | 3565 | 103 | 1 | 3669 | 45120–45492 | 0–368 |

All three had 65,536 permanent objects, counted separately. In separate profiling runs, timestamps at each
object in the token walk put StaticMeshComponent, SoundNodeWave and StaticMeshActor first in the flight and
SoundNodeWave, StaticMeshComponent and StaticMeshActor in Edge. In Mall the first three were SoundNodeWave,
PathNode and StaticMeshComponent. These ranks include the native reference callback and timing overhead.

### When the search can wait

[`CleanupTimer`](../../src/rate/cleanup.cpp) runs on the game thread just before Smooth considers offering
an early search. From 54 s it keeps the timer just below that point and checks again after one game second.
This applies even with the camera still. It can continue beyond the old 180 s limit while all of these hold.

* A single player has a pawn and camera in a running story or time trial world. The game is outside
  pause, startup, blocking load, package loading and incremental purge.
* More than 1 GiB of virtual addresses remain free. The occupied object count outside the permanent area
  stays below 65,536 and has risen by fewer than 2,048 since its lowest reading in this deferral.
  The count uses the engine's slot and free-list lengths, so reusing holes also counts as growth.
* The game has made no explicit request. The non-full request sets the timer above the interval.
  A full purge has a separate flag and call site. The pause menu and level changes can still start a search.

A request must run in the very next step in Smooth's scheduler too. `FUN_00b51af0` sets the timer to the interval + 1
when `UpdateLevelStreaming` (0xB8BB10) drops a part. Up to 29 December `SearchLater` took that for an ordinary due search and
moved it below the interval while the player was moving, for up to two intervals. In Escape, `SeqAct_MultiLevelStreaming_7`
sends the last section away and its Finished output loads the section behind the door (`_8`). Finished needs the package gone
from memory, so the door opened on sky and distant buildings. Now anything above the interval counts as asked (`Asked`), and
Smooth's own early search uses interval + 0.25 so that the two cannot be confused.

If any check fails when due, the old scheduler takes over for that cycle. With a still view for two seconds
it can search immediately. With motion it can add up to two intervals while more than 700 MiB remain free.
Actual collections can still take several milliseconds. To restore just the previous scheduler set
`[Modules] CleanupTimer=0`. To restore the game's timing set `[Smooth] SearchUnusedWhenStill=0`. Restart after either change.

No object changes hands between threads. The engine can clear references while marking, and its class-specific
callbacks can change state. Replaying that walk or trusting a list made while the world changes would be unsafe.
Moving BeginDestroy or compaction alone cannot remove the measured pause. The engine already checks for an
unfinished purge before initiating the periodic search.

### Input at the timer boundary

Edge A01, standing still after the countdown, a 0.5 s test interval, level seconds 10–32. The recorder sent
alternating mouse counts 4–11 ms apart. For each operation take the count sent closest to its start on the
same performance counter. This selection also works when the operation is too short to catch a count inside it.
Delay ends when the GPU finishes the picture. It excludes the physical mouse and display.

| | Previous scheduler | With CleanupTimer |
|---|---:|---:|
| Searches / deferrals during recording | 49 / 0 | 0 / 49 |
| Longest timer operation | 3.290 ms | 0.0031 ms |
| Nearest 49 counts, maximum time to read | 3.70 ms | 0.98 ms |
| Nearest 49 counts, mean / maximum to finished picture | 3.493 / 6.17 ms | 2.800 / 3.33 ms |
| All counts, number and mean to finished picture | 2855 at 2.881 ms | 2861 at 2.825 ms |

The previous scheduler received 16 counts during a search. Those took 3.73 ms on average to reach the finished
picture. No count landed inside the shorter deferral checks. The occupied count stayed at 38,958–38,959 before
and 39,470 after. These are two short runs in the same scene. A deferral only changes when the work is done.

### Alternating flights

Three pairs with the default 60 s timer, Escape, 20 parts ready, game in front, Frames, 2560×1440, uncapped.
Each row averages the three runs. Frame statistics cover seconds 11–55, before the search. Mouse delay covers
56–62, including the search. The table shows run-to-run scatter in the two lows.

| | FPS | Mean frame | 1% low (range) | 0.1% low (range) | Mean / worst mouse delay |
|---|---:|---:|---:|---:|---:|
| Previous scheduler | 1076 | 0.929 ms | 581 (578–583) | 397 (384–404) | 2.51 / 7.79 ms |
| With CleanupTimer | 1077 | 0.929 ms | 587 (566–612) | 422 (367–454) | 2.48 / 4.34 ms |

The three searches took 4.57, 4.62 and 4.68 ms. All three flights with the change finished recording without
a search. Each had nine checks, taking 2.4–4.4 µs each. The frame measurements show
no clear throughput change. Other slow frames remain, up to 8.03 ms in the changed flights.

After adding the explicit menu exclusion and startup layout checks we repeated the flight once. It had
nine checks, no search and 1,079 FPS with lows of 518 and 380. At the default interval in Edge, standing
still for 202 s after the ready line also triggered no search. The 154 checks took at most 6.7 µs each.
Occupied objects stayed between 39,725 and 39,759, with at least 1,582 MiB of free addresses.

### What still collects

With a one-second test interval in Edge, opening and closing the pause menu allowed 17 searches through
the world wrapper, up to 4.06 ms each. An explicit full collection took 6.07 ms. The check can postpone
routine work during play. It cannot make a forced collection fit a half-millisecond budget.

The test harness compared 553 engine collections with zero differences after the initial ready line.
That includes 145 in the flight, trial and Mall, four in a Mall death test, 34 in a 62 Hz tour with three
deaths and three level restarts, and 370 in two loading tours through ten maps. The latter include work
during streaming and travel. The controller's cinematic flag was observed in four maps.

In the loading tours we shortened the timer to 2 s and compared private memory at the same checkpoints
after the level was ready. In one 450 s run per build there were 45 such pairs. At the last shared stop
in Mall, private memory went from 1,601 to 1,608 MiB and free address space from 1,238 to 1,228 MiB.
The median paired increase was 12 MiB. The runs had different display rates, so only memory and
consistency checks count here. This does not establish memory use in a continuous half-hour session.

### Repeating the measurements

Use a test build with `UNBOUND_Harness_Cleanup=1` for the split, or `2` for the slower consistency check.
The latter compares the complement of the visited indices with every unreachable flag and every actual
ConditionalBeginDestroy call. Any difference logs `ERROR`. There is only one reachability walk and the engine's
result always wins. The checker never supplies a deletion list. Use `UNBOUND_Harness_CleanupTiming=1` for
the scheduling cost and `UNBOUND_Harness_DelayQpc=1` with the delay recorder to append the mouse send time
in the same clock's seconds. Set `TimeBetweenPurgingPendingKillObjects` in the test profile's `[Engine.Engine]`
to shorten the period. Keep the consistency check off for timing.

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
| SearchUnusedWhenStill | 1 | [Defer periodic searches](#periodic-object-searches) during play while memory and object counts allow. Otherwise look for a still view. 0 leaves the game's timer alone |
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

## Where a frame can wait for graphics

This inventory covers the calls in `src` and the changes in `third_party/dxvk`. Numbers such as
`0009` name the patch files. A poll asks once and accepts an unavailable result. An unbounded call
has no wall-clock deadline in the code here. Even a poll can lose CPU time or encounter a driver lock.
The bounds below come from the source. They are separate from measured frame times.

| Place | Dependency and worst case |
|---|---|
| Game thread, `rate/frame.cpp` FrameFence | Calls the engine render fence once at 0x404DA7. The original completion condition protects frame data and limits how far the game gets ahead. No local timeout. A stalled renderer can hold the game here. |
| Before input, `rate/frame.cpp` and `late_input.h` | The optional cap waits to its deadline, rechecking after each timer wait of up to 100 ms. Late input uses at most 90% of its filtered interval and halves the previous delay after a break. These are pacing decisions. Neither polls the card. |
| Anti-Lag, `render/backend.cpp`, 0001, 0009, 0010 | Input tries the lock and skips a busy slot. The driver input call may sleep, with the lock released. The matching submit marker and mode change also call the driver. No local timeout. Removing the input control can increase queued work. |
| Visibility, `render/waits.cpp` Answer | Reuse history on the first late picture. A second late picture outside the skyline calls the RHI again with the game's blocking flag. It can spin for about half a second per query in the worst case, plus time inside the driver. On 30 December drawing the late objects instead was tried: up to 200,000 hidden objects in 5 s against 4,000 waits, 1075 FPS against 1108 in the Escape flight, 1 % low 566 against 597. One wait clears all late answers at once, so the wait stayed. |
| Frame completion, `render/waits.cpp` FrameEvent | After Present the game waits for the preceding event before issuing the next one. This bounds outstanding work. The helper checks elapsed time between retries, but a single driver call and the outer event loop have no absolute deadline. Retain the wait and measure it. |
| Timings, `render/scale.cpp`, `harness/gpu_time.cpp` and `harness/delay.cpp` | GetData with flags zero. No flush or loop on a pending result. Scene scale polls up to eight slots, four queries each, stops at the first pending slot and drops a new measurement if full. |
| Query pools, 0003, 0005, 0007 and 0012 | Reset only returned blocks or allocate a pool. Submission, city and FSR timestamps use 64-bit reads without the wait flag. Missing stamps are discarded. Allocation and driver calls have no local deadline. |
| Dynamic maps, `render/particle_reset.cpp`, `smooth_arms.cpp` Upload, `character_shadows.cpp`, `temporal_objects.h` | Whole-buffer or whole-texture DISCARD locks let the driver give out fresh storage. No explicit wait for the previous contents. No bound on allocation or driver back pressure. The particle staging lock itself points at CPU memory. |
| Initial maps, `render/effects.cpp`, `smooth_arms.cpp` Fill, `character_best.cpp`, `glint.cpp`, `ui/overlay_style.cpp` | Fill a fresh triangle or model buffer, stage texture levels in system memory, read six cube faces and fill a new managed cube, or read managed font pages once. No explicit fence. Locks, page faults and upload calls have no deadline. |
| Panel maps, `ui/counter.cpp`, `practice.cpp`, `splits.cpp`, `photo.cpp` Help | Lock system memory for writing, then update and copy the surface. No deliberate wait for an older frame. A driver can block on staging space or resource reuse without a timeout. |
| Readback, `ui/photo.cpp` Capture, `render/temporal_aa.cpp` Snapshot, `harness/capture_probe.cpp` and `harness/shot.cpp` | GetRenderTargetData followed by a read lock can drain all preceding work. No local timeout. A requested photo needs that exact picture. Diagnostic snapshots can read seven surfaces, and burst or comparison tools can read every picture. Keep these off for measurements. |
| Uploads, 0004 and 0005 | Required uploads can throttle on the staging fence, with no time bound. The 32-bit thresholds are 10 MiB per submission and 30 MiB in flight. Optional upload ahead checks headroom before each strip of at most 256 KiB and stops on pressure. Its 60–4,000 µs budget cannot interrupt a driver call. |
| Mapping, 0005 and 0012 | BAR reservation maps outside the allocator lock. Ordinary maps and FSR's persistent mapping have no driver deadline. FSR checks a ticket before reusing one of 12 slots and fails on a busy slot. Under address pressure the file pool can unmap queued views synchronously and wait without timeout for the last one already being unmapped. |
| Device and swap-chain Present, `render/present.cpp`, `precision.cpp`, `hdr.cpp`, 0002, 0005 and 0009 | Nested calls pass through once. Changed output settings and status can contend on surface and blitter locks. Flush and front acquisition can wait for the command stream or previous present. Present itself has no local deadline, including VSync and overlay time. |
| Frame latency, 0001, 0003 and 0009 | SyncFrameLatency waits for the frame ID minus the allowed latency. No timeout. Signalling already precedes cleanup. Bypassing this wait would let more pictures queue. |
| Submit and completion, 0005 and 0009 | Command submission synchronizes pending descriptor copies and calls the driver. No local bound. The completion thread waits on timeline semaphores with DXVK's `submissionTimeout` and treats expiry as device loss. The patch does not define its numeric value. Both threads may sleep indefinitely awaiting work. |
| Display ownership, 0001 and 0009 | Queue present has no local deadline. Release waits on a signalled swap-chain fence with an infinite timeout. Acquire requests the next image with an infinite timeout. Reusing a semaphore or image early is unsafe. |
| Overlay, `render/overlay_wait.cpp` | Closed overlay paint polls with zero timeout for the identified event. Open paint keeps Steam's timeout (10 ms observed). Unrelated waits retain the caller's timeout, possibly infinite. A long wait label alone cannot identify a culprit. |
| Reset and shutdown, `render/backend.cpp`, `precision.cpp`, 0001, 0005, 0007, 0008 and 0012 | Resource release and device Reset, teardown without present fences, device idle and worker joins can block without a deadline. City Clear cancels the job since 0008. Only teardown joins that worker. |

Other CPU stalls can resemble a fence. A duplicate pipeline build in 0005 spins until the shared
result changes. Its spin parameter gives no wall-clock bound. The shader cache writer can sleep
200 ms to batch writes or indefinitely while idle. City tree building runs on a worker while the
old state is drawn. Patch 0011 checks the output status once and keeps the ordinary reflection
until recording succeeds. Patch 0006 changes cube filtering only. The waits in
`render/city_mirrors.cpp` for a map builder process can last indefinitely on a worker.
These background sleeps do not hold a picture by design.

The D3D9 helper at 0x18B49B0 sets `D3DGETDATA_FLUSH` even for a one-shot read. On a pending
answer it returns immediately if waiting is disabled, otherwise it retries until elapsed time
exceeds 0.5 seconds. Our poll never asks it to wait. Reading without the flush was tried on
30 December and taken out: the answers came later, 13,000 to 36,000 objects per five seconds were
drawn for nothing instead of 2,000 to 4,000, and the Escape flight lost 1 % (1097 and 1100 FPS
against 1108 and 1111, 1 % low 552 and 577 against 570 and 597). The separate event loop at
0x18B4AA0 can ask again if a successful read returns false. The end-of-frame path at
0x18B9C80 waits before issuing the next event at 0x18B4A80.

The game checks the returned pixel count for zero and uses it to calculate visible area
(`FSceneViewState::UpdateOcclusion`, function at 0x103B590). The new fallback uses the same
nonzero estimate as the skyline. It trades a wait for possible extra drawing and can affect later
query frequency. In the 29 December end log the largest five-second report counted 308 blocking
requests at 21:18:38.772. It gives no duration. Check occlusion at doorways, fast turns and heavy
overdraw before claiming a gain. No queue length, presentation order or input deadline changed.

## Half a second, once

The first reported stop on 29 December remains unexplained. In `dip_1229/unbound_210751.log`
lines 1034–1044 the five-second reports bracket it as follows. The cap was 500 FPS, or 2 ms per
frame in this session. A step plus a skip count estimates the number of opportunities for effects
work. Subtract that count times the target interval from wall time.

| Local end time | Wall time | Steps + skips | Excess over target |
|---|---:|---:|---:|
| 21:06:53.578 | 5,000 ms | 742 + 1,728 | 60 ms |
| 21:06:58.579 | 5,001 ms | 609 + 1,662 | 459 ms |
| 21:07:03.581 | 5,002 ms | 797 + 1,704 | 0 ms |

The 10,000-tick reports at 21:06:47.475 and 21:07:08.229 also show a slower stretch.
The middle interval is compatible with a single long frame or a cluster. The log reports
855 substituted visibility answers and zero blocking retries around that interval. The 11.9 ms
physics “longest pause” measures accumulated simulation time on skipped effects submissions
(`phys/effects.cpp`), so it cannot bound a wall-clock stall. The nearby 3,534 sprites do not prove
that fog or glass caused the drop. The unused-object searches at 21:06:47–48 were earlier.

The saved counter at about 21:10 had already advanced to 331,684 writes. Its 4,096 intervals
totalled 8.386 seconds and the longest was 53.62 ms. The interval log starts at 21:11:46.
Neither preserves the 21:06 event. The later samples in `long_frames.txt` at approximately
21:21:59.369 and 21:35:27.621 measured 514.6 and 507.3 ms. The background graphics test
reset a Direct3D 9 device during those later stops. There is no matching test record for 21:06.
The game's own half-second query cutoff is another timing coincidence. There is no record
of the frame event's duration at 21:06, or even of a single frame lasting that long.

Measured on 29 December in the idle menu at 500 FPS, 2560x1440, Radeon RX 7900 XTX, game on cores 0-7 and the other program on 8-15. One small
program did one thing at a time:

| What the other program did | Longest frame of the game |
|---|---:|
| created a Direct3D 9 device, drew, read a picture back, used 4 samples, presented 20 times, filled 40 targets of 4096x4096 | under 25 ms |
| reset its device three times | 519 ms |
| `city_shader_test`, which also resets three times, first run | 514 to 516 ms |
| `city_shader_test` again within seconds, 11 runs | 195 to 215 ms |

The reset reproduction took 515 and 514 ms with Anti-Lag on and off. A thread inside a driver
call can be the first to see the stall. That can charge the interval to `Anti-Lag`, `driver present`
or another call. This experiment does not identify the cause of the earlier stop.
Do not run the offline tests while somebody plays.

Leaving the game and coming back is not it either. Tested on 30 December in a time trial at 500 FPS with a real change of the window in front, four times each way,
and with screenshots: the longest picture was 27 to 96 ms after a change, screenshots cost nothing.

## Reading a slow frame in a player log

Search for `slow frame:`. A gap over 25 ms between engine ticks or between calls to Present qualifies. Loading
and travel are excluded. Normally the recorder skips menus, pauses and the first five seconds of game time,
and reports at most once a second. Gaps over 150 ms bypass those restrictions and carry the applicable flags
`menu`, `paused` and `first 5s`. The cap remains 200 reports per process. The log prefix gives the writer's local
time. The number after `at` is the observation time in seconds on the performance counter. Durations are in
milliseconds.

* `tick CPU` or `picture CPU` tells which interval was longer. The two CPU estimates use each thread's cycle
  count divided by the time stamp counter delta and scaled by elapsed time. Both end readings are direct.
  `peer lead` gives the age in whole milliseconds of the other thread's starting reading. A recent reading
  can be reused for under 4 ms. Clock rates and scheduling affect precision. A small number during a long
  interval suggests a wait or descheduling. A large number can include spinning.
* `front` gives foreground status at both ends of that interval. `messages` counts forwarded game-window
  notifications for activation, focus, capture, display, settings, power, devices and window placement.
  The last kind can help explain a switch away and back even when both endpoints are in front.
* `sampled` gives the actual offset when the sleeping writer saw the interval reach 200 ms, with the game
  and render steps active at that moment. An offset of zero with dashes means no matching sample, for
  example when all threads were suspended. A step names an enclosing call. Its presence alone cannot
  distinguish a wait in that call from an interruption by an outside program.
* `game` includes the engine tick and module callbacks. `physics` covers starting the scene and waiting for the main
  scene. `main wait` is part of that time. `effects finish` times a forced fetch before a scene change.
* `effects updates` times the PhysX systems updating their emitters. `collisions` sums completed particle collision
  stages on the effects threads. These can overlap play. `skipped` counts submissions left out while the previous
  step ran. `kept` counts new particles held until the next submission. `flying` excludes laid and resting debris.
  `sprites` counts all simulated flat particles, including fog. Some debris also uses sprites.
* `render wait` is the game thread waiting for the render thread. `visibility` times blocking retries. With
  the hook disabled the game's visibility waits are unmeasured. `D3D9 event` sums completed frame event calls on the registered
  render thread. Zero can also mean the hook never ran, for example with Performance left out.
  Look for `D3D9 frame event` in the sample
  if the call was still in progress.
  `Present` times the D3D9 call. `long present gap` gives the interval between calls when it exceeded the threshold.
  A gap can include work outside the call itself. `limit`, `late` and `input` cover the frame cap, late input delay
  and the remaining pre-input work including Anti-Lag.
* With DXVK timing support, `GPU wait` times the frame latency wait, `GPU queue` the queue thread waiting for
  completion and `driver present` the Vulkan present call. `flush` and `acquire front` cover the render thread's
  handoff and acquisition. `Anti-Lag` measures the input call. `marker`, `release`, `acquire` and `submit` are
  driver calls on the submission thread. Completed calls can refer to adjacent pictures. Adding the columns
  double counts time. A negative reading means unavailable. Optional hooks that never ran contribute zero.
* `submit idle` and `queue idle` are completed waits for new work on DXVK's submission and completion
  threads. `presents` counts returned Vulkan present calls between samples. None measures hardware
  utilisation. An open call contributes only when it returns. `interval start` is the start of the selected
  tick or picture interval in performance-counter milliseconds modulo 2³². Use it to align a delayed
  picture report with a local trace instead of relying on the writer's timestamp.

### Evidence needed for the next unexplained stop

In a separate diagnostic run set `UNBOUND_Harness_WaitLog` to a local CSV path and use
`DXVK_FRAME_TIMES` for the renderer timeline. Match the interval to the Windows wait, its
caller, timeout and return value. Keep tracing separate from latency measurements. For another
recorder pass, capture the active submit and completion calls at the 200 ms sample, their start
times, frame IDs and last completed fence values. Record reset or device-loss begin and end,
plus actual results. Use a local graphics and scheduling trace to distinguish waiting on another
process's device reset from ready time without a CPU, paging or GPU execution. A matching
duration alone cannot establish which program started it.

The two circular buffers in a process dump are `gameFrames` and `presentFrames`. Read `ms` backwards from
`(next - 1) % capacity` until the sum reaches 60,000, an empty entry or one full circuit. Each holds 131,072
intervals. The oldest intervals roll off sooner above about 2,184 frames per second. The writer retains the first
200 qualifying samples separately in `reports` even after the intervals roll off.

## Comparing two builds

For a paired capture use `python tools/stutter.py --help` with two **test** build directories, an isolated lab
profile and a free game turn. Supply the expected spawn with `--near` and a required visible level part with
`--part`. Run once at normal speed and repeat with `--speed .25 --reverse` and a fresh output directory to test
slow motion. Compare builds within each pair. Each run saves pre-Present timestamps, 60 seconds of intervals,
the pawn track and the log. The script rejects short captures and checks game speed against elapsed time.
Use a separate normal-speed pair with `--delay` to measure synthetic strafe input to GPU completion. This adds
movement and GPU queries during the run. With the lab turn system, the caller takes and releases the turn.
The script marks both runs as measurements so other builds wait.
