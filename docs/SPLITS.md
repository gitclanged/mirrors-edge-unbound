# Splits and LiveSplit

Use **Options → UNBOUND → Speedrun → Splits** to show or hide the panel, even during a run.
It uses the original start, including checkpoints and loading breaks before you turned it on.
You can hide it and bring it back without starting a second attempt.

**Splits** and **LiveSplit** are off by default. Either enables local history. The settings are
`Panel=1` and `LiveSplit=1` under `[Splits]`. Leaving both off keeps only the current attempt
in memory. If you turn both off and finish with them off, a previously recorded attempt
can remain in history as unfinished. Changing engine rate ends the attempt. Start again to use the new mode.
Opening the [developer console](QUICK_KEYS.md#developer-console) discards the current story chapter
and full-game attempts and resets LiveSplit. Restart the chapter for a fresh time.

The speedrun splits timer tracks checkpoints and finishes in story chapters and time trials.
If a route has not been completed before, it learns checkpoint names in order across attempts
and sessions until a run finishes (or a LiveSplit `.lss` file is imported). Once a route is
complete, any unexpected checkpoint name between known splits is ignored. Both real time and
time without loading are recorded for every reached checkpoint. Death never resets the timer.

Runs in **Original (62 Hz)** and **Every frame** are stored and compared separately. A run in
one mode never replaces a personal best or best segment in the other. If you skip a checkpoint,
that split has no time and never counts as a best segment; the split after a skipped checkpoint
spans two stretches, so it does not count as a single segment either. Repeated or out-of-order
checkpoint triggers are ignored.

## Which clock is compared

The panel, personal bests and LiveSplit use game time. The file keeps real time from the
PC's performance counter alongside it. These clocks can disagree even with no loading.

- **Time trials** use the same single-precision subtraction as the game, from the
  RaceInProgress start stamp to the level time or the recorded finish stamp. This includes
  the game's rounding, pauses and time dilation. The HUD prints hundredths. The panel
  rounds to milliseconds and samples at most 60 times per second, so a running reading
  can lag the HUD. Checkpoints use the accepted gate's object name, including gates
  without a separate intermediate time on the HUD.
- **Chapter races** use the published TimeAttackClock, including [ExactClock](dev/EXACT_CLOCK.md)
  when active. The race script decides when time advances. Story and race records use
  separate files because they have different pause rules.
- **Story** starts on the first frame at the opening checkpoint with the player's
  pawn, movement input enabled and cinematic mode clear. In the prologue this can be
  before the opening sequence, so the time you spend watching it counts. Loading a later
  checkpoint from the menu doesn't start a chapter record. The performance counter
  keeps running through pauses, cutscenes and deaths. The interval between a level reset
  and the end of script reloading is removed. A checkpoint retry continues the attempt.
  The level-completed event ends it. A chapter restart starts a fresh attempt.
- **Full game** starts alongside a story prologue. Each completed chapter is one segment.
  The interval from chapter completion to control returning in the next chapter is
  removed. Leaving the route, restarting a chapter or returning to the menu ends the
  attempt. The current attempt is saved at each chapter boundary. The panel and pipe
  follow the individual chapter. The full run is in
  `full_game` history.

### Leaderboards

[The community's announcement](https://www.speedrun.com/me/news/o374l7d3) names Softimer
as the official full-game timer from 1 September 2026. Softsoundd's timer runs in the
game through Mirror's Edge Tweaks. Its LiveSplit plug-in reads that value from memory.
The [transition notes](https://docs.google.com/document/d/1Qy3IREFuHViCUAd4s8MxTgEcQdX7U1GUx4I6Cu0XLgM/preview)
describe load removal including white transitions into levels and category-specific
problems with the former timer. Unbound uses the chapter events above and sends its
own times through the pipe. It does not reproduce Softimer's loading rules or read its
clock. Use these comparisons for practice. No leaderboard acceptance is implied.

## Read the panel

The panel uses the pale opaque sheet and blue lettering of Options and scales with the height of
the picture.

- The top strip shows the route title and the active timing mode (**Every frame** or **62 Hz**).
- Up to seven checkpoints appear around your current position in the route. Completed splits
  show your cumulative time and the difference to your personal best: green when ahead, red when
  behind. Upcoming splits show your personal best times. While running a segment, a live
  difference appears once the segment takes longer than your best segment or passes your
  personal best split. A difference that rounds to zero has no colour highlight.
  Trial gates appear in route order as **Checkpoint 1**, **Checkpoint 2** and so on.
  Story names use spaces, so `After_Intro` appears as **After Intro**. The file keeps
  the original names for matching.
- The large number with fixed-width digits is the current run time. Only the digit box redraws
  while running, at most 60 times per second. A changing live difference updates
  just its own number box. Composition and comparisons run on a background thread.
- **Sum of best** adds your fastest individual segments in the current mode once every segment
  has been completed at least once. **Possible time save** shows how much time your personal
  best could gain on the active segment (or across the whole route before starting) by matching
  your best segments.

## Files and LiveSplit

Splits are saved as plain text under `Documents\EA Games\Mirror's Edge\TdGame\Unbound Splits`,
with one `.splits` file per route and mode. Each file starts with `unbound-splits 1` and keeps up
to 50 runs alongside the date, mod version and active gameplay settings. When trimming older
attempts, Unbound never drops the personal best or any run holding a best segment for either
real time or time without loading.

Saving runs on a low-priority background thread: a new file is written and verified beside the
old one before replacing it. Only a file that was read completely and found empty or malformed is
moved aside as `.bad` (or `.bad.1`, `.bad.2`). If another program or cloud sync locks the file,
the background writer retries five times over two seconds, then keeps the update beside it as
`.pending`. On the next start Unbound uses the pending update if it has at least as
many attempts as the main file. A file saved by a newer version stays untouched.
You can still time that attempt in memory.

The file library can also import and export LiveSplit `.lss` files (`GameName`, `CategoryName`,
`AttemptCount`, `Segments`, `Personal Best` real and game times, and `BestSegmentTime`). Files
over 4 MB, deeply nested XML or malformed entries return an error message without affecting
current splits. Imported best segments keep their individual durations even when earlier
segments are missing. A real-time-only split shows `--` on the game-time panel.
There is no in-game file picker.

When LiveSplit is running on the same PC with its local named pipe server enabled, Unbound can
send `starttimer`, `split`, `skipsplit`, `reset`, `initgametime`, `setgametime`,
`pausegametime` and `unpausegametime` to `\\.\pipe\LiveSplit`. No network connection or TCP port
is used. Unbound can connect on reset or start. Each new attempt sends `reset` before
`starttimer` so that a timer already running in LiveSplit starts fresh. The game queues
commands without waiting for LiveSplit and stays quiet when LiveSplit is closed.

## Limits

Joining a run requires a known start. Loading a later story save or changing engine rate
won't start the clock halfway through a chapter. While both switches stay off, Unbound keeps
the start and up to 127 checkpoint and loading events for the current trial or chapter.
If that fills up, the panel waits for the next start. To time a full game, enable history
before finishing the prologue and keep it on across chapters.

Enable LiveSplit before the start. If it is switched on during a run, commands begin
on the next attempt. If history is locked on load, the timer works in memory for that
attempt and leaves the file alone. The next start tries again.

There is no chapter ghost. Trial playback requires a replay driver and a pawn that still
ticks and interacts with the world. No drawing-only path was verified for story levels.

## Checks

At 2560 × 1440 a development harness triggered the game's own checkpoint and finish
scripts after the levels were ready. These are short event tests, not route records.
In Playground One the first run learned the gates and the second read the personal
best. The prologue learned After_Intro and Rooftop_Action and showed their differences
on a second attempt. A trial restart, a quit between gates and a prologue death and
reload were also exercised. The death kept the same attempt.

| Run | Game result (s) | Stored game time (s) |
| --- | ---: | ---: |
| Playground One, Every frame | 3.781777382 | 3.781777 |
| Playground One, Every frame again | 3.783866882 | 3.783867 |
| Playground One, Original 62 | 3.645182133 | 3.645182 |
| Prologue chapter race, Every frame | 2.395400286 | 2.395400 |

Travel from the prologue into Flight started the new chapter and retained the
prologue split in the unfinished full-game file on exit. The ten-chapter sequence
was tested offline. A local pipe test checked the commands without the LiveSplit
application.

### Panel cost

Three alternating pairs at the start of Playground One ran uncapped in Every frame
with DXVK and HDR at 2560 × 1440. The counter stayed on, LiveSplit stayed off and each
sample lasted 10.1 seconds after readiness. The launcher reported focus changes
before sampling. An independent foreground check every 8 ms found none during the
measured intervals.

| Splits | Average FPS | 1% low | Mean frame |
| --- | ---: | ---: | ---: |
| Off | 946.1 | 706.6 | 1.057 ms |
| On | 935.6 | 671.2 | 1.069 ms |

The mean frame cost increased by 0.012 ms. The 1% low varied most in the second
pair, from 717.1 to 635.7 FPS. One separate SDR pair measured 3.44 ms off and
3.45 ms on from simulated mouse movement to GPU completion. That excludes the
display and is too small a sample to establish a change in latency.
