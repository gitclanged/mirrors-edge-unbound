# Less work on the game thread

[LessGameWork](../../src/core/less_work.cpp) keeps the game and effects clocks, render submissions and script dispatch order. Each hook runs on its caller's thread. No worker, wait, cache of engine objects, GPU call change or frame limit. The proxy checks the affected code ranges, then checks the original bytes, call target or vtable entry before installing each hook independently.

## Switches and measurements

All six keys are in `[FastTick]`, default **1**, restart required. Set one to 0 or use `UNBOUND_FastTick_<key>=0`. `UNBOUND_Modules_LessGameWork=0` disables the entire module independently of FastTick. The first log line gives each installation result. After 1,000 frames, the next 10,000 and then every 100,000, two lines report counts since the previous report. Counters and index hints are thread-local. Only the game thread's counts are printed. A zero denominator means the path wasn't exercised.

Measured offline on the 7950X3D, MSVC x86 /O2 /arch:SSE2. [The test](../../tests/less_game_work_test.cpp) reads fingerprinted ranges of the backup EXE, relocates calls and constants in private memory and makes the pages executable and read-only. Each timing is the median of seven interleaved rounds with QueryPerformanceCounter, in ns per operation including the harness and replacement counters. Lighting and bounds use patched copies of the actual enclosing routines. Other comparisons call the routines directly, without installation jumps. The mesh test supplies synthetic caller frames. The machine was in use.

| Setting and workload | Stock ns | With hook ns | What to check in the log |
|---|---:|---:|---|
| LightBlend, two sets of 27 coefficients | 173.0 | 15.3 | light blends |
| EmitterRegistration, lists of 4 / 64 / 128, repeated members | 3.0 / 10.2 / 19.9 | 2.3 / 2.4 / 2.4 | already present / attempts |
| EmitterBoxMerge, groups of eight boxes | 5.0 | 2.5 | boxes merged |
| FastFindFunction, first class / sixth class / miss | 3.5 / 13.4 / 21.1 | 3.2 / 6.6 / 8.2 | lookups and misses |
| CleanComponents, four clean / real callback on last | 15.9 / 23.8 | 3.6 / 28.4 | clean actors / visits |
| FastBoundsTransform, finite box | 31.5 | 12.1 | fast bounds / visits |

These are synthetic workloads. For a rough estimate, multiply the ns difference by the measured calls per frame for that case and divide by 1,000 for µs. For example, 20 blends would save about 3 µs. At 619 FPS the sampled 0.5% in B674F0 amounts to about 8 µs per frame, so roughly 5 µs could be saved if all boxes resembled the timed ones. Misses and callbacks can erase a gain. The profiler's inclusive percentages overlap, and the newer flyby is GPU limited. Counted in the flyby, per frame: 90 light blends, 100 registrations (96 % already present), 280 box merges, 300 function lookups, 600 of 750 actors clean,
81 boxes. With the times above that is about 25 us of processor time per frame. Live: 621/376 and 614/363 (average/1 % low) with both LessWork modules, 630/388 and
611/361 without: no difference while the graphics card is the limit.
With light graphics (ambient shading, edge smoothing, quality and HDR off, 3 runs each) all savings of this round together, with cloth, visibility, draw lists and
held keys: 742/405 instead of 719/379.

## 1. Character lights

FF5F81 calls FF5B40 with state in ECX and one float, RET 4. The reset at state+2D4 takes FF5AF0. The normal dynamic path recomputes bounds, updates static lighting conditionally at FF5EEC, and calls FF58E0 and FF29D0 even when it skips FF4690 at FF5F47. The `light_env` timer in the slow-frame harness wraps **FF4B60 only**. Its small result says little about the per-tick blend. The newer sample has 0.6% self in FF1630, also used at FF503F and FF52D1.

Only the blend changes. FF29D0 takes ECX and two floats, RET 8. At FF2A6C the engine has already calculated both weights, including the x87 subtraction. EBX holds the state. Dropping three cdecl arguments exposes the weights at ESP+0C and +10. The two adjacent arrays at +4C and +B8 use targets +1FC and +268. SSE2 replaces four FF1630 multiplies, two FF18A0 additions and the temporary copies. Each product rounds separately. Explicit operand order preserves even the NaN payload when both terms are NaNs. FF2AFE restores the nonvolatile registers. 131,072 comparisons matched the full state with finite and exceptional coefficients.

**Keep the original submission rate.** FF4690 first detaches the pool at FF46C8. The default point, shadow and spherical harmonic paths can all be enabled. FF3E50 can change the residual coefficients and uses the owning actor's center and radius, channels, shadow settings and transform. The final SH copy at FF4768 alone cannot describe all submissions. C17E10 clears dirty bits and calls virtual transform, eligibility and attach methods. EDAAB0 also calls into the scene on detach. Comparing the incoming sums or the SH light alone cannot prove these operations redundant. A lower frequency can miss a light change or give a different blend, since FF29D0 uses the remaining time to a changing target. Full-rate evaluation preserves new, entering, teleported and channel-changing characters without a visibility heuristic or steps through light.

## 6. Particle emitters

The current self samples at 10949F0, D5CB90, FC2060 and 7DCB10 are 1.2%, 0.6%, 0.6% and 0.5%. These ranges include other emitters and callers. They cannot be attributed entirely to zero-step PhysX meshes.

* **Registration.** At 10AE833 ECX is the type, the stack holds the source and emitter, and FC2240 returns with RET 8. If type+6C exists, its only operation is FC2060 (RET 4) on the list at render+8. EAX holds the found or appended index and is overwritten at 10AE838. An index hint saves the scan only if the current length permits it and the current slot contains this emitter. No stale address is followed. Creation, removal, reordered lists and misses stay valid even if two emitters share a hint. 131,072 list operations matched, including clears and swap removals. Test lists were preallocated. Allocation remains in the engine.
* **Temporary box: left out after review.** It saved 9 ns per emitter and frame by reading the stack frames of three callers. Not worth the risk.
* **Union.** Only D5CF33 redirects 7DCB10, ECX accumulator, one input pointer, RET 4, EAX accumulator. The two boxes occupy separate locals. SSE2 compares preserve the old lane on ties and take the incoming one on unordered comparisons. An invalid accumulator copies all 28 bytes of a valid input. 1,048,576 full-box comparisons matched, including signed zeros, invalid boxes, padding and NaNs.

The entry at 10AE7F0 already belongs to [debris.cpp](../../src/phys/debris.cpp). Its post-tick keeper and laid-piece bounds extension still run. The update at 10D1BBA, sprite updates, dirty notifications and intermediate drawing remain unchanged. No PhysX steps, spawns or graphics calls are suppressed. Any mismatch in the checked functions disables it, and other callers use the original.

## 12. Finding script functions

80F720 accounts for 0.9% self in the newer profile and also serves non-script callers. Only 1109010 is replaced. ECX is the object, with name index, name number and global flag on the stack, RET 0Ch and EAX result. State frame +18 leads to the state node at frame+1C unless global. The class at object+34 is searched next. Both follow +3C. The map at node+A8 has heads +34 and bucket count +38. Index alone picks the bucket. Both name words must match. Each 20-byte entry has the function at +8 and next index at +0C. The first matching null value ends that map's search. Missing names still return null.

The faster walk inlines 80F720 (RET 8) and consumes the live entry directly. **No cross-call function cache.** A world change cannot identify a same-world package unload. A GC start hook alone cannot cover entries repopulated before incremental destruction finishes, and a class or state can be relinked at the same address. Complete invalidation for a persistent cache could not be proved. All lookup state expires at return. The only source of a result is the engine's current map, with exactly the engine's existing ownership requirements. Neither hits nor misses can survive an unload in this module.

ScriptVM's CallFunction and ProcessInternal hooks and script.cpp's 114AB09 redirection and function +AC replacement stay intact. The lookup returns the function object, never a saved handler. 1,048,576 randomized lookups matched, plus targeted duplicate keys, null values, removal, reinsertion, state overrides and a changed +AC. No real package was loaded or unloaded.

## 14. Clean components

C168F0 can tail-call actor slot +2F4. C182B0 takes ECX and a collision-only argument, RET 4. It calls slot +190 before checking the list. The specific B5F1F0 implementation takes an output pointer, RET 4, and writes only its stack and that output, which is a temporary here. Its 0.6% self time includes unrelated calls.

The shortcut requires a full update, that exact matrix implementation and an entirely idle component list. For each non-null entry, +50 masked by 0Dh must equal 1 and slot +130 must be the single RET at 471990. No path then reads the matrix, writes game state or calls a nonempty function. The original loop's EAX is retained. At the first exception the **entire** original runs before inspecting any further components. Otherwise a callback could change the list, actor or next transform before a deferred matrix was computed.

131,072 comparisons matched with the stock update and matrix, a synthetic trig table and recording attachment/transform callbacks. 12,042 cases used the shortcut. The tests include null entries, collision-only, overridden methods and callbacks that change the next component and move the actor. The clean fraction in play is unknown. If the log shows few clean actors, measure with this switch off.

## 15. Bounds that decide visibility

B674F0 takes ECX source, output and matrix on the stack, RET 8, EAX output. Only the loop at B675F2 changes. EAX, ECX and EDX are restored, and on fallback XMM6 is zero. B6780C returns to this same site for the second X sign. EDI then bypasses the shortcut. The center, row lengths and x87 square root and radius multiply remain original, including on CPUs configured for extended precision.

For each axis, let X, Y and Z be the three separately rounded row products with signed extents. The absolute products attain the maximum at one of the eight corners because signs are independently selectable. Round-to-nearest is symmetric and monotonic, so no other sign choice can beat that sum **with the same grouping**. Lanes X and Z group the X and Y products first. Lane Y groups Z and Y first. The translation times zero is retained. For output overlap, other rounding modes, unmasked SIMD exceptions, or a result outside positive normal finite floats, the original loop runs. This also preserves the old alias behavior where the output extents have already been cleared before the loop.

4,194,304 comparisons of the complete output plus sentinel and returned pointer were bit-identical. 2,711,274 used the shortcut. Tests include negative and zero extents, zero scale, extreme magnitudes, subnormals, signed zeros, infinities, NaN payloads, in-place output, FTZ/DAZ and two x87 precision settings. The test substitutes the same six-byte relocated instruction as the fallback trampoline. No tolerance or inflation was needed.

## Runner-up 1. Streaming volumes

Keep the existing positive-delay handling in [loading.cpp](../../src/rate/loading.cpp). Its hook already owns B5B110 (ECX world, position pointer, RET 4). With no delay, B5B30A can obtain a fresh viewpoint. The map lookup at B5B445 already reuses each tested volume within the pass, calling F03FE0 only on a miss. B5B62A checks world time against the unload interval. Flag changes can lead directly to a script notification at B5B746–B5B750. B8BB10 has its own cooldown. A 62 Hz check could miss a brief crossing or delay a load even on ordinary continuous movement. Neither routine appeared among the top game-thread self times. No new setting or savings claimed.

## Before enabling in a release

Run paired Escape_p flybys over the same 11–20 s interval with the module off and on. Record average FPS, 1% low, frame times, game CPU time and [input delay](INPUT_DELAY.md). Use counters to confirm coverage. Repeat at stock and high rates with effects enabled. Check characters entering view, teleports, channel changes and moving shadows, glass gliding and fading between steps, resting pieces, spawn suppression and emitter recycling. Exercise state changes, timers, missing functions, script hooks, checkpoint reload and streamed level teardown. Check reattachment, collision, animated meshes and culling at the screen edge. Include a CPU-limited run and a four-core or Intel system. These live checks remain outstanding.
