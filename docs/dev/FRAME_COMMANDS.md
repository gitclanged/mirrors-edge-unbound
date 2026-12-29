# Time before the scene

## Effects worker budget

**[Physics] ReserveFrameCores=1** (default `1`, `unbound.ini` only, restart
required) takes effect at startup with automatic `EffectsCores`. Set it to `0`
and restart to restore the old budget. A positive `EffectsCores` setting still
chooses the thread count.

The old automatic budget left two logical processors for the rest of the
game. With `ReserveFrameCores=1` it leaves up to four for the game, render and graphics driver
threads. It changes the size of the pool, without assigning any threads to
specific cores. The maximum is still twelve. On six or fewer logical
processors the old budget applies. On eight, particle collisions run on the
calling PhysX thread and up to three helpers instead of five helpers.

The same collision tests run in the same order for each particle. The change
does not alter tick rates or add a wait. With fewer helpers a batch can take
longer to finish, especially on a large burst. The existing effects code can
carry time forward if a batch is still running.

## Escape flyby measurements

The 26–32 s tail in Frames had a strong 62 Hz rhythm. In a diagnostic flight,
pre-scene time averaged 887 µs for the slowest 1% of render frames and 101 µs
for the middle 40%. The command ring was empty for 665 and 4 µs respectively.
Commands took 98 and 78 µs. The main costs on the slow pictures were updates
to transforms (45 µs) and particles (22 µs), followed by light removal (10 µs).
The game thread often lost CPU time while yielding at its render fence. The
renderer could then consume the remaining commands and have nothing to draw.
In a separate comparison, 47 of 57 slow pictures followed a game-thread
wait that lasted over 100 µs past its fence signal. With the smaller pool
this fell to 0 of 58. In Ultra the same delay was absent on both sides.

Three flights each way, off/on/on/off/off/on, eight cores, 2560×1440, uncapped.
The low is the reciprocal of the mean duration of the slowest 1% of Present
intervals. Pre-scene uses the slowest 1% of render intervals.

| Preset and game seconds | Average FPS off → on | 1% low off → on | Pre-scene µs off → on |
|---|---:|---:|---:|
| Frames 11–20 | 1049 → 1032 | 666 → 651 | 372 → 355 |
| Frames 26–32 | 966 → 1015 | 518 → 760 | 897 → 152 |
| Frames 32–59 | 1134 → 1139 | 676 → 692 | 386 → 369 |
| Ultra 11–20 | 591 → 592 | 415 → 432 | 196 → 172 |
| Ultra 26–32 | 518 → 520 | 375 → 381 | 681 → 668 |
| Ultra 32–59 | 622 → 623 | 412 → 422 | 668 → 671 |

**The trial missed two of its targets.** Ultra gained only 6.3 FPS against
the required 40 in the heavy part. Frames lost 1.67% on average at 11–20 s
in this series, 1.29% together with a second series. **It is on by default all
the same**: a 1% low near the average is the aim, the
heavy part gains 242 FPS there and 49 on average, and the loss is in a part that
runs above 1,000 FPS. Ultra is limited by the graphics card and loses nothing. The software input-delay test at 11–19 s, two flights per
setting, measured 2.853 → 2.882 ms in Frames and 4.574 → 4.566 ms in Ultra.
The improvement in Frames does not establish a gain for Ultra, which runs
effects on a different clock and has a heavier GPU workload.

## Diagnostic harness

With Harness.Slow set to a log prefix, Harness.Commands=1 adds two CSVs.
Use this only to attribute costs. Timing every command has measurable overhead.

* The commands file records the QPC interval from the preceding viewport end
  to the first scene, the engine's empty-ring time, the tail of the preceding
  command, aggregate Execute time, the longest dispatch gap and the next type.
  The five most expensive vtables have counts, totals and peaks. Types outside
  the top five still contribute to the total. Overflow counts calls beyond the
  128-type table. The engine excludes render tickables from its idle counter.
* The fences file records game-thread wait times and the longest intervals in
  the zero-duration yield, message check and rest of the wait loop. Use the
  absolute QPC columns in µs to compare the two files. A game timestamp can
  occur twice or be skipped on the render side.
