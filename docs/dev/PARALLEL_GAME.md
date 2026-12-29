# Game thread: the wait for the render thread, and other cores

Code: `src/core/spare_time.cpp`, test: `tests/spare_time_test.cpp`. Nothing here has been run in the game yet.

"Recorded" = in the game, `src/harness/slow.cpp` and a profile of the `Escape_p` flyby at about 600 FPS, with a build from before the faster memory
manager. "Bench" = small programs beside the game on the same PC (7950X3D, busy with other work). "Model" = the recorded frame times put through a
calculation of both threads, with one part made shorter.

## Settings, all in `[SpareTime]` (`unbound.ini` only, restart required)
| Setting | Default | What it does | Per frame |
|---|---|---|---|
| HeldKeysOnly | 1 | Between reading the input and using it the game asks Windows for the state of ~104 keys. It can only act on keys it holds as pressed, so only those are asked | 34.4 -> 0.13 us (bench, the game's own machine code with the real Windows call) |
| SoundRate | 0 | Sound update 62 times a second, at once when a sound starts or the game is paused or resumed | about 65 us less (estimate: 74 to 80 us recorded, 9 of 10 updates left out at 600 FPS) |

HeldKeysOnly is on because the result is the same: 200,000 random keyboards through the original loop and ours gave the same key events and key states.
SoundRate is off because nobody has listened to it.

Measured in the flyby, two runs each: from fetching the mouse to the world tick 0.055 ms without HeldKeysOnly, 0.013 ms with it.

**Removed after the merge:** LoadWhileWaiting (loading level parts while the game waits for the render thread). It used the same call as `[Rate] LateInput`
(src/rate/late_input.h), which has moved most of that wait to before the input is read, and nobody had measured it.

The log shows which of them are active, and after 1,000, 10,000 and 100,000 frames how many keys were not skipped and how many sound updates ran.

### What to expect
The render thread is the limit in about 4 of 5 frames. There a shorter game tick only becomes a longer wait. Model, two recordings:

| | FPS | 1% low | input to finished drawing, average |
|---|---|---|---|
| as recorded | 594 / 562 | 255 / 197 | 3231 / 3418 us |
| keys, 39 us less | 597 / 565 | 257 / 198 | 3225 / 3412 us |
| keys and sound, 104 us less | 602 / 569 | 261 / 199 | 3215 / 3403 us |
| particles on 3 helpers, 80 us less | 600 / 567 | 260 / 199 | 3219 / 3406 us |

When the game thread is the limit, on a slower processor or a faster graphics path, the full amount counts for both.

## 1. The wait (`FRenderCommandFence::Wait` 0xB30CA0, called at 0x404DA7)
**The input is already read as late as this order allows.** Wait, clean-up of old objects, clock, input, tick.

**Can it end sooner? No.** Reaction time from "render thread done" to "game thread goes on", bench, median: the game's own polling 0.2 to 0.3 us,
polling without Windows calls 0.1 to 0.2, an event 3.2 to 6.0, `WaitOnAddress` 3.0 to 4.7, polling for 50 us first and then either of them the same.
The slowest 1 % is no better with any of them, with 4 cores neither. Sleeping would save 20 to 30 % of the thread's processor time and cost about 4 us per frame.

**Can it do useful work? Only loading.** The frame is as long as the slower of the two threads. Work that is in the tick anyway already overlaps with the render
thread, so moving it into the wait changes nothing: texture scan, clean-up steps, log, sound, particles. Loading is different, because it is cut off by a time
budget: what runs in the wait is on top. It is also the only one that sits between the input and the picture. How it works:
- Steps of 0.1 ms until the render thread is done, the queue is empty, or it only waits for the disk. The input is read after that.
- One step of the engine cannot be interrupted and can take longer. It would take as long inside the tick.
- The tick keeps its own share (`src/rate/loading.cpp`), so loading gets faster, not the input fresher. To get that instead, the time would have to be charged to
  that share there.

**Reading the input even later** (sleep after the wait, so that the picture is not queued behind the last one): in the model, with 300 us less game work than
recorded, 90 us fresher cost 5 of 613 FPS and 6 of 272 at the 1% low, 160 us cost 9 and 12. Not done. A frame limit does more: measured in the game with the
delay recorder, `[Rate] Limit=500` took the time from mouse to finished picture from 5.1 to 4.4 ms (two runs each, FrameThreadPriority=2 in all of them).

## 2. Other cores
Order in `UWorld::Tick` (0xB5B830): actors and character poses, physics start, particles and emitters, physics wait, the rest, light environments.

| Part | Recorded | Shares with others | Result |
|---|---|---|---|
| Particle emitters (`ParticleSystemComponent::Tick` 0xD5CB90, emitters 0x10949F0) | 13 % of the thread | see below | possible, not worth it now |
| Character poses (0xD24B60, 0xD235C0) | 7 % | writes its own bone arrays, but reaches 540 functions with writes to engine-wide variables (0x1FFC378, 0x1FFBD88, 0x1FFE9B0, 0x20186E0, 0x2054ADC, name search 0x203A2xx); reads the owning actor, parent and world; moves attached components | no clear border |
| Script calls (0x114A7E0, 0x114BF20) | 11 % | anything | no |
| Actor timers and components (0xB55B20, 0xB55D00, 0xB544F0, 0xB54910) | 14 to 20 %, contains the rows above | anything, through script | no. Component updates only touch components marked as changed, so there is nothing to leave out |
| Light environments | 0.2 us | line checks in the world | nothing to gain in this scene |

### Particle emitters
Emitters of the plain kind (vtables 0x1C612D0, 0x1C61358, 0x1CBDF98, 0x1CBE020, 0x1CBE0A8, mesh 0x1CBE130) with simple modules (acceleration, colour, life time, location,
cylinder, sphere, rotation, size, velocity, orbit, subUV) read the component's position, the template and the time, and write their own particles. What they share:
- the engine's random number seed 0x2027FB0, written by five functions and by code built into some modules. Each thread would need its own.
- curves that are rebuilt on first use after a change (0x1169B70, 0x1169F70), and classes looked up on first use (0x1FFD084, 0x1FFD100).
- the highest particle count in the template (+0x90, written by 0x1091F40), which all effects of one kind share.
- the memory manager, which is safe for threads.
- our glass code, whose hooks in the emitters' tick use global tables (`src/phys/debris.cpp`).

Not possible at all: collision, attractors, emitters that follow others, beams, trails, and PhysX emitters, which put their particles into shared sets.
Before and after the emitters the component does work that must stay in order: attachment, bounds, the "finished" script call.

Estimate: 60 to 80 us less per frame with three helpers, 1 % more FPS in the model. For that the game thread would depend on three more threads, and one of them losing its
core holds up the frame. Slow frames already come from exactly that ([SLOW_FRAMES.md](SLOW_FRAMES.md)). So there is no `jobs.h` and no `parallel_tick.cpp` from here. The order of
random numbers would also change.

## The sound update
`ALAudioDevice::Update` (vtable 0x1CC32D8 + 0x120, 0x10D6F30) runs once per frame. It measures the time since its last run itself (0x1FFBC18, 0x1FFBC20), so fades, delays
and ends of sounds do not depend on how often it runs. One thing does: a source that was silent for 60 updates is given up (0xB6B340). That was one
second at 62 FPS and is a tenth of a second at 600. With SoundRate it is one second again.

Both ways to start a sound go through 0xB69000 (from 0xB6A2F7 and 0xB6A198) and make the next update run at once, also when the sound was already in the list. Stopping
a sound does not need the update. Volume and direction follow up to 16 ms later, as in the original at 62 FPS.

## Seen on the way
- `0x421D90` sends the vibration strength to a controller every frame, also when it has not changed. That belongs into `src/input/input.cpp`.
