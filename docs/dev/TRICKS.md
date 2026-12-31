# Speedrun tricks on PC

**Game engine = Original 62 a second is the reference for runs.**
With **Every frame** (`[Rate] EngineRate=0`), `[Rate] StockWindows=1` (default `1`, `unbound.ini` only, restart required; `0` or `[Modules] StockWindows=0` turns it off) matches stock 62 Hz timing for side jumps, wall boosts, rolls after a light trigger brush, airborne animation exits and repeated use at any frame rate, while unlocked rates can still change the odds or the route. It rests automatically when `EngineRate=62` runs original world steps. Speeds use game units per second.
The side jump speeds are at 0.2, 0.5 and 1 s. “Repaired” applies to the named action.

| Trick | How to do it | 62 Hz | 144 Hz | 500 Hz |
|---|---|---|---|---|
| Side jump | From rest press strafe and jump together, turn 90° with the jump and run forward | 600 → 632 → 654 | Repaired, 600 → 630 → 653 | Repaired, 600 → 632 → 654 |
| Alternating side jumps | Do a side jump, a forward jump, then another side jump along a wall | 12/12, early strafe 748 | Repaired, 12/12, 749 | Repaired, 12/12, 749 |
| Wall boost | Jump into a wall and tap jump again 80 ms later | 895 | Same, 899 | Same, 901 |
| Instant wall boost | Burst jump near wall contact | 930 | Repaired, 929 | Repaired, 929 |
| Multiple boosts | Keep running along the same wall and jump on touchdown | Two, second 936 | Two, second −1.0% | Two, second −1.5% |
| Three wall boosts | Turn back along the same wall, repeat the burst at 890 ms intervals | 4/6, third 766 | 6/6, third +1.2% | 6/6, third −2.5% |
| Wall kick jump | Run on a left wall, attack over a gap, jump when the leg comes back | 16.13 ms | Repaired to two polls, 13.89 ms | Repaired to 16 ms |
| Right wall kick | Kick out over a gap and jump after 774 ms | 3/3, 529 | Repaired, 3/3, 528 | Repaired, 3/3, 532 |
| Double kick | Turn back to the wall during the kick, jump, then attack again | 6/6 pairs, 451 | 6/6 pairs, 449 | 6/6 pairs, 453 |
| Thin wall or pole | Approach almost parallel, jump and attack | No pole kick in 72 approaches | Untested, no reference | Untested, no reference |
| Side step or slide out of a kick | At the same moment hold sideways and jump, or crouch | Slide ends, speed 328 | Both work at +842 ms, slide ends, 328 | Both repaired at +842 ms, slide ends, 331 |
| Weapon switch after a kick | Reach for a weapon just as the kick ends | Missed disarm then jump works | Same, two polls for the jump | Repaired at +842 ms, eight polls for the jump |
| Roll off a ledge | Roll on landing at a drop, jump as the roll ends | At +9 ms, 4/4 at 333 | Repaired, 0/5 → 4/4 | Repaired, 0/3 → 4/4 |
| Damage over a gap | Hit wire, jump as the stumble ends | Backward 368, up 630 | Backward 280, up 630 | Backward 262, up 630 |
| Bullet | Jump when the hit animation ends | Landed before it ended | Untested, no airborne exit | Untested, no airborne exit |
| Pickup or drop | Switch weapon in a jump and jump again | No extra jump in 9 | Same in 10 | Same in 10 |
| Use glitch | Burst use on a valve while crouching (also right after a slide or coil) | 9/9 skipped | Repaired, 0/9 → 9/9 | Repaired, 0/9 → 9/9 |
| Hop | Run and tap jump again after landing | 559 | Same, 559 | Differs by −1.9%, 548 |
| Climb, turn and jump | Jump head-on at a wall, quick turn and jump | Rise 366 | Same, 366 | Same, 365 |
| Climb and side jump | Strafe, jump out of a climb and catch a wall run | Rise 250 | Differs by +2.1% | Differs by +3.3% |
| Infinite climb | Alternate wall climb, side jump, wall run and turn | No full loop verified | Untested | Untested |
| Springboard | Jump from a low step onto a higher one | Office race: 6/6, rise 429 | 6/6, rise 429 | 6/6, rise 429 |
| Swing turn | Quick turn as the swing starts | Turns 3/3 in 1.33 s | 3/3 in 1.31 s | 3/3 in 1.29 s |
| Vault with turn | Turn near the far edge of a vault | Exit 522, rise 45 | Same, 522 and 45 | Same, 525 and 45 |
| Coil | Crouch during a running jump | Rise 150 | Rise 152 | Rise 151 |
| Roll | Crouch just before landing | 419–613 ms | 417–604 ms | 414–612 ms |
| Fall kick | Drop straight down, attack before impact | Last tap 871 ms | 868 ms | 870 ms |
| Zip line | Crouch to let go | 3/3, exit 533 | 3/3, +1.4% | 3/3, +1.6% |
| Pipe | Let go of forward, turn and jump from a pipe | 3/3, rise 150 | 3/3, rise 151 | 3/3, rise 152 |
| Door | Run or jump and attack a door | Hit at 628, blocked | Hit at 626, blocked | Hit at 612, blocked |
| Beamer | Gain speed during an unusually long frame | No forced stalls | No forced stalls | No forced stalls |

## Reproducing the measurements

Numbers below follow the order 62 / 144 / 500 Hz. The harness needs
the DLL. At 1/62 s, disabling PawnPhysics, PawnMoves, NativeMoves and
Look gave 1,476 matching samples of position, velocity, move and physics.
A climb differed in 36 yaw samples by at most five Unreal units.
A test build of `Harness.Play` set the approach and sent timed key edges on
PC 1.0.1.0, 2560 × 1440, in fully loaded TT_EdgeA01_p unless named.
Launch speed is from SetMove and travel from the nearest samples.
Bursts use key edges. No physical wheel was tested.

In test builds only, `src/harness/play.cpp` also supports `pad <stick x> <stick y> <L2> <R2> [buttons]` (using `Harness.ControllerProbe=3`), `place <x> <y> <z> <yaw>`, `lift <units>`, `speed <vx> <vy> <vz>`, `slopes <x> <y> <half> <step> <top> <bottom>` and `heights <x> <y> <half> <step> <top> <bottom>`.

### Side jumps

From (−7594, −4551, 6237), yaw 49057, strafe left for 63 ms, jump on
the press, turn 90° over 180 ms starting 20 ms later and run.

At 0.5 s speed used to be 632 / 668 / 657. LandNormal gives maximum
acceleration for the remainder of a step. For a turning dodge only,
StockWindows calculates the remainder of the original sweep from time
to contact and trace pullback. With steady forward input the impulse
keeps its direction. Losing sideways momentum against a wall cancels it.
After the change, 1 s travel was 625.4 / 624.6 / 625.4 at +20 and +110 ms,
622.6 / 624.1 / 624.4 with a simultaneous turn. A simultaneous 75° turn
changed travel by +1.04% and +1.58% at the higher rates, 105° by −0.69%
and −1.07%. The right dodge matched the left. Uncapped, the +20 ms
two-trial means were 600, 632 and 654. Alternating dodge,
jump, dodge at +455 and +1315 ms gave 600, 728–730, 611 and covered
1315 / 1310 / 1308. Strafing 25 ms before the second dodge at +1280 ms
instead gave 748 / 750 / 611. TdMove_DodgeJump.StartMove adds the new
impulse to a fraction of the incoming velocity. At 500 Hz the landing
comes early enough to brake to 35 before the strafe press.

### Wall boosts

From (−7560, −5000, 6237), yaw 54613, approach at 650 for 130 ms
and jump. Ten taps 5 ms apart from +33 ms used to give 930 / 942 /
945. TdMove_WallrunJump.StartMove uses the view and wall normal.
The impulse now includes the initial auto-turn over a stock interval.
The camera keeps its actual angle. Rise was 72.2 throughout, 0.5 s
travel 464.8 / 464.7 / 464.6. Live speed was 929. At +46 ms a single
tap worked 2/3, 2/3 and 3/3. At +80 ms all worked. Turning away 60°
then jumping at +286 ms gave 505 / 503 / 502, at 30° 713 / 707 / 703.
Single taps 35–73 ms after jump at 1 ms intervals across eight phases
found the wall in 136 / 227 / 244 of 312 cases. Earlier collision at
short steps permits earlier input. A triple on the same wall at X −7454
reversed direction. With a 740 ms gap between bursts it worked 4/6,
3/6 and 0/6. At 890 ms the third launches averaged 766 / 775 / 747.

## Airborne animation exits

On the upper platform at (−7560, −6080, 6757), yaw 11833, run at 640
from 110 ms, jump at 240 ms, attack at 423 ms and hold forward.
TdMove_MeleeWallrun rotates and multiplies speed by 1.2 once.
OnCustomAnimEnd changes movement 62 to Walking for one input poll before
the floor check changes it to Falling. Without a follow-up, the game itself
moved the fall origin from 6883.67 to 6653.97 at 62 Hz and from 6883.31
to 6669.37 at 500 Hz. The positions already differ at the second launch.

Jump requests were 819–858 ms after attack in 1 ms increments across eight
phases. Requests delivered to the same polls were grouped. Each hit count
is weighted out of 320. Poll n covers (n ± ½) divided by the rate on average.

| Hz | Successful polls off → on | Mean interval on (ms) | Hits off → on |
|---|---|---|---|
| 30 | 25 → 25 | 816.67–850.00 | 218 → 218 |
| 62 | 52 → 52 | 830.65–846.77 | 128 → 128 |
| 144 | 121 → 120–121 | 829.86–843.75 | 56 → 111 |
| 500 | 417 → 416–423 | 831.00–847.00 | 16 → 128 |
| 1000 | 834 → 833–848 | 832.50–848.50 | 8 → 128 |

At 144 Hz two polls are 2.24 ms short. At 30 Hz one poll lasts 33.33 ms.
In the time trial and edge_p at Rooftop_Action a +839 ms tap worked 30/30
at 62 Hz in each scene, and 0/30 off versus 30/30 on with the live clock.
Launch speed was 1004.39 versus 1004.80 and 1004.74 live. Vertical speed
was 630, rise 123.92 versus 124.03. These are the first-round measurements.

A local animation or root motion can change Falling or a flying disarm
to Walking over a gap. After the first floor check, only the action
choice sees Walking again. It uses the horizontal speed at the exit,
before braking or steering. Failure restores current speed. A slide needs
the original Z for its first direction and the engine's walking sweep
to end it. At 500 Hz the old +842 ms crouch still slid at 861 after
50 ms. Three trials each now give Falling (move 2, physics 2) at
327.81 / 327.85 / 330.77. Other polls gave 321.71 at 144 Hz and
330.15–331.91 at 500 Hz.

A rejected press is reconsidered only if the kick or missed reach ends
in air in that very tick. Crouch takes priority over jump. Landing,
a new move or expiry cancels the opportunity. The hooks do not hold
a key, insert a floor or write damage or fall height.
Set `[Rate] StockWindows=0` and restart to disable them.

Reaction Time uses a real-time interval. The animation excess and clip
length are converted using the ratio of the engine and world deltas.
At forced quarter speed in the game, a 62 Hz step was 4.032 ms of world
time. Only poll 207 after attack jumped. At 144 Hz polls 480–481 worked,
482–484 stopped working. At 500 Hz samples at 1666–1673 worked and
1674–1693 missed, including a tap at +3386 ms that previously worked.
This tests constant dilation. The offline test also covers 0.1–1.0.
Exact 62 Hz steps bypass the rule. The optional Engine62 mode puts the
game's own script functions back and marks its world steps with inStep, so
nothing here acts in it, also in slow motion and in the one long step after
a hitch. Without that module, an EngineRate setting of 62 bypasses installation.

For kicks of exactly 600 and 700, set wall-run speed before the attack.
At 500 Hz four +842 ms requests used to fail. D alone and no direction
now gave side and forward jumps in 3/3 each. Forward launched at
757 and 811 at both 62 and 500 Hz. Turns of 25° and 40° also worked.
Held crouch with jump on the last kick step now picks crouch at
144 and 500 Hz. Repeating the five-rate sweep preserved all 100 jump
outcomes and launch speeds. Yaw varied by at most three Unreal units.

On the right wall at (−7560, −5960, 6757), yaw 55524, +774 ms gave
529 / 528 / 532, Z 630 and rise 150.7 / 151.6 / 151.8 including wall
contact. Across four starting lines, 12 / 12 / 9 of 12 attempts reached
the airborne exit. Over +758 to +789 ms and eight phases, 128 → 128,
56 → 111 and 16 → 128 of 256 jumped. Polls 48, 111 and 384 became
48, 111–112 and 384–391.

For a double kick start at (−7590, −6190, 6757), yaw 8192. Run at 640
from 110 ms, jump at 240 ms and attack at 397 ms. Turn 60° in 150 ms
starting 170 ms before the first follow-up jump. Jump at +839 ms after
each attack. Attack again 295 ms after the first follow-up. The second
kick reached 668 / 670 / 670 and its jump 451 / 449 / 453. The next wall
limited rise to 55 / 45 / 38. Six input combinations, attacking first
at 380 or 397 ms, completed both airborne exits at every rate. Attacking
again at +130 ms or turning 70° could leave less than 12 speed after a
collision. Waiting until 423 ms for the first attack missed the corner
at 500 Hz. Tangents to the two lower pipes failed to produce a pole
kick. A thin surface needs to pass TdMove_WallRun's contact checks.

At +842 ms on the left, side steps launched at 645 / 647 / 644, Z 300.
Four jump taps 3 ms apart gave 1004 / 1001 / 1005, Z 630. A single switch
worked at +842 ms, and missed on the animation-ending poll at +832 ms.
The added polls after the original one use the same game checks for
weapons and targets. Without a gun, switching on the original poll
produced a missed disarm, then a second walking opportunity. After the
switch, jump worked on poll 50 at 62 Hz, 115–116 at 144 Hz, 400–407 at
500 Hz and 800–815 at 1000 Hz, six of six each, never on the poll before
or after. That is 16.1 / 13.9 / 16.0 / 16.0 ms. All launched vertically at 630
with zero horizontal speed. Until 30 December 144 Hz had a third poll,
20.8 ms, because the rule counted from the end of the animation instead of
in whole input intervals.

### Damage and falls

At (−21960, 1940, 8023), yaw 49152, crouch at 480 ms for 190 ms.
Five start points varied along the edge. Only rolls ending in air
count. A test cue timed a fresh press from loss of root motion.
At +1 ms all jumped with either setting. At +9 ms counts off → on
were 4/4 → 4/4, 0/5 → 4/4 and 0/3 → 4/4. Rise was 124, Z 630.
At +17.5 ms, with no fractional excess from the animation, 0/3, 3/3
and 3/3 jumped. The fall origin moved down by a mean 545 / 558 / 559 units across
successful attempts. Individual resets ranged from 532 to 590.

On the wire route at (−22440, 1610, 8050), yaw 16384, approach at 520
from 60 ms. TdBarbedWireVolume causes a stumble lasting about 0.8 s.
Jump worked on poll 76, 176 and 609 from the start with the setting off,
and on 76, 176–177 and 609–616 with it on. Z was 630 throughout. At
62 Hz the sweep bounced back from the obstacle. On shorter steps it
stopped at Y 1816 before the animation ended. The rule restores the
speed at that exit. It cannot recover momentum already lost to collision.
With StockWindows and MoveTiming on, 0.9.0 leaves it at 368 / 280 / 262
backward, 6/6 jumps each. The gap exists before the stumble ends.
The split persisted at seven starting heights from 8030 to 8100 and
at X −22415 with five jump taps 9 ms apart. At 8050 the fall origin moved down by 927 / 943 / 948 units.

A correction for this one run-up brought it to 368 / 368 / 369 / 370 at 62 / 144 / 500 / 1000 Hz. It was left out on 30 December
after ten run-ups with two starts each, 1.6 to 2.4 units apart. Backward speed at 62 Hz: 415 and 312 for the run-up above, 276 and 0
for 620 units/s, 0 for 400 units/s, for a start 45 units lower and for one at 430 units/s. The original's own result depends on where its long
step happens to end. Without the correction 144 to 1000 Hz gave 215 to 331 in those cases, with it 341 to 373 for three run-ups, about 50
for two and up to 431 where the original gave nothing. That is another chance, not a closer one.

In Rooftop_Action one bullet for 40 damage started
a stumble at 3.387 s. Landing at 3.823 s beat the animation end at
4.194 s. Other hits did not cause a walking transition in air.
Five valid higher approaches over the guards also missed the exit.

After real rear disarms, jump at (−7594, −4551, 6237), yaw 49057,
and switch 27–30 ms later. TdInventoryManager.TryToPickUpWeapon
needs a nearby pickup. The log shows four GiveTo events in move 11
per rate. TdPawn.DropWeapon uses an upper body animation and a timer.
RemoveWeaponAfterDrop ran during Falling 5 / 6 / 6 times. In every
case a further jump input reached the move manager before landing.
With the setting off another 4 / 5 / 8 transfers or removals gave
the same result. None entered Walking or jumped again before a real landing. A
different route over a long drop remains unverified.

A straight drop onto the hard roof at (−24000, 2110, 7677) cost 15
health up to measured falls of 999.15 / 998.15 / 999.93. The next unit
of nominal starting height caused 100 damage at 1000.15 / 1000.04 /
1000.79. These are observed bounds. The threshold in
TdPlayerPawn.TakeFallingDamage is 1000 units of counted fall or an
uncontrolled fall. Soft surfaces and skill rolls have separate checks.
For the largest observed resets the same threshold would put the
upper limit below 1578 / 1587 / 1590 units from the roll roof or
1927 / 1943 / 1948 from the wire approach, rounded. That assumes
a hard landing, no uncontrolled state and no further reset. The
combined maximum was not measured. Both test routes go over a void.

## Use without the animation

In stormdrain_p at Canals, face the valve from (576, −43281, −1715),
yaw 16384. Crouch, then release Use twice. At 62 Hz the two releases
must reach the same poll. The first calls TdPawn.NotifyActivateUsed.
It clears the selected outputs and undoes the trigger count when
TdMove_Interact.CanDoMove refuses a nonwalking pawn. The second
activation of the still-busy trigger runs through SequenceEvent's
repeat path. SeqEvent_TdUsed (0x1258F60) skips the pawn callback
on that path. Both linked switches on output 3 then really activate
without movement 39. The test reads their activation counters.
UsedBy returning true alone would count every rejection as a skip.

The original opportunity lasts one interval, 16.13 / 6.94 / 2 ms.
StockWindows keeps the trigger identity until the current 16.13 ms
interval ends in real time. On a second accepted release to the same
trigger from the same move, it preserves the game's own selected links
only if the pawn again refused the animation. The engine still checks
aim, range, use limits and cooldown. No input or activation waits.
With gaps of 3–18 and 24 ms across three phases, 20 / 4 / 0 of 54
crouched pairs reached the switches before, 20 / 20 / 26 after. The
largest successful requested gap was 15 ms at all three rates after.
A single crouched release never worked. A standing one entered move 39.

Bursts were eleven taps 9 ms apart in three phases per move. For slide
and coil, start at Y −43350 and run at 590. Crouch 36 ms in for the
slide, or jump at 27 ms and crouch at 86 ms. Start releasing Use at
53 or 107 ms respectively. The short slide ran into the valve and
became a crouch, so this verifies a sliding approach. Other buttons,
lifts and longer unobstructed slides remain unverified. On the live
clock, bursts reached the two switches in 0/8 off and 8/8 on. The
crouched pairs gave 0/36 off and 11/36 on. One setup in each live
run was excluded after a respawn marker. All 10,477 fixed-step
movement samples including standing use matched with the setting off and on.

## Other routes

In the Office race (TT_CranesD01_p) springboard, vault and upper roof
worked 6/6 at 62, 144 and 500 Hz with a rise of 429 each.
The springboard needs a low step near 64, a second ledge 80–148 high
and spacing within 20 of 112. TdMove_SpringBoard.CanDoMove checks
time to the first step from recent speed, then traces for the second.
No launch on the sampled roofs met those checks. A repeat climb needs
another valid wall run after TdMove_WallClimbDodgeJump. The tested
first route went from move 49 to Falling. A second set of 48 attempts
at 62 Hz reached climb, side jump, wall run and wall jump (6, 49, 5,
12), then fell without a second climb. Neither has a confirmed one-poll
gate.

In Canals approach the swing from (−20592, −28686, 312), yaw 16384,
at 570. A quick turn at 480 ms took 1.333 / 1.306 / 1.288 s to cross
165° of yaw. TdMove_Swing waits for the bar crossing and the end of
root motion. A turn at 750 ms followed by jump at 1420 ms exited before
the turn at 439 / 451 / 458, rise 56 / 46 / 38. The control
without the quick turn gave the same result for each rate. The angle
at release matters. No instant turn or fling was demonstrated.

In Rooftop_Action, run east from (−9364, −6298, 7261) at 470,
jump 120 ms later and attack after another 105 ms. Move 85 reached
TdMove_Barge.HitObject at 565 / 556 / 414 ms from setup. The door
still blocked passage at X −9110 in all three. Contact is proven,
opening is unverified. At a second door, one approach from the
east crossed X −8250 at 62 Hz.

On a forward hop 835 ms after the first jump, the second launch reached
559 / 559 / 548, Z 630. With a side jump first it reached 755 / 755 / 746.
A head-on climb rose 192 / 193 / 194. Side-jumping out of it gave +150
sideways and +700 up at all rates and caught another wall 2/3, 3/3 and
3/3. At 62 Hz the step making wall contact stopped at that contact.
The short steps allowed more climb before the side jump. Rise from the
side jump itself was 153 at all three rates.

For a turning vault at (−7570, −6060, 6757), yaw 16384, run at 610 and
jump after 150 ms. Move 9 uses TdMove_SpeedVault. All nine runs per
rate vaulted. Travel during the vault was 232 / 237 / 234. Starting
the 90° turn 510 ms after jump gave 85° / 87° / 89° by 250 ms after
exit. At +110 ms the view stopped near 43°. The pipe route started
at (−5500, −1632, 5700), yaw 32768. TdMove_GrabJump checks overhead
clearance and direction. Turning while a climb was starting produced
a much lower jump than turning from rest. Release forward at 625 ms,
turn at 900 ms, then jump 350 ms later. Speed after 300 ms was
294 / 284 / 286. Holding forward and starting a climb before turning
could cut rise to 13–14 units, including one of three tries at 62 Hz.

In mall_p at CombatRooftops start at (−582, 15795, 2236), yaw 30710,
approach at 550 and crouch at 846 ms. TdPlayerMoveManager accepts
the drop in move 28. Exit speed was 533 / 540 / 541 and travel over
420 ms was 238 / 238 / 241. At (−951, 15869, 2281) it was 543 / 554 /
554. One of three 144 Hz attempts there was still in move 27 when
the input ended. TdMove_IntoZipLine also prevents reuse for 3 s.

The roll used a nominal 330-unit drop and the still kick a 600-unit drop.
The engine counted 298–299 and 602–603. A roll does not depend on the press
alone: `TdPawn.CanSkillRoll` checks 200 ms after crouch went down, and
`TdPlayerPawn.Tick` ignores further crouch presses for 0.6 s after any press.
At 62 Hz a brief brush of the trigger before the real pull usually falls
between ticks; at 500 Hz it is seen and uses up the 0.6 s lock. `RollPress` in
`src/rate/stock_windows.cpp` ignores touches shorter than one stock tick for
that lock and keeps a valid press fresh for 13 stock ticks (0.21 s), only ever
adding rolls alongside the game's own check. Measured in the game with a light
trigger brush before the pull: 9 of 9 rolls (before: 0, original: 7 of 9).
Clean presses already had the same window before: jump 880 to 1080 ms after the
start at 500 Hz, 880 to 1070 at 62 Hz; plain fall, drop off a ledge and jump
off a ledge give the same result at both rates.

TdMove_MeleeAir zeroes vertical velocity once at low
horizontal speed. An attack at 600 or 800 ms skipped the hard landing.
TdPlayerPawn.TakeFallingDamage still took 15 health, the same as no attack.
The quoted roll and attack endpoints are the successful polls in narrow
1 ms sweeps at each edge.

## Move timers and other step-counted decisions

`src/rate/move_timing.cpp` (`MoveTiming` module, off in Original 62 via
`step_hooks.cpp`) converts seven remaining step-counted player decisions to
elapsed time: the uncontrolled-fall cutoff on the last rollable sweep,
`TdMove.Timer` charges and vault animation seek, folded grab pull-up release,
the short walking-tap stop cutoff, speed-history ring bins (springboard and
air-kick damage), AirBarge upward boost budget, and ladder slow-to-fast descent
promotion. Details and replay scripts are in [MOVES_AUDIT.md](MOVES_AUDIT.md).
Verified in offline tests only (`tests/move_timing_test.cpp`); game results
follow.

## Long steps and controls

Route descriptions come from [Speed Demos Archive](https://speeddemosarchive.com/MirrorsEdge.html),
the [Steam guide](https://steamcommunity.com/sharedfiles/filedetails/?id=159287675)
and the [category rules](https://www.speedrun.com/api/v1/games/yo1yyr1q/categories).

A naturally long 19.747 ms step in the time trial left the airborne kick
at 904.5 horizontally and changed vertical speed from −59 to −90.
The stock walking and falling sweeps integrate acceleration over the step.
A single maximum-acceleration flag can therefore be worth more on a long
step. PawnPhysics limits that impulse in time and leaves subdivided steps
above 50 ms to the engine. No beamer was induced. This single observation
does not measure a fling or establish equivalent collision results.


Both before the use change and with it, 98 paired control scripts
matched the disabled setting on all 62,444 recorded movement samples.
There were 12 / 31 / 12 / 31 / 12 scripts at 30 / 62 / 144 / 500 /
1000 Hz. The comparison excludes the switch and rapid-tap trials,
which deliberately attempt a trick.

At rest on the time trial roof, a single alternating 10 s pair of the
production DLL at 2560 × 1440 gave 985.0 / 989.5 FPS off / on.
The 1% lows were 686.4 / 703.8, mean frame times 1.015 / 1.011 ms
and p99 times 1.309 / 1.280 ms. A further unpaired run with the
setting off gave 986.0 FPS and a 693.8 low. A single pair does not
establish a performance change. Input latency was not measured.
