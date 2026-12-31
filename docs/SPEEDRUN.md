# Speedrunning and movement timing

Open **Options → UNBOUND** from the main menu or while paused. Set **Group** to **Speedrun** and choose **Game engine**. You can switch live. Presets leave this choice alone. In `unbound.ini`, use `[Rate] EngineRate`.

| `[Rate] EngineRate` | Menu choice | How it works |
|---|---|---|
| `0` | **Every frame** | Default. Runs one real game step per rendered frame with rate-independent movement fixes and `[Rate] StockWindows=1` trick windows. |
| `62` | **Original (62 Hz)** | Reference for speedruns. Advances the world in original 1/62 s (16.13 ms) steps while keeping the renderer's frame limit independent. |

**Exact chapter clock** (`[Rate] ExactClock=1`) corrects rounding in chapter race time and distance. It can change the recorded result. Time trials use the separate level clock. **Original 62** keeps the original chapter clock. See [Chapter race clock](dev/EXACT_CLOCK.md).

**For a reference run, choose Original (62 Hz) and set Mouse smoothing to Automatic.** This follows the game's own setting. Upgrading keeps a saved Off, even if it was the old default. With the same inputs on the same steps, [all 5,622 recorded player steps](dev/EXACT62.md) matched the game on two time trial segments, a side jump sequence and a story segment. Enemy positions and race clocks still differed. The tests did not cover a full race or guarantee when live input reaches a step. Check your category rules before submitting a run.

[Practice](PRACTICE.md) is off in Original 62. In Every frame its displays can remain visible during timed runs. Saving spots, loading them and slow motion require offline story play. The [shorter countdown](COUNTDOWN.md) applies only to offline time trials in Every frame. [Open all races](UNLOCK_TRIALS.md) affects offline selection without changing your profile unlocks.

Engineering details and test setups are in [dev/ENGINE62.md](dev/ENGINE62.md) and [dev/TRICKS.md](dev/TRICKS.md).

## Original 62 steps per second (`EngineRate=62`)

When `EngineRate=62` is active:

- **Simulation:** The world steps in increments of 1/62 s using the game's original movement, AI, physics-rate and animation paths (`StockWindows` rests automatically). If 5 or more steps fall behind during a hitch, a single catch-up call consumes the full elapsed interval (up to the game's 0.4 s clamp after time dilation).
- **Rendering and look:** Frames draw between steps at the limit you set under **Presets and frame rate → Frame rate limit** (`[Rate] Limit`). Free look can preview mouse and stick turns between steps. Smoothing, aim assistance and some moves can limit this preview. With the game's smoothing enabled, synthetic mouse input took 6.55 ms on average to reach a finished picture at 2560×1440 (95th percentile 11.67 ms).
- **Movement latency:** Movement keys take effect on the next 1/62 s step, adding up to one step (16.13 ms) of wait (measured synthetic strafe-to-finished-picture delay: `10.33 ms` average, 95% below `17.64 ms`), and the drawn body position trails the simulation by up to one step.
- **Frame rate:** In Escape `ChaseFlyby` (Frames preset, 2560×1440 HDR, uncapped, Anti-Lag 2 active, seconds 11–59, paired runs), `EngineRate=0` averaged `1114.53` FPS (`606.96` 1% low, `0.897 ms` mean, `3.59 ms` worst) and `EngineRate=62` averaged `1148.50` FPS (`467.63` 1% low, `0.871 ms` mean, `6.12 ms` worst).
- **Known limits:** The mode is experimental. While scripted movement replays on `TT_EdgeA01_p` and `TT_CranesD01_p` matched original 1/62 s movement routines step for step, complete time trials, saved times, ghosts, physical controller runs, Alt-Tab, cutscene skips, lift rides and extended play still need verification. Special PhysX sprites, trail history and untracked or rebuilt particle emitter components advance only on world steps.

To remove the mode and its menu row at startup, set `[Modules] Engine62=0` and restart.

## Tricks at any frame rate (`EngineRate=0`, `StockWindows=1`)

In **Every frame** mode (`EngineRate=0`), the goal is to keep distance, height and timing within 1% of the 62 Hz game. [Tests at 144, 500 and 1000 Hz](dev/FINDINGS.md#movement-at-any-simulation-rate) met that goal for the measured runs, jumps, wall climbs, wall runs, slides, steep roofs, stairs and curbs. Move timers and several other step-counted decisions are handled in `MoveTiming` ([dev/MOVES_AUDIT.md](dev/MOVES_AUDIT.md), offline tests only so far; game results follow). Some tricks [differ by more](#remaining-differences-and-unverified-tricks).

At 30 FPS, a 60° wall hit slowed the player 13% less than at 62 Hz. Long ramps slowed the player 2.4% more. A single step lasts longer than the engine's interval between contacts. The unmodded game behaved the same way at 30 FPS.

Some tricks give you one game step (16.13 ms at 62 Hz) to press a button or change moves. That window shrinks as frame rate rises. Under **Options → UNBOUND → Speedrun**, leave **Trick timing** on to restore the 62 Hz windows for the moves below. It defaults to `[Rate] StockWindows=1`. Set it to `0` or use `[Modules] StockWindows=0` to disable it. Restart after changing it.

- Turning side jumps (`TdMove_DodgeJump` / `LandNormal` remainder acceleration)
- Instant wall boosts (`TdMove_WallrunJump` initial auto-turn impulse over 1/62 s)
- Rolls after a light trigger brush before the real pull (ignoring touches shorter than one 62 Hz tick for the 0.6 s crouch lock while keeping clean presses unchanged)
- Airborne animation exits where root motion or a custom animation briefly sets `Walking` over a drop (`wall kick jump`, `right wall kick`, `double kick`, `side step` or `slide` out of a kick, `weapon switch` after a kick, `roll off a ledge`, `barbed-wire stumble jump`), including during Reaction Time time dilation
- Crouched, sliding or coiling double-use skips on valves (`SeqEvent_TdUsed` repeat window kept across 16.13 ms of real time)

Even with `StockWindows=1`, unlocked frame rates can still alter success odds or collision alignment on multi-step setups. Use **Original (62 Hz)** as your timing reference and check your leaderboard rules before submitting a run.

### Wall kick airborne jump window by frame rate

Measured on `TT_EdgeA01_p` upper platform across 819–858 ms after attack in 1 ms steps across 8 phases (weighted out of 320):

| Frame rate | Successful polls (`StockWindows` off → on) | Mean interval on (ms) | Hits out of 320 (off → on) |
|---|---:|---:|---:|
| 30 Hz | 25 → 25 | 816.67–850.00 | 218 → 218 |
| 62 Hz | 52 → 52 | 830.65–846.77 | 128 → 128 |
| 144 Hz | 121 → 120–121 | 829.86–843.75 | 56 → 111 |
| 500 Hz | 417 → 416–423 | 831.00–847.00 | 16 → 128 |
| 1000 Hz | 834 → 833–848 | 832.50–848.50 | 8 → 128 |

### Trick comparison across 62, 144 and 500 Hz

Measured on Steam PC `1.0.1.0`, `2560×1440`, in fully loaded `TT_EdgeA01_p` (plus `stormdrain_p` for valve use and swing, and `mall_p` for zip line) with `StockWindows=1`. Speeds are in Unreal units per second; side-jump speeds are at `0.2`, `0.5` and `1.0` s:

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
| Damage over a gap | Hit wire, jump as the stumble ends | Backward 368, up 630 | Repaired jump, backward 0 | Repaired jump, backward 0 |
| Bullet | Jump when the hit animation ends | Landed before it ended | Untested, no airborne exit | Untested, no airborne exit |
| Pickup or drop | Switch weapon in a jump and jump again | No extra jump in 9 | Same in 10 | Same in 10 |
| Use glitch | Burst use on a valve while crouching (also right after a slide or coil) | 9/9 skipped | Repaired, 0/9 → 9/9 | Repaired, 0/9 → 9/9 |
| Hop | Run and tap jump again after landing | 559 | Same, 559 | Differs by −1.9%, 548 |
| Climb, turn and jump | Jump head-on at a wall, quick turn and jump | Rise 366 | Same, 366 | Same, 365 |
| Climb and side jump | Strafe, jump out of a climb and catch a wall run | Rise 250 | Differs by +2.1% | Differs by +3.3% |
| Infinite climb | Alternate wall climb, side jump, wall run and turn | No full loop verified | Untested | Untested |
| Springboard | Jump from a low step onto a higher one | 20 attempts missed the second step | Untested | Untested |
| Swing turn | Quick turn as the swing starts | Turns 3/3 in 1.33 s | 3/3 in 1.31 s | 3/3 in 1.29 s |
| Vault with turn | Turn near the far edge of a vault | Exit 522, rise 45 | Same, 522 and 45 | Same, 525 and 45 |
| Coil | Crouch during a running jump | Rise 150 | Rise 152 | Rise 151 |
| Roll | Crouch just before landing | 419–613 ms | 417–604 ms | 414–612 ms |
| Fall kick | Drop straight down, attack before impact | Last tap 871 ms | 868 ms | 870 ms |
| Zip line | Crouch to let go | 3/3, exit 533 | 3/3, +1.4% | 3/3, +1.6% |
| Pipe | Let go of forward, turn and jump from a pipe | 3/3, rise 150 | 3/3, rise 151 | 3/3, rise 152 |
| Door | Run or jump and attack a door | Hit at 628, blocked | Hit at 626, blocked | Hit at 612, blocked |
| Beamer | Gain speed during an unusually long frame | No forced stalls | No forced stalls | No forced stalls |

### Remaining differences and unverified tricks

Measured again for 0.9.0 in **Every frame** mode, six to twelve scripted tries per rate. These still differ from 62 Hz by more than 1%. In **Original (62 Hz)** mode they behave like the original.

| Move | 62 Hz | 144 Hz | 500 Hz |
|---|---:|---:|---:|
| Forward hop, second jump | 558 | 559 | 548 |
| Second wall boost | 936 | 926 | 921 |
| Third wall boost, 890 ms apart | 766, 8/12 | 773, 12/12 | 746, 12/12 |
| Third wall boost, 740 ms apart | 8/12 | 6/12 | 0/12 |
| Barbed-wire stumble jump, backward speed (one run-up, see below) | 368 | 280 | 262 |
| Climb and side jump, height gained | 250 | 256 | 259 |
| Crouch off a zip line, exit speed | 533 | 540 | 541 |
| Jump window after a weapon switch | 16.1 ms | 13.9 ms | 16.0 ms |

- **Barbed wire:** the original has no fixed value here. Starts two units (2 cm) apart gave 415 or 312 at 62 Hz, faster ones 276 or nothing, slower ones nothing. At 144 to 1000 Hz most of ten run-ups gave 215 to 330.
- **Works:** the springboard reached the same height at 62, 144 and 500 Hz, 6/6 each.
- **Unverified:** pole kick, bullet-hit airborne exit, weapon pickup/drop over a long drop, infinite climb loop, door barge opening, stall-induced beamers, a physical scroll wheel (scripted wheel jumps work), lift rides and longer unobstructed slides.
