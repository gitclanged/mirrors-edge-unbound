# Movement audit for Every frame

Static review of the 1.0.1.0 evidence and this checkout, native first. The strongest explanation to test for the controller report is **which squeeze first set the roll clock**. The script has a 200 ms age test and a separate 600 ms lock. A shallow trigger crossing can spend both. Nothing here establishes what happened on the owner's jump.

## MoveTiming changes and replay checks

The numbered findings below describe the earlier build. This section supersedes the proposals for 4, 14–15, 10, 13, 19, 20 and 12. The numbers here come from the original executable, script defaults and **offline simulations** in `tests/move_timing_test.cpp`. In the game (Every frame at 500 FPS against Original, same input script) the moves then matched: vault 594 and 597 ms, barge into a door 566 and 564 ms, jump to a ledge 812 and 823 ms, wall run and walking off a ledge the same. A fall of 1016 units, just under the limit, could be rolled at 62 steps but killed at 500 without this module, and can be rolled with it. The roll window of a plain fall is the same at both rates. Findings 1 (`src/rate/stock_windows.cpp`), 6 and 7 (`src/rate/moves_native.cpp`, `src/rate/pawn_physics.cpp`) and 21 (`src/rate/ai.cpp`) were also addressed separately; see [TRICKS.md](TRICKS.md) and [FINDINGS.md](FINDINGS.md).

Use a test build, `Harness.Play` and `Harness.Out` as in `src/harness/play.cpp`. Wait for the ready marker. Compare `[Modules] MoveTiming=0` and `1` on the same route in Every frame. For 31, 62, 144, 500, 1000 and 4000 Hz set `Harness.Step` to 0.032258064516, 0.016129032258, 0.006944444444, 0.002, 0.001 and 0.00025 respectively. Require identical rows at 1/62 and check Original separately, including a live switch. Check the log for skipped sites. Keep other modules and bindings unchanged. For `pad`, use `Harness.ControllerProbe=3`, neutral `pad 128 128 0 0`, forward Y=0, back Y=255, jump `l1`. Put each timed command on its own line and finish with e.g. `5 end`. Use the default English keyboard bindings below. Start points are from [the route notes](TRICKS.md), normally TT_EdgeA01_p.

Play records position, velocity, rotation, physics and move. Use a debugger or a separate trace for the internal fields named below. Times relative to a move or animation require a first pass to find it, then shift the command times and repeat across one stock interval. Keep only runs reaching the intended move. Match input onset to the receiving poll. Compare live FPS, 1% low, frame time and `Harness.Delay` separately with fixed stepping off.

### 4. Last rollable sweep

On the hard roof try `0 place -24000 2110 7677 0`, `1 lift 1008`, `1 speed 0 0 -100`. First locate impact without crouch. Replay with `down LeftShift` 100 ms before impact and `up LeftShift` 200 ms after. Try 992, 1000, 1008, 1024 and 1050, adjusting lift until **counted** drop matches. Compare pawn +72C minus Z at 1206F0A, move 72, health and move 91. Lift and counted drop can differ. A hard landing from 1000 or more without a save should still cost 100.

Only the automatic 72 comparison uses the drop at the start of the reference interval. It starts with the first uninterrupted qualifying check for that pawn and origin. For a boundary between samples it estimates height from the preceding displacement and chooses the nearer real sweep boundary. The actual floor and damage checks are unchanged. In the constant 1500-down model starting at 996, stock reaches 1020.19 before the next check. With valid roll input, 1008 and 1016 remain eligible through impact at all six rates. Previously 1008 lost eligibility at 144 and above. At 1024 stock rejects and so do the faster rates. At 31 the original single sweep already goes to 1044.39 and still admits 1024. Sweep phase, gravity, origin changes and actual contact can move the cutoff.

### 14 and 15. Timer charges and vault seek

The player moves below all use slot +11C at 11F2CF0. Count **charged updates**, including the first post-physics update, which can be the entry frame. The original subtracts single-precision H until nonpositive. For .5 s the 31st subtraction still leaves time. This build carries unused time into a timer rearmed by the same callback. Actor timers, inline zero timers and move age stay native. No input is queued and the +105 ms attack in finding 15 still uses the actual age. Rounding that gate would reject an immediate press.

| Hz | Wall turn | Grab jump | .5 s timer or type 0 exit | Type 4 up / over / exit, cumulative | Type 4 exit ms |
|---:|---:|---:|---:|---:|---:|
| 31 | 1 | 4 | 16 | 9 / 19 / 33 | 1064.52 |
| 62 | 1 | 7 | 32 | 18 / 37 / 65 | 1048.39 |
| 144 | 3 | 17 | 75 | 42 / 86 / 151 | 1048.61 |
| 500 | 9 | 57 | 259 | 146 / 299 / 525 | 1050.00 |
| 1000 | 17 | 113 | 517 | 291 / 597 / 1049 | 1049.00 |
| 4000 | 65 | 452 | 2065 | 1162 / 2388 / 4194 | 1048.50 |

These are uninterrupted deadlines observed on the first available post-step. At 31 Hz the extra half frame on a 65-step vault is 1.54%. Short timers can miss 1% even at higher rates. An interrupted precise move or a hitch spanning multiple stages can depart further. Check timer +148, age +88, stage and actual exit. A changed exit time can change which move receives the next press.

* Vault control — `0 place -7570 -6060 6757 16384`, `0 speed 0 610 0`, `0 down W`, `0.150 down SpaceBar`, `0.200 up SpaceBar`, `2 up W`. Move 9 inherits SpeedVault from move class 8. Confirm ActiveVaultType separately. For type 4 use a 145–192 high obstacle while rising, and for type 0 a 0–48 step while level or descending. At AD1018 check the seek argument on top of the stack after adjustment, .263871 s or −.016129 s before animation clamping, even when up was skipped. Compare the next accepted jump, snaps and exit velocity.
* Grab jump — start `0 place -5500 -1632 5700 32768`, `0 down W`, `0.625 up W`, `0.900 down Q`, `0.950 up Q`, `1.250 down SpaceBar`, `1.300 up SpaceBar`. Require a stationary hang or pipe, facing at least 45° away. Move 13 should write JumpVelocity on the 112.90 ms deadline.
* Wall — `0 place -7560 -5000 6237 54613`, `0 speed 325 -563 0`, `0 down W`, `0.130 down SpaceBar`, `0.160 up SpaceBar`. On 4/5 the automatic precise turn starts after one H. Test a second jump around the transition and separate its launch yaw from that turn.
* Slide and climb dodge — sprint with `0 down W`, `1 down LeftShift`, `1.300 up LeftShift`. Verify 16, then try SpaceBar at entry +505 ms. Check pending uncrouch and the automatic abort to 15 at 516.13 ms if uninterrupted. On a head-on wall approach, press D and SpaceBar together in 6, release after 40 ms and verify 49/51/52. Check grab, vault and wall flags at the same deadline.

### 10 and 13. Stick release and short taps

* At a folded hang (3, CurrentFoldedType 1), hold `pad 128 45 0 0`, tuning Y until the action trace says 7. For an animation ending at 1.160 s send `1.154 pad 128 128 0 0`. Expect 10 when the last 7 is less than H old and CanDoMove passes. A 40 ms neutral or explicit down cancels the help. Verify shimmy abort and action 9 still run immediately. If root motion suppressed action dispatch entirely this case proves nothing. The stick readiness latch stays native.
* On level ground from rest send `0 down W`, `0.148 up W`, `0.188 down W`, `0.300 up W`. At the first release expect no forced velocity 35 or .25 s PlayStop, matching ten stock polls. Repeat with 120 ms (stop) and 170 ms (no stop). The last stock short tap has nine active polls. Use the midpoint of the final poll interval to judge an unsampled release. Near 145.16 ms a real edge is ambiguous, especially at 31 Hz.

### 19. Springboard and kick history

Start with `0 down W`, `0 speed 600 0 0` on a long clear eastbound approach. Use `3.100 down SpaceBar`, `3.150 up SpaceBar` at a springboard, then a separate jump at 2.8 s and `3.100 down LeftMouseButton`, `3.150 up LeftMouseButton` near a kick target. Record speed and bGoingForward from spawn, including before Play starts. A single speed command sets only an initial value. At the actual query compare the ring at +584/+58C/+598 and the three slots starting at the next write index. For the board also check the second ledge geometry. For the kick use the verified-hit time.

Expect one bin per 5H (80.645 ms), wrap at 3.22581 s. The simulated cold ring at constant counted 600 after 3.10 s has 38 writes, one initialized and two full bins in the query, average 409.556 at every rate. Before this change it gave 432.432 at 31 and about 600 at 144 and above. This yields distance / 409 for the 1 s board cutoff and about 63.01 damage before other modifiers at base 100. A warm constant ring gives 600 and 92.31. Live speed and ring age decide which values apply.

### 20 and 12. Barge and ladder

* In edge_p at Rooftop_Action use `0 place -9364 -6298 7261 0`, `0 speed 470 0 0`, `0 down W`, `0.120 down SpaceBar`, `0.170 up SpaceBar`, `0.225 down LeftMouseButton`, `0.275 up LeftMouseButton`. Require 85. Sum its separate upward sweep requests at 120930D, and record +1F4, actual Z gain and overhead vetoes. Uninterrupted clear budget is 61.9355 over 16H instead of 60.48 at 500 or 60 at 144, 1000 and 4000. The last request is fractional. A blocked slice is spent. Door contact can interrupt the move and peak height includes other physics.
* Climb a ladder with `0 pad 128 0 0 0`, centre the stick on rung 8 and settle in 21. Taking 2.000 s as a common poll, send `2.004 pad 128 210 0 0`, `2.010 pad 128 255 0 0`, `2.260 pad 128 128 0 0`. Tune the first value to action 8. The first sampled max (hint 4 and max flag) should start fast descent, including after a new slow rung less than H old. Expect one cancelled slow clip at 144 and above in the aligned model, no leftover precise target or hand toggle at .1 s, and no cancellation at 31/62. Compare Z after 250 ms with direct max. Repeat at rung 4 and with max at 2.030 s. Neither should promote an active slow rung. Check hand, camera, sound and stop at the bottom.

## Scope and how to read the numbers

- Native addresses are hexadecimal function headers under evidence/c. Script references are under evidence/uc/TdGame, with TdMove_ and .uc omitted for move names. Defaults can be overridden by config. I scanned the move and pawn virtuals, the rate hooks including src/phys/rate.cpp, then the scripts for state, input, timer, geometry and per-step operations. I followed suspicious paths through callers and compared TRICKS.md, ENGINE62.md and EXACT62.md. This is a source screen with selected path analysis. No live object layouts, effective bindings, animation events, device reports or map geometry were observed.
- H = 1/62 s = 16.129 ms. Examples compare uniform H and 2 ms steps, aligned at zero unless stated. Times are game time, distances in engine units, axes after mapping unless specified. Numbers are calculations or constructed branch inputs, never measurements here. Float timer counts assume a float store each subtraction. Near equality, clock precision, phase and the first charged update matter. Confidence distinguishes the code path from its occurrence.
- For **every proposed change**, leave the entire original path intact at the stock step and in Original mode, including split physics calls from a reference step. Use the enclosing step to decide this. Keep real collisions, input and one game update per frame. Use elapsed time locally, clear extra history on discontinuities, never hold inputs or wait for a future sample. First compare proposed decisions in logs. Where sampling itself loses information, give priority to responsive controls and document the remaining difference. No universal way exists to reconstruct an unsampled edge.
- All tests below are **future** scripts. Start only after lab.ready(p) or the log ready marker. Replay identical starts, equipment, direction and approach speed. Shift the input schedule across H in 1 ms increments. Compare stock and modified 62 traces exactly, then 30, 144, 500, 1000 and variable steps against stock, including distance, height and event times. Separate categorical outcomes from the 1% target. Record input delay, average FPS, 1% low and frame time on matched runs if a fix is tried.
- Use physical-time schedules, log the actual poll and pawn times and capture pre/post move, physics, capsule Z, velocities, floor, base and contact fraction. For rolls add raw LT, event kind, ignored flag, bDuck, latch, stamp, old move, both fall heights, damage and final move. The tour pad command (src/harness/tour.cpp:45,109–113) takes button bits and sticks. For trigger tests use Play with `Harness.ControllerProbe=3` and the L2 byte of `pad` before thresholding. Use Shift as control. A button bit alone cannot reproduce LT chatter.

## Native dispatch and callback map

Actor_vf16C B56BC0 and vf1B0 B56360 lead through script tick, state and timers into physics on the ordinary path. TdPawn_vf1E4 12B2D50 calls +124 and looks up the current move again for +118. TdMove 11FCE10 handles precise movement, TdPhysicsMove 1206DF0 includes automatic transitions. Pawn_vf1E4 EFAD60 dispatches physics via +3E8. TdPawn 12B0960 clears slide contact per dispatch, 12BEB80 can set it. After physics TdPawn_vf1B8 12BED30 can select 38, then calls +11C on the **then current** move. A new move can receive a whole post-step on its entry frame. Input ordering relative to individual actors must be logged.

The six requested slots cover 62 move bodies including bases. Counts are 34 pre, six post, four +114, twelve +12C, five +130 and one +134. TdMoveReachSpec is a navigation class. For identification see the native wrappers around 11ABB00–11AC4C0 and 11B4060 and the corresponding script declarations. Some roles below are inferred from use.

| Move slot | Role |
|---|---|
| +114 | GetAimMode (base 11F2D70), including Grab, Jump and Climb overrides |
| +12C | Class-specific. Landing soft surface, Slide slope, Grab leg support, GrabTransfer context, Swing position, WallClimb hand plant, WallRun forward test, Barge extra targets, two bot jump landing helpers, BotLanding stretch and SlideBot abort test |
| +130 | Grab free hang, Slide abort (11F8640, back or speed), Swing angle, WallClimb double jump, WallRun side test |
| +134 | Swing.UpdateShimmy (11AC240 wrapper). Pawn's slot has a different meaning |
| +11C | Base 11F2CF0 subtracts dt from a positive move timer, calls OnTimer at or below zero, then advances that object's MoveActiveTime even if the callback switched moves. TdMove:921–950 also distinguishes inline zero from actor timers |

## Findings in estimated player impact order

### 1. A light LT touch can waste the next full squeeze (20, 91)

**High confidence in the mechanism, unknown controller incidence.** FWindowsViewport_ProcessInput 41F1C0 (00410000.c:11257–60) turns each trigger into a button at byte **>30**. Stick clicks are button bits, four stick axes are scaled by 32768. Changes in the 16 buttons emit edges, held repeats are event 2 on real-time deadlines (delays at +4C/+50, effective values unverified). UInput_InputKey C1BED0 and C1B340 separate press and OnRelease execution. A held repeat supplies no new sampled zero. Engine/PlayerInput.uc:554–555,567–569,579 binds LT and Shift through crouch, LB through jump. TdPlayerInput:27–46 can ignore either edge, otherwise it writes bDuck.

TdPlayerPawn.Tick:611–636 observes the level even on the ground outside Dying and UncontrolledFall. The first one latches RollTriggerPressed even when the strict previous stamp + 0.6 < now fails. Only a sampled zero rearms it. TdPawn.CanSkillRoll:2526–33 needs stamp + 0.2 > now.

**Test.** Once world time is well past 1.6 s (TdPawn:4495 initializes the stamp to 1), wait a second at rest and use a known rollable jump at t=0. Send LT 32 from +407 to +412 ms, zero until +500, then 255 through landing. With landing samples at 612.90/612 ms, 62 misses the pulse between 403.23 and 419.35, stamps on poll 31 at 500 ms, age 112.90 ms. At 500 it stamps at 408, releases at 412, rejects the second squeeze after 92 ms and lands aged 204 ms. Compare latch and move 91. Repeat with 30, 31 and no pulse. Without the pulse the aligned model accepts both (112.90 and 112 ms). Separately retry at +598 after a registered t=0 and release. At 62 the next poll at 612.90 passes, at 500 the rejected 598 press stays latched through cooldown. A missed short release can reverse the advantage.

**Smallest candidate.** Evaluate a separate roll-only copy of the latch and cooldown on elapsed H boundaries using recorded duck levels. Compare it at contact before adopting it. Leave real crouch, coil, bindings and trigger threshold alone. An LT-only debounce would need device evidence.

### 2. Clean early presses and apparent late rolls (11, 2, 20, 91)

**High on gates, medium on phase.** Even one held squeeze starting at +408 in the previous model is 193.55 ms old at 62 and 204 ms at 500. Away from equality the accepted sampled ages run from 0 through 12H or 99 × 2 ms. TRICKS.md:34,319–325 reports keyboard +419–613 versus +414–612. That test establishes a similar sampled window on that route (330 nominal drop, 298–299 counted). It cannot exclude a phase shift or an earlier LT event.

TdPlayerPawn.Landed:481–489 applies damage, calls the move and resets the origin. TdMove:844 and Landing.StartMove:57–102 can go through 20 straight to 91 or EndLanding in one call. SkillRoll:6–13 requires 20 when queried. Landing:214–225 and TdPlayerMoveManager:17–65 route a subsequent walking duck toward slide/crouch. I found no separate bJustLanded grace period. At speed 600 the sweep covers 9.68 versus 1.2 units. An LT edge at 610 ms can precede a 612.90 callback but follow a 608 callback. Actual sweep and poll order decide this. An edge after the decision cannot rescue it at either rate.

**Test and repair.** On the keyboard route sweep a single full LT onset from +390 to +635, hold 300 ms. Sort by last pawn tick before Landed, then age, height and result. For a demonstrated early-age discrepancy compare the roll-only timestamp and landing on the same reference clock as §1. Preserve the synchronous cutoff. Do not grant a blanket extra frame after impact.

### 3. The roll press can also start a coil (11, 12, 13, 14, 7, 73, 50, 61)

**High on branches, medium on ordering.** TdPlayerController:2407–27,3942–45 checks held crouch and jump. TdPlayerMoveManager:152–185 tries 61 on action 5. Coil:11–50,96–102 rejects Falling 2, descending 14, root rotation and weapon 1, needs falling physics and forward speed ≥100. Jump:245, TdPhysicsMove:154 and 1206DF0 can move 11 to 2 below −400 vertical speed before the sweep. If the crossing is at 405 ms and LT starts at 410, a 500 Hz step can already have exited by 408. At 62 the previous check at 403.23 can leave 11 active for input at 419.35. This requires input dispatch before that exit. The stamp can be valid in either case.

With Coil:104 and TdPawn:4354, TdMove:441–443,514–516,992–1035 shrinks a 90 half-height to 61 with a 29-unit center shift and can restore it on exit (also check ground clearance). Damage can read 540 before restoration and Landing read 511 after a +29 shift. The existing boost adjustment in src/rate/pawn_physics.cpp:570–622 does not choose the move.

**Test and repair.** Run forward, LB at zero, sweep LT across the measured −400 crossing ±25 ms. Log action 5, 11→61 versus 11→2, boost, collision height and both Z reads. If reproduced, use the last reference eligibility for just this airborne transition until its H boundary, invalidating on contact or another move. Preserve the two stock height reads.

### 4. A near-limit drop can enter uncontrolled fall before the last sweep (2, 61, 72)

**High on threshold, conditional on route.** 1206DF0 tests the starting drop strictly above 1000 for enabled moves (TdPawn:4496, Falling:149, Coil:102, FallingUncontrolled:16–19). TdPlayerPawn.UncontrolledFall:1878–1933 blocks rolls, ignores input and restricts transitions. TakeFallingDamage:498–517 already treats ≥1000 as a death fall but permits a soft surface or CanSkillRoll to save it. At 1500 down, a drop to 1008 can start its final sweep at 996 at 62 (24.19 travel) or 1006 at 500 (3 travel). Only the latter has necessarily passed the pre-sweep threshold. With a valid stamp and no competing exit, this can change zero damage to 100.

**Test and repair.** Step off onto hard flat targets at 992, 1000, 1008 and 1024, LT 100 ms before predicted contact. Compare pre-sweep drop, 72 entry, state override and health. If confirmed, retain the reference interval's starting drop for this automatic transition only, ending the allowance at the next boundary. Keep actual damage height and ordinary fatal drops intact.

### 5. A brief intermediate landing can erase roll height (2, 20, 78, 91)

**High on reset, medium on geometry.** 12B0CA0 sets the falling origin on a physics transition. 12BEF70 checks walking support. TdPlayerPawn:481–489 resets after even an empty move landing handler (e.g. SkillRoll:54). Also tag TdFallHeightVolume:15. A grazing ledge with *effective* support over 4 units takes 6.67 ms at 600. That can fit between 62 Hz support checks and span three at 500. If a second real fall starts 40 units lower, a drop of 220 becomes 180, below the 200 roll minimum. A continuous sweep may hit at both rates. A narrow mesh alone proves nothing.

**Controls for all roll tests.** Landing.CanDoMove:20–27 excludes 29 and 91. Landing:57–102,299–303 uses ≥200 and hard ≥530 (ordinary hard damage 15). A hard soft-material landing wins over roll (11F9FC0 checks the probe, normal Z >0.9 and material). Heading dot normalized **3D** velocity below −0.3 with walking state ≥4, prior 25 or backwards 78 can veto animation. TdPawn:2526–33 also checks weapon 1, current 25/72/32 and 20 following MeleeBase. Damage precedes this move change and lacks the same backwards gate. No damage alone cannot identify 91.

**Test and repair.** Forward at 600, vary lateral offset one unit per replay across a lip, LT 90 ms before final impact. Log every Landed, base, volume touch, move and origin write. Repeat at 520/540 and on soft material. If only a spurious floor probe causes the reset, confirm support at the reference endpoint for that probe. Preserve actual blocking landings and volume resets.

### 6. RoofSteer can move the fall origin beyond the roof (38)

**High on side effect, medium on duration.** src/rate/moves_native.cpp:425–448 lends contact for two H and restores only the flag. 1208D70 runs the speed cap and writes pawn +72C from current Z even at neutral unless move +1AC bit 0 records a volume. RumpSlide:34–60,92–97 and 11FA1C0 allow time away before the >0.1 s probe path. After the last real touch, up to 16 false samples at 500 mean 32 ms of extra writes versus zero synthetic samples at 62. At −600 that could subtract 19.2 from a remaining 210, enough to lose a roll. A move exit can truncate it. The static history is keyed by move pointer, which can survive re-entry.

**Test and repair.** Slide off a clean eave with stick neutral, then full left during the last 50 ms. Press LT 80 ms before impact. Record genuine and borrowed flags, +72C before/after, speed and 91. Repeat with a height volume. Require evidence of the same roof for continued steering, expire history on exit and isolate steering from the origin write when contact is synthetic. Check that genuine missed contacts still track roof height.

### 7. Unbounce can remove downhill speed (38)

**High on vector math, unverified at the restore site.** RumpSlide:15–41,92–97 allows 0.6 ≤ normal Z < 0.9 and uses falling physics. See 12C0980 deflection and 12C25FF, src/rate/pawn_physics.cpp:59,155–170,222–236,249,345–378,938. A matched first blocked sweep still in Fall can enter Unbounce. The steep test includes horizontal normal length above 0.7042. Passed and Scrape apply to Walk only. For n=(0.8,0,0.6), requested (300,0,−405) has dot −3. Tangent projection gives (302.4,0,−403.2). At 62 there is no extra clip. At 500 the helper given this result clips X to 300, losing 2.4 per such call and pointing into the roof again. Actual native output may differ, including subsequent velocity reconstruction.

**Test and repair.** Hold downhill then alternate full left/right every 250 ms on roofs with normal Z 0.61, 0.69 and 0.75. Log matched/blocked, wanted, velocity through Restore, full normal dot, speed and distance after 1 s. If confirmed, preserve legitimate tangent acceleration on slide faces and limit only excess separating speed along the 3D normal. Retest vertical walls.

### 8. A little strafe cancels the sprint launch correction (1)

**High on missing branch, medium on magnitude.** TdPlayerController:3984–95,4908–9 needs forward and magnitude above 0.7 and positive velocity dot. From rest walk acceleration runs first. src/rate/pawn_physics.cpp:647–663,707–752 preserves that phase only at zero strafe and zero turn. See 12B57F0, 12BD920, 12C2DB0 and TdPawn:4478–87. For forward 0.8 and side 0.01, model forward acceleration ≈7 × (390 × 0.8 + 10 × 0.8 / hypot(0.8,0.01)) = 2254. One stock update gives 36.35. At 500 the first 2 ms of Advance gives about 4.75, then a representative sprint acceleration of 1000 gives about 18.9 by H, ignoring steering and curve variation. This example requires a nonzero side after dead zone.

**Test and repair.** Step from rest to mapped (0.8,0), (0.8,0.01), (0.8,0.2), then add slight yaw. Compare launchLeft, acceleration choice, speed and travel at H and 100 ms. Integrate both walk axes for the unused launch interval with current direction, ending on release, obstruction or reversal.

### 9. Jump and dodge depend on the order of stick and button samples (1, 4/5, 6)

**High on dispatch, conditional on eligibility.** Engine/PlayerInput.uc:519,526,532,535 sets all four axis dead zones to 0.3. TdPlayerInput:148–158,188–215, TdPlayerController.SetInputHint:2471–2522 and TdPawn:1073 replace hints each eligible poll. Lateral magnitude >0.3 overrides longitudinal >0.8 and rewrites max (>0.96). Wall override:4505–35,4918–19 uses 0.8. TdPlayerMoveManager:17–47 and DodgeJump:15–37 prioritize 33 on max side. Walking clears jump flags at :4032–33. LB at +4 ms and max side at +10 arrive together at 16.13 for 62. At 500 a legal ordinary 11 can already launch at +4. TdPlayerMoveManager:445–502, WallrunDodgeJump:11–23 and WallClimbDodgeJump:11–23 use direction for 34 versus 12 on a wall or 49 versus rejection on a climb.

**Test and repair.** From level ground without a ledge, replay those edges both ways, then repeat during stable wall run and climb. Log axes, hint, max, LB edge, action 1 and chosen move. Snapshot hint and max from the same poll as the action if dispatch uses mismatched samples. For a real later change keep the immediate jump. Exact grouping would require knowledge of future input.

### 10. Grab can miss a pull-up or switch to it sooner (3, 10, 14, 21)

**High on latches, medium on animation overlap.** TdPlayerController.PlayerGrabbing:4169–4315 clears left-stick readiness on entry except 21. SetInputHint:2517–22 rearms **after** writing the current hint when both axes are below 0.3. A neutral gap from +4 to +10 followed by full forward can be invisible at 62. At 500 it rearms for hint 3 and action 9 instead of 7 (10× axes, lateral priority). TdPlayerMoveManager:411–416 tries 10 on 9. Independently Grab:548–564 overwrites the folded pull-up request on every action with whether it was 7, even before early returns. Grab:807–833 consumes it at animation end. A 6 ms release just before that callback can erase the request only at 500 if actions run. Root motion can suppress dispatch.

**Test and repair.** Grab while holding forward, insert the gap after entry, then separately hold 0.5 forward and release 6 ms before folded end. Log readiness, root flags, 7/9/0, folded flag and 10. For folded end retain the last eligible 7 within the current reference interval, clearing on explicit contrary action or exit. If neutral rearm alone differs, evaluate only that hint latch at H boundaries, leaving physical axis control live.

### 11. Normal landing acceleration depends on the final sliver of a step (20 → 1)

**High on calculation, medium on speed effect.** Landing.LandNormal:177–190 sets bForceMaxAccelOneFrame for forward hint 3, human, no heavy weapon. src/rate/pawn_physics.cpp:270–281,789–816 budgets H × unused walk time / parent fall time on a nested landing. src/rate/stock_windows.cpp:103–119,155–170 reconstructs impact phase for a qualifying side jump only. Suppose a normal jump has 9 ms of flight left at a shared boundary, ignoring sweep retreat. At 62 the budget is 7.13 ms. At 500 the fifth slice has 1 of 2 ms left, producing 8.06 ms. Change impact to 9.8 ms and the comparison becomes 6.33 versus 1.61 ms. At 1000 extra acceleration that second difference costs about 4.72 speed units before drag.

**Test and repair.** Hold full forward from takeoff through normal landings, vary floor height to shift impact by 1 ms. Log parent dt, unused time, bit consumption, boostLeft and speed 30 ms later. Extend reference impact phase accounting to ordinary confirmed flight, including sweep retreat and split calls. Clear on teleport, actual new fall or blocked landing.

### 12. A ladder flick can buy a slow rung before fast descent (21)

**Medium.** Climb:125–147,207–255 saves the action but returns while animating or using precise location. With step >4 it starts fast descent on max hint 4. Otherwise a valid downward action in aim mode 3 can start a normal step. See PlayerGrabbing above and 120ABE0 for continued fast descent. Down 0.5 at +4 ms then 1 at +10 gives a first poll of max at 16.13 at 62. At 500 action 8 at +4 can make the ladder busy before action 10.

**Test and repair.** On idle rung 8 replay that ramp, then instant max. Log aim, busy flags, wanted action, fast flag and Z after 250 ms. If confirmed, allow promotion of the first downward step to fast descent within H when the same ladder and clearance checks still pass. Preserve hand and precise-location cleanup.

### 13. Short taps can force a stop at only one rate (1)

**High on gate.** TdPlayerController:3956–75,3980–83,4005–16,4054–4113 accumulates the whole active step. From zero with first sample at zero and release at 148 ms, ten charged samples give 161.29 ms at 62. At 500, 74 give 148 ms. Only the latter passes 0 < AccelerationTime < 0.15, normalizes velocity to 35, sets stopping and arms PlayStop for 0.25 s. Animation state can clear it.

**Test and repair.** From idle hold full forward 140–170 ms, release and reapply 40 ms later. Compare stopping, velocity and distance after 300 ms. Base only this cutoff on the equivalent count of active reference polls using elapsed time and phase. Keep actual acceleration live.

### 14. Vault stages finish early and seek a different animation pose (8)

**High for uninterrupted timers.** SpeedVault:431–457,511–605,651–656 chains move timers through precise targets. Type 4 up/over/down 0.28/0.30/0.45 s cost 18+19+28 = 65 charged steps (1048.39 ms) versus 140+150+225 = 515 (1030 ms). Type 0 skips up and costs 516.13 versus 500 ms. The over transition also seeks to up time minus DeltaSeconds (type 4, 263.87 versus 278 ms). These are timer charges. First post-step ordering and actual interrupts affect wall time.

**Test and repair.** Run forward, LB before a 160-unit obstacle while rising, verify type 4, then use a low type 0 obstacle. Sweep another jump across the end ±25 ms. Compare stage timestamps, animation position, snap distance, exit velocity and first accepted jump. Use cumulative elapsed deadlines from the stock charged counts for these stages and H for that seek offset. Preserve the inline skip and carry overshoot.

### 15. Delayed launches, early attacks and slide exits (13, 4/5, 11, 32, 16, 49/51/52)

**High on counts, conditional on first charge.** These share 11F2CF0 or its post-step age. Measure from the same first eligible update. For timer sites use the same local reference deadlines as §14. For age predicates compare completed reference age only at that gate.

| Evidence and effect | 62 versus 500 | Script and comparison |
|---|---|---|
| GrabJump:61–79, deferred velocity write | 0.1 costs 7 steps (112.90 ms) versus 51 (102 ms) | Turn away from hang, LB once, compare Z and time at JumpVelocity write |
| WallRun:262,296–309,410, start rotating along wall | 0.01 costs 16.13 versus 10 ms | Enter parallel wall run, LB +12 ms from entry, log precise yaw start and launch yaw separately from the launch hook |
| MeleeAir:23, TdPlayerController:2063–77, TdPlayerMoveManager:201–213, unarmed attack rejected while 11 age <0.1 | At a +105 ms edge, last completed age can be 96.77 versus 104 ms | LB then tap attack +105 with no barge target. Compare age at action 3 and 32 entry |
| Slide:56–83,170–182, pending release aborts to 15 | 0.5 costs 516.13 versus 500 ms | Sprint, LT for 300 ms then LB +505 from slide entry. Compare bGoingInto, abort and action recipient |
| WallClimbDodgeJump:51–62, grab/vault/wall checks rearmed | Same 516.13 versus 500 ms | Max side + LB while climbing, arrange lip at +505, compare three checks and next move |

### 16. A second wall can inherit the first wall's scrape (1)

**High on history reuse, conditional on contact pair.** src/rate/pawn_physics.cpp:175–193,195–235,815–817. After Passed declines a blocked walk, Restore records wallNormal but chooses Scrape history by age alone. Two distinct faces 8 ms apart fit within 1.5H = 24.19 ms. For 300 into the new wall, 400 along it, 400 measured along and zero saved gain, a fresh shallow hit preserves 500 (stock turning rule 12B7860), while the 500 Hz repeat formula returns 400. At 62 the hook is bypassed. A real double hit inside one sweep might also lose speed.

**Test and repair.** Hold diagonally into a convex seam with 4–8 units between contacts, repeat on a straight wall. Log both normals, actor, Passed, age, gain and exit speed. Reuse gain only on a continuous face with compatible normal and base. Clear on genuine separation.

### 17. Temporary walking support can outlive the route across a gap (1)

**Medium.** src/rate/pawn_physics.cpp:474–495 tests Ahead on entry to a steep gap. While bridge remains positive, a subsequent miss can still get normal (0,0,1), artificial clearance and the previous base, without another prediction. In the ordinary no-hold case H minus successive 2 ms charges allows eight positive remainders (16 ms including entry, seven later calls). At 62 there are zero synthetic calls. At 600 a reversal can change the predicted support point by several units.

**Test and repair.** Approach a seam with a walkable far side and open flank. Turn sideways +4 ms from the first steep hit and press LB +10. Compare true line result, predicted support, base, physics and jump acceptance. Invalidate the bridge on direction/base change or a failed recheck of the original destination. Keep the straight crossing control.

### 18. The falling hit velocity gate disappears above 333 Hz (2, 20)

**High on branch, low on incidence.** In TdPlayerPawn_vf1F8 12C0980 immediately before 12BEB80 and +1F4, a nonteleported primary landing hit needs fraction >0.1 and elapsed hit time >3 ms to reconstruct velocity from displacement. At 62 the effective fraction threshold is 0.186. Half a sweep is 8.06 ms versus 1 ms at 500, where even a full step cannot qualify. A clean constant-speed move can give identical answers. With extra +100 X motion, for example, incoming (−300,0,−900) could read (−200,0,−900) only at 62. Facing +X, dot changes from −0.316 to −0.217 across the Landing:64–68 backwards veto if walking state ≥4 survives. Sweep in src/rate/pawn_physics.cpp:353–361 declines mismatched displacement.

**Test and repair.** Jump backwards onto a moving/current surface, LT 100 ms before contact. Compare displacement, fraction, velocity at +1F4 and at Landing, walking state and 91. If it survives, reconstruct from accumulated reliable displacement and reference hit time for this branch. Avoid dividing a tiny rounded displacement by a tiny dt.

### 19. Speed history changes springboard eligibility and air-kick damage (7, 32)

**High on indexing, conditional on speed profile.** TdPawn:4377–78, 12C34E0, 12BED30 and GetAverageSpeed 12BA620. Forty bins over 3 s request 75 ms. Strict overflow resets elapsed to zero, so bins last 5H = 80.65 ms versus 38 steps = 76 ms. The ring wraps after 3.226 versus 3.040 s. A 0.25 query truncates to three bins and begins at the **next write slot**, then the last two. This mixes in an initialized or old bin.

For an initially empty ring with counted speed 600 throughout, at 3.10 s there are 38 versus 40 completed bins. The former reads one empty 75 ms bin with two full ones, about 409.56 versus 600. MeleeAir:283 scales damage by these speeds /650 clamped to 0.6–1 (0.630 versus 0.923). SpringBoard:38–49,217 compares distance / integer speed against 1 s. Other trace limits may hide the difference.

**Test and repair.** Sprint from spawn, then vary slow/fast input around a ring wrap. LB at the board or attack airborne at 3.10 s in separate runs. Log index, three bins, average, time-to-ledge and damage. Accumulate distance and elapsed time in stock-length bins, splitting excess into the next bin. Preserve the original read index and initialized bin durations, including for src/ui/practice.cpp:308–312.

### 20. Air barge changes jump clearance (85)

**High on requested boost, conditional on clearance.** AirBarge:19–25,187–190 and 1209110 subtract a whole 240 × dt while boost left is positive, then probe overhead and request movement. With full clearance and uninterrupted updates the 60-unit budget gives 16 × 3.871 = 61.94 at 62. Float subtraction at 500 leaves a tiny positive remainder after 125 debits, giving 126 × 0.48 = 60.48 (60 if rounded out earlier). At 30 the result is 64, at 144 it is 60. The Coil path addresses a different class.

**Test and repair.** LB then unarmed attack +80 ms approaching a breakable target, verify action 3 selects 85 (TdPlayerMoveManager:201–213). Log +1F4, accepted Z deltas, overhead hits, peak and exit. Budget the stock total over its charged duration, prorate the final slice, preserve each actual clearance veto and stop on exit.

### 21. Repeated failed landings can shove, launch or kill the player sooner (falling pawn)

**High on counter, unknown reproducibility.** Pawn_vf1F4 EFF5A0 requires a failed support check and a successful changed relocation. Each qualifying call adds independent random X/Y impulses up to ±0.1 GroundSpeed and increments FailedLandingCount. Starting at 150 and every 50 it assigns at least JumpZ or 1. Count >300 deals 1000. src/rate/ai.cpp:597–622 paces bots only. At one qualifying failure per update, 150 and 301 charges cost 2.419 and 4.855 s versus 0.300 and 0.602 s. Ordinary successful impacts do not count.

**Test and repair.** Walk off a narrow rail holding toward a wedged seam for 5 s. Log relocations, count, impulse, launch and health across repeats. If reachable, pace only the player's failure effects by elapsed time within one continuous failure episode. Preserve all real probes, callbacks and success resets.

### 22. The camera can follow a ramp differently (1)

**High on threshold, medium on visible effect.** 12BEF70 calls +428 only for absolute walking Z change >4 through MaxStepHeight. 12BA240 adds the offset to two mesh components clamped to ±24. src/rate/pawn_physics.cpp:502–518 changes decay only. At 310 vertical units/s on a ramp, 5 units trigger the addition at 62 while 0.62 at 500 does not.

**Test and repair.** Hold forward for 1 s up a uniform slope, then repeat down and across a single stair. Compare capsule Z, both +188 offsets and eye Z. Evaluate the threshold on signed travel accumulated over H, applying only the corresponding visual offset. Reset at direction changes or discrete steps.

### 23. Scaled right-stick motion can rearm look during a grab jump (13)

**Medium.** GrabJump:83–114 and src/rate/look.cpp:589–605 can suppress excessive yaw early in a turn-away launch. TdPlayerController:1778–82,1822–28 rearms when both processed look values are below 0.3 in magnitude. TdPlayerInput:148–178,188–232 applies yaw-dependent acceleration (threshold 0.9, squaring on the lower branch when enabled and yaw nonzero), sensitivity and dt. src/input/turn.cpp:20–39 adds fractional carry. At 100 shaped yaw units/s with zero pitch and fresh carry this gives 1.613 versus 0.2. A held stick can thus rearm at 500 before neutral. Carry phase matters. Sticky aim (TdWeapon:2213–77) and target selection can change the inputs. I did not isolate a further aim-help defect.

**Test and repair.** Face away in hang, LB with strong same-sign turn to trip suppression, then reduce to calibrated 100/s without crossing neutral. Log pre-carry axes, final axes, latch and yaw with and without a target. Test rearm using the same processed rate expressed over H before carry.

### 24. Fractional camera carry also leaks into sprint turn drag (1)

**Medium, small expected effect.** src/input/turn.cpp:20–39 feeds accumulated yaw back to aTurn. src/rate/pawn_physics.cpp:640–657 rescales it by H/dt when the integer agrees. At scale 1, 125 units/s and zero initial carry, the first four 62 steps truncate to 2 each. At 500 the values 0.25, 0.5, 0.75, 1 become 2, 4, 6, 8. Mean 5 versus 2 changes the drag term at speed 650 by about 0.595 units/s² (12BD920, TdPawn:4487, Drive:746–748). This assumes the input hook is active and no later modifier intervenes.

**Test and repair.** Sprint straight to 650 then hold the calibrated small turn for 2 s. Log raw scaled yaw, carry, passed integer, ReferenceTurn and acceleration. Supply pre-carry yaw for sprint drag only, keeping camera accumulation intact.

### 25. Optional motion-controller roll gesture (walking controller in falling physics)

**High on script, PC availability unknown.** TdPlayerController:1220–38,2723–26,4035–50,4929–32 requires active tilt, checks consecutive Z and Y changes above 0.35 and 0.05, falling physics and a separate 0.8 s lock. It writes now +0.2, extending effective age eligibility toward 400 ms. Ramps of 30 and 5 units/s give 0.484 and 0.081 at 62 versus 0.060 and 0.010 at 500. The adjacent disarm gesture also uses differences. Native availability delegates ADE710/11B7780 do not establish tilt on an ordinary XInput pad.

**Test and repair.** First log ControllerTilt. Only if active, jump and replay those two sensor ramps for 25 ms starting 150 ms before impact with LT up. Compare last readings, stamp and roll. Use changes over an elapsed H of sensor history for gestures only. Leave inactive configurations alone.

## Coverage by move

All rows checked for the requested patterns. Names are script suffixes, slots are TdPawn:4380–4473 defaults. A dash means no default slot or no local override among the six slots. Inherited paths still apply. Numbers point to findings including callers and affected outcomes. “None” means no additional supported finding in this pass. Bot-only, cinematic and subclass scripts were screened too. Their actual class assignments, all state combinations and all indirect native calls were not proven. The table lists 127 scripts and 58 local overrides. The other four bodies belong to TdMove and TdPhysicsMove above.

| Move | Slots | Local native slot @ address | Checked | Finding |
|---|---|---|---|---|
| 180Turn | 24 | - | Yes | None |
| 180TurnInAir | 25 | 118 @ 120C120 | Yes | 5 |
| AirBarge | 85 | 118 @ 1209110 | Yes | 20 |
| AISpecialMove | - | - | Yes | None |
| AnimationPlayback | 74 | - | Yes | None |
| AutoStepUp | 81 | - | Yes | None |
| Balance | 29 | 11C @ 11FA570, 118 @ 120A280 | Yes | None |
| Barge | 19 | 12C @ 11FA370, 118 @ 12090D0 | Yes | None |
| BargeBot | - | - | Yes | None |
| BotBlock | - | - | Yes | None |
| BotFlip | - | - | Yes | None |
| BotJump | - | 12C @ 11F7A50, 118 @ 1207970 | Yes | None |
| BotLanding | - | 12C @ 12406F0 | Yes | None |
| BotMelee | - | 118 @ 120ACC0 | Yes | None |
| BotMeleeCounterAttack | - | - | Yes | None |
| BotMeleeDodge | - | - | Yes | None |
| BotMeleeSecondSwing | - | - | Yes | None |
| BotMeleeSecondSwing_Assault | - | - | Yes | None |
| BotMeleeSecondSwing_CopRemington | - | - | Yes | None |
| BotMeleeSecondSwing_Sniper | - | - | Yes | None |
| BotMeleeSecondSwing_Support | - | - | Yes | None |
| BotPursuitFinishingAttack | - | - | Yes | None |
| BotPursuitGetDistance | - | 118 @ 11F8AC0 | Yes | None |
| BotRoll | 56 | - | Yes | None |
| BotStart | - | 118 @ 120B3B0 | Yes | None |
| BotStartRunning | - | - | Yes | None |
| BotStartWalking | - | - | Yes | None |
| BotStop | - | 118 @ 11FDFD0 | Yes | None |
| BotStopCeleste | - | - | Yes | None |
| BotStumbleFalling | - | - | Yes | None |
| BotTurnRunning | - | 118 @ 120B770 | Yes | None |
| BotTurnStanding | - | 118 @ 120B690 | Yes | None |
| BotTurnStandingCeleste | - | - | Yes | None |
| Climb | 21 | 114 @ 11F30E0, 118 @ 120ABE0 | Yes | 10, 12 |
| Coil | 61 | 118 @ 120BF70 | Yes | 3, 4 |
| Cover | - | - | Yes | None |
| Crouch | 15 | 118 @ 11FE160 | Yes | 2, 15 |
| Cutscene | 93 | - | Yes | None |
| Disabled | 23, 71 | - | Yes | None |
| Disarm | 18 | - | Yes | 25 |
| Disarm_Celeste | - | - | Yes | None |
| Disarm_Tutorial | - | - | Yes | None |
| Disarmed | 36 | - | Yes | None |
| Disarmed_Boss | - | - | Yes | None |
| Disarmed_BossCeleste | - | - | Yes | None |
| Disarmed_BossJK | - | - | Yes | None |
| DisarmedBot | - | - | Yes | None |
| DisarmedTutorial | - | - | Yes | None |
| DodgeJump | 33 | - | Yes | 9, 11 |
| EnterCover | - | 118 @ 11FE0D0 | Yes | None |
| ExitCover | - | - | Yes | None |
| Falling | 2 | 11C @ 11F7750, 118 @ 12077B0 | Yes | 1-5, 18, 21 |
| FallingBot | - | 118 @ 1207800 | Yes | None |
| FallingUncontrolled | 72 | - | Yes | 4 |
| Grab | 3 | 114 @ 11F2DD0, 130 @ 11F2E90, 12C @ 11F7F40, 118 @ 1207A70 | Yes | 10, 23 |
| GrabJump | 13 | - | Yes | 3, 15, 23 |
| GrabPullUp | 10 | - | Yes | 10 |
| GrabPullUpBot | - | 118 @ 120BD70 | Yes | None |
| GrabTransfer | 31 | 12C @ 120C1A0 | Yes | None |
| HeadButtedByCeleste | - | - | Yes | None |
| Interact | 39 | - | Yes | None |
| IntoClimb | 22 | - | Yes | None |
| IntoGrab | 14 | - | Yes | 3, 10 |
| IntoGrabBot | - | - | Yes | None |
| IntoZipLine | 27 | - | Yes | None |
| Jump | 11 | 114 @ 11F3640 | Yes | 1-3, 9, 11, 15 |
| JumpBot_Base | - | 12C @ 11F7BC0, 118 @ 12079F0 | Yes | None |
| JumpBot_Long | - | - | Yes | None |
| JumpBot_Medium | - | - | Yes | None |
| JumpBot_Short | - | - | Yes | None |
| JumpIntoGrabBot | - | 118 @ 120C060 | Yes | None |
| Landing | 20 | 11C @ 11F7970, 12C @ 11F9FC0 | Yes | 1-6, 11, 18 |
| LayOnGround | 26 | - | Yes | None |
| LayOnGroundBot | - | - | Yes | None |
| LedgeWalk | 30 | 118 @ 120A530 | Yes | None |
| Melee | 17 | - | Yes | None |
| Melee_Assault | - | - | Yes | None |
| Melee_BossCeleste | - | - | Yes | None |
| Melee_PatrolCop | - | - | Yes | None |
| Melee_PatrolCop_Remington | - | - | Yes | None |
| Melee_Riot | - | - | Yes | None |
| Melee_SupportCop | - | - | Yes | None |
| MeleeAir | 32 | - | Yes | 5, 15, 19 |
| MeleeAirAbove | 82 | - | Yes | None |
| MeleeAirAboveBot | - | - | Yes | None |
| MeleeBarge | - | - | Yes | None |
| MeleeBase | - | 118 @ 1208A10 | Yes | 5 |
| MeleeCrouch | 63 | - | Yes | None |
| MeleeDummy | - | - | Yes | None |
| MeleeSlide | 48 | - | Yes | None |
| MeleeVault | 53 | - | Yes | None |
| MeleeWallrun | 62 | - | Yes | None |
| PursuitMelee | - | - | Yes | None |
| RumpSlide | 38 | 11C @ 11FA1C0, 118 @ 1208D70 | Yes | 6, 7 |
| SkillRoll | 91 | - | Yes | 1-6, 18 |
| Slide | 16 | 12C @ 11F30A0, 130 @ 11F8640, 118 @ 11FDDE0 | Yes | 2, 15 |
| SlideBot | - | 12C @ 11F8930, 118 @ 1208D20 | Yes | None |
| SoftLanding | 78 | - | Yes | 4, 5 |
| SpeedVault | 8 | - | Yes | 14 |
| SpeedVaultBot | - | - | Yes | None |
| SpringBoard | 7 | - | Yes | 3, 19 |
| StandGrabHeaveBot | - | 118 @ 120BD80 | Yes | None |
| StepUp | 37 | - | Yes | None |
| Stumble | 35 | - | Yes | None |
| Stumble_Boss | - | - | Yes | None |
| Stumble_BossCeleste | - | - | Yes | None |
| Stumble_Pursuit | - | - | Yes | None |
| StumbleBase | - | - | Yes | None |
| StumbleBot | - | - | Yes | None |
| StumbleHard | 55 | - | Yes | None |
| StumbleTutorialBot | - | - | Yes | None |
| Swing | 60 | 134 @ 11F3170, 12C @ 11F3330, 11C @ 11F8E20, 130 @ 11F8FB0, 118 @ 120B800 | Yes | None |
| SwingJump | 73 | - | Yes | 3 |
| VaultBot | - | - | Yes | None |
| VaultOver | 9 | - | Yes | None |
| VaultOverBot | - | - | Yes | None |
| Vertigo | 47 | - | Yes | None |
| Walking | 1 | - | Yes | 2, 8, 9, 11, 13, 16, 17, 22, 24, 25 |
| WallClimb | 6 | 130 @ 11F5820, 12C @ 12062C0, 118 @ 12071F0 | Yes | 9, 15 |
| WallClimb180TurnJump | 50 | - | Yes | 3 |
| WallClimbDodgeJump | 49, 51, 52 | - | Yes | 9, 15 |
| WallKick | - | - | Yes | None |
| WallRun | 4, 5, 40 | 130 @ 11F5A10, 12C @ 11F67B0, 118 @ 12073C0 | Yes | 9, 15 |
| WallRunBot | - | 118 @ 120BC00 | Yes | None |
| WallrunDodgeJump | 34 | - | Yes | 9 |
| WallrunJump | 12 | - | Yes | 3, 9, 15 |
| ZipLine | 28 | 118 @ 1209400 | Yes | None |
