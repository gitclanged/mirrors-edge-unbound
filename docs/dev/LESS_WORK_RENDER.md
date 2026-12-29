# LessRenderWork

[Implementation](../../src/render/less_work.cpp) and [offline tests](../../tests/less_render_work_test.cpp) for 1.0.1.0 x86.
The renderer still processes each frame and all its views. No changes to input, presentation, waiting or thread assignment.
The largest correction to the original estimates is that the engine **forces a query after a skipped one**.

## Switches and checks

Each switch is in `[Render]` and takes effect on restart. Set `[Modules] LessRenderWork=0` to return all three paths to stock.
The startup line reports actual installs. In `unbound.log`, look for cumulative totals after 1,000 game ticks and every 10,000 ticks thereafter.

| Switch | Default | What to look for |
| --- | --- | --- |
| `VisibleRequeryRate` | 1 | Main renders and scaled visibility checks increase above 62 FPS. A steady slow run can have zero scaled checks. |
| `ReuseParticleDeclarations` | 1 | Both stock calls and reuse should appear with instanced mesh particles in several passes. The stock count includes initialization. |
| `LazyActorVisibility` | 1 | Compact views should increase. After `requested 1` the stock count should grow and the compact count stop. |

For an A/B run set `UNBOUND_Render_<switch>=0` or `1`. Compare identical runs of the Escape_p flyby, 11 to 20 s, at the same resolution, renderer, effects and priority.
Record average FPS, 1% low, frame times and [mouse-to-finished-picture delay](INPUT_DELAY.md). Also try a lighter graphics load.
Counted in the flyby: 22 chances scaled, 9 declarations reused and 8 rebuilt per frame, every frame on the compact actor path. About 3 us per frame, no visible
difference in FPS (numbers in LESS_WORK_GAME.md).

## 13. Chance of retesting a visible object

At `CE8122` the main render command passes the renderer in ECX to `CE6C80` (plain RET). Sample the monotonic performance counter there, even if no object
qualifies. Use the interval between main renders. The renderer's scene pointer, view state, time direction and pause transitions identify discontinuities.
On the first frame, a scene or state change, clock reversal, a pause transition, an invalid interval or a gap of at least one stock tick, use the stock chance.
Equal float timestamps are fine. Only the current single main view can use the scale. Captures and multi-view renders retain the engine decision.

`103B590` takes ECX and three stack arguments, RET 0Ch. At `103B822` a hidden primitive branches to `103B8A0` and the grouped query on every eligible frame.
At `103B83C`, missing confirmation goes straight to the individual query. Only after those tests does `41C0C0` advance the stream and return a fraction in ST(0).
Replace the threshold load at `103B850`. EBX identifies the view and EDX holds the engine. Multiply its live `+364` value by `min(dt / (1/62), 1)` on the x87 stack.
The game compares and pops both values itself. Neither the generator nor its seed nor the query result handler in `waits.cpp` is replaced.

**Why the savings are smaller than a factor of ten.** `1039D90` clears the old query at `1039DE2`. After a skip, the no-query branch at `103B713` can
consider an object probably visible, but EBP stays zero. Even that object must be asked again. This path also affects which timestamps pass `103ACA0`.
Suppressing it would leave component, owner and light timestamps stale. For an always-visible eligible object with prompt answers, each confirmed result
costs one frame with probability p and two otherwise. The expected query fraction is `1 / (2 - p)`. The change from p = 0.125 to 0.0125 at 620 Hz
predicts **5.66% fewer** such requests. The number of device calls also depends on batching, the scene and late answers.

Check quick turns around walls, doors opening, pause/resume, restart and level travel. Newly covered geometry can be drawn for an extra frame.
Hidden objects still take the original route. Check with `NeverWaitForVisibility` both ways.

## 3. Instanced particle declarations

Both `D9CAF4` and `D9E621` call `D95E50` with emitter in ECX and count on the stack, RET 4. The factory constructed at `D9B0BB` has vtable
`1C67DAC`. Its initializer is **109D5A0**, distinct from the ordinary local mesh factory. The small replacement at `D95FC9` passes EAX (factory) in ECX
and ESI (incoming data) in EDX. ESI and EDI are restored by the surrounding routine. The instance buffer and factory initialization calls stay in place.

Compare against the factory itself before the copy. The 112 bytes include eight 12-byte stream components. Ignore only the instance count and the unused
fourth byte of each packed format. `B348B0` reads the pointer, three individual bytes and instancing word. `109D5A0` passes three true variant flags to
`B34990` (RET 14h), which requests four declarations. `18B5D90` reads the first five fields of each element for the D3D9 key. Instance count belongs to
the draw. Always copy the incoming layout and, on reuse, the same four header words as `B34990`. The draw at `B34252` sees the new count at `+1BC`
and fetches the current buffer handle through its stream. No emitter or buffer address is cached by this module.

The full path at `B802B0` (ECX, plain RET or tail call) stays for other factories or backends, an unavailable RHI, an unregistered resource, incomplete
handles, unexpected stream counts or a changed layout. A device Reset at `18AF221` is bracketed by slots +8 and +4, both empty for this factory.
Full teardown at `18AEA70` also invokes +10h. `B347F0` clears the handles and stream counts even if the registration bit remains set.
Recreation at `18AF910` invokes +0Ch to rebuild from the resident layout. There is no second cache to invalidate.

Check shards from multiple emitters, shadows, fading and resting pieces, Alt-Tab and resolution changes.
[Debris](../../src/phys/debris.cpp) supplies moving plus resting counts and 48-byte transforms. The upload, buffer selection, locks, draws and resource lifetime
are unchanged. Four RHI declaration lookups disappear per reuse. The D3D9 backend already caches keys, so this need not save four device creations.

## 7. Actor visibility at render finish

Hook `CE67A0` (ECX, plain RET) so the effects hook at `CE763F` still runs. Keep stock for multiple or zero views, the additional set when view state +8 is positive,
inconsistent mask lengths, allocation failure, or any previous visibility request. The common path walks the intersection of scene +E30 and view +26C in
increasing index order, including inline bit arrays and the partial last word. The original dual iterator at `CDC180` is unchanged elsewhere.

The order matters. For each live visible entry, update primitive +A8 if the previous +A4 is strictly older than `(world - delta) - 1e-5f`, then always
write +A4. If a view state exists, call `103ACA0` with the component and real time (ECX, RET 8). A nonzero result skips the remaining writes.
Otherwise write component +1B0, owner +A8 if present, and light environment +5C if present. Shared owners still get every write.

The two direct calls to `B37930` are at `AEDE54` and `B94AFA`. The only script use found was in TdMPHUD. Native code can ask as well.
The hook on `BBFF20` permanently requests the original finish routine even if no list exists yet. To answer the first read exactly, publish a flat snapshot
of the actor pointers through the engine's setter `BBFFA0`. Duplicates cost a pointer each. Owner addresses are only compared, never dereferenced by a reader.
The snapshot reserves one pointer per scene slot. A view without a history needs no snapshot.

Both setter and getter take ECX and one argument, RET 4. They use the same critical section. The render thread finishes the array before publishing,
the getter calls virtual +4 under the lock and the setter deletes the previous object via slot 0 under the lock. The history destructor at `BBEC70`
also uses slot 0 with deletion flag 1. A read during a walk can see the previous complete snapshot or the newly published one. The atomic request flag
selects stock from the next walk onward, across levels. No new lock or wait is introduced. The render thread writes the other counters and the game
thread samples them atomically for logging. The original timestamp fields keep their original writer.

Check characters entering and leaving view, animation and lighting after long occlusion, plus any HUD or mod using actor visibility.
If the stock count alone increases, check the request flag and view-state conditions before crediting this optimization.

## 5. Light relinking stays stock

The scene constructor at `BCF575` sets vtable `1C358B0`. Slot +5C at `BC23CF` calls **BC4050** with the scene, primitive and zero (RET 8).
It maintains motion-blur history. On insertion it records the old proxy matrix at +20h in an 80-byte scene record and updates the component's
`MotionBlurInfoIndex` at +B0. `BBFBB0` refreshes the compact primitive, including flags and channels. Neither proves that light membership is stable.

`101EEE0` tears down interactions, and `101EB10` also registers static meshes before testing lights. `103DD70` rejects strictly disjoint spheres,
then checks channels and invokes a virtual bounds test. Even a tiny move across tangency can change the result. `101D44B` updates a light counter
and `101D452` through `101D4A7` insert interactions at list heads. Skipping that work can change order even with the same membership.
No proof of equivalent shadows, light limits or draw order. No patch or estimated saving for this item.

## Measured offline

MSVC x86 /O2 /arch:SSE2, median of seven interleaved rounds. The test reads fingerprinted ranges from the backup program into private memory.
The numbers include the fixtures and exclude game startup, GPU execution and installed detour overhead.

| Work per call | Stock ns | Changed ns |
| --- | ---: | ---: |
| Eligible comparison at 620 Hz, including the original RNG and branch harness | 5.36 | 4.16 |
| Mesh setup with changing count, stand-in declaration and reference callbacks | 160.60 | 44.56 |
| Finish one 1,024-slot view with mixed masks, indexed membership stub and simulated occlusion | 2,667.58 | 1,435.29 |

The first row includes different branch frequencies. It omits the per-render clock read. The other two omit the driver's declaration cache and the real
actor hash map respectively. These times cannot establish a frame-rate gain.

* One complete random cycle per rate (8,388,608 eligible decisions) gave 1,048,576 passes at 30 and 62 Hz, 451,471 at 144, 104,858 at 620,
  65,012 at 1,000 and 16,384 at 3,968. With forced retries modeled at 620 Hz, requests fell from 4,474,190 to 4,220,669.
* The two-emitter test ran the original layout setup, update, release, stream and declaration construction, and draw binding. It checked every byte
  of the comparison mask, changing buffers, strides, UV format, vertex count, missing handles, disabled RHI and rebuild after release.
* 176 view cases compared timestamps, history call order and actor answers with the original loop. Tests used the actual getter, setter and Windows
  critical section and checked permanent fallback, including a read before publication. Live concurrent play and graphics device resets remain untested.
