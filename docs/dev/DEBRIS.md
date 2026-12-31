# Debris Persistence, Soft Fade, and Resting Fast Path

## 1. Settings (`unbound.ini`)

```ini
[Physics]
EffectsOffGameThread = 1 ; compute glass, particles and cloth beside the game thread (`unbound.ini` only, restart required)
EffectsRate    = 62    ; effects steps per second (`0` = every frame, live on the UNBOUND page)
DebrisLies     = 60    ; seconds a piece stays once it lies still (live on the UNBOUND page for newly resting pieces)
DebrisFade     = 3     ; seconds it then takes to shrink away (0 = off). Pieces still flying take one second
DebrisLifetime = 4     ; how many times longer a piece may fly and slide (1 = original)
DebrisMax      = 4000  ; most lying pieces, and separately most flying ones, before some shrink away, those nobody sees first (0 = no limit, unbound.ini only; live on the UNBOUND page)
SmoothDebris   = 1     ; pieces glide between two effects steps
SmoothChunks   = 1     ; big loose chunks move on in frames in which the physics makes no step
DebrisRests    = 1     ; pieces that lie still leave PhysX (default 1, not listed in unbound.ini)
DebrisWind     = 1     ; wind can wake lying pieces (default 1, not listed in unbound.ini, restart required)
```

Defaults are shown above. `EffectsRate`, `DebrisLies` and `DebrisMax` switch live on the UNBOUND page; the other `[Physics]` keys are in `unbound.ini` only and apply after a restart.

### Why there is a limit
- A single shattered window pane spawns ~50–150 shards; a glass-heavy corridor or atrium fight breaks 10–25 panes (~1,000–2,500 shards).
- When `DebrisMax` is exceeded, excess pieces are never hard-deleted: the pieces nobody sees first, then the smallest in the picture, are moved into a smooth `DebrisFade`-second shrink.

---

## 2. Every Way a Debris Piece Can Disappear (Stock Engine Audit)

All addresses are in `MirrorsEdge.exe` 1.0.1.0 (image base `0x400000`).

| # | Mechanism | Addresses & Offsets | Pops when flying / lying? | Stock fade? | What `src/phys/debris.cpp` does |
|---|---|---|---|---|---|
| D1 | **PhysX DeathRow expiry** (`RelativeTime > 1.0`) | `0x10D0780` (mesh) / `0x10D6410` (sprite) advance `RelativeTime` (`+0x0C`) by `OneOverMaxLifetime` (`+0x08`) × `dt`; `0x10AD6E0` pops top of `DeathRow` (`+0x14`) and calls `RemoveParticle` (`0x10AD250` / `0x10D63A0`) | **Yes — hard pop** in both flying and lying states | `RelativeFadeoutTime` (`TypeData + 0x7C` / `+0x64`) defaults to `0.0`. Mesh particles have no alpha; only optional `ParticleModuleSizeMultiplyLife` (`0x10CFEE0`) shrinks size if authored | Stretches `OneOverMaxLifetime /= DebrisLifetime`; remaps curves via `CurveTime`; multiplies rendered scale by smoothstep `FadeScale` over final `DebrisFade` seconds |
| D2 | **Non-PhysX particle expiry** (`FParticleEmitterInstance::KillParticles`) | `0x1095460` advances `FBaseParticle::RelativeTime` (`+0x0C`); `0x1092200` (mesh) / `0x1092490` (sprite) swap-removes when `> 1.0` | **Yes — hard pop** unless a curve reaches 0 at `1.0` | Only if asset authors a `SizeMultiplyLife` / `ColorOverLife` fade | Stretches `OneOverMaxLifetime` in `ParticleModuleLifetime::Spawn` (`0xD70340`) for CPU-colliding mesh debris; remaps curves in `0x1095460` and applies `FadeScale` to `FBaseParticle::Size` (`+0x50..+0x58`) in `0x10955F0` |
| D3 | **PhysX per-system buffer cap & priority mode** (`UPhysXParticleSystem::MaxParticles`, `ParticleReserve`) | `0xE86F20` allocates buffers sized by `MaxParticles` (`+0x3C`, must be `< 65535`); `0xE86690` sets `NX_FF_PRIORITY_MODE` (`0x20`) if `ParticleReserve` (`+0x88`) > 0; `0xE85D70` adds particles; `0xE84610` removes PhysX-deleted IDs | **Yes**: `ParticleReserve == 0` silently drops new shards; `ParticleReserve > 0` hard-pops oldest shards via `DeletionIDs` | None | Raises debris `UPhysXParticleSystem::MaxParticles` to at least `DebrisMax + 1024` in `0xE86F20` hook (up to `32767`, the same value however often the system is made again) so `DebrisMax` soft-fade triggers before PhysX overflows |
| D4 | **PhysX packet culling** (`PacketsPerPhysXParticleSystemMax`) | `0xE84930` calls `0xE834B0` every PhysX step (even when `bDisableLod = true`!); sorts packets by behind-camera + farthest (`0xE81CF0`), then sparsest (`0xE81CA0`), hard-deletes all particles in excess packets, and shrinks `DistanceLimitSq` (`+0x50`) | **Yes — hard pop** of entire spatial packets of lying/flying shards, and suppresses new distant spawns in `0x10AE610`/`0x10AF680` | None | Raises `WorldInfo.VerticalProperties.Emitters.PacketsPerPhysXParticleSystemMax` (`+0xE00`) to `900` (engine cap in `0xF8F000`) when `DebrisLifetime > 1` (does not overlap `src/phys/rate.cpp` at `0xE834C5`/`0xE835CA`) |
| D5 | **PhysX Vertical LOD: Spawn LOD & FIFO LOD** | `0xF8F990` -> `0xF8F000` reads `WorldInfo+0xDF4` (`bDisableLod` default `true`, `ParticlesLodMax` `+0xDFC` default `15000`, `EmitterVertical->ParticlePercentage` `+0xDF0->+0x3C`); `0xF8F560` reduces spawn count & shortens lifetime (`0x10ADEA0`); `0xF8F390` -> `0xE85C80` -> `0xE831F0` (behind-camera hard kill `0x10AD410`) + `0xE85B80` -> `0x10AD7E0` (immediate FIFO hard kill) + `0x10AD2D0` (fade budget) | **Yes**: `0x10AD7E0` and `0x10AD410` hard-pop immediately; `0x10AD2D0` jumps `RelativeTime` to `1 - RelativeFadeoutTime` (which is `1.0` by default = instant pop) | Only when `RelativeFadeoutTime > 0` and steady-state `0x10AD2D0` keeps up | Ensures `WorldInfo.ParticlesLodMax >= max(DebrisMax * 2, 15000)` (up to `20000`) so our soft-fading `DebrisMax` cap acts first without cutting spawn counts or hard-popping (does not overlap `src/phys/rate.cpp` at `0x10AD2D7`) |
| D6 | **Emitter pool hard recycling** (`TdEmitterPool::MaxActiveEffects = 20`) | `UEmitterPool::GetPooledComponent` (`0xEF4710`); when `ActiveComponents.Num() >= MaxActiveEffects` (`+0x1DC`), forcibly calls `DeactivateSystem` (`0xD56480`), detaches (`0x1023950`), and resets (`0xD5D6B0`) `ActiveComponents[0]`, destroying its emitter instances (`0x10AE290`/`0x10AF050`/`0xFC1F50`) | **Yes — hard pop** of all particles in the oldest pooled emitter (and shared `RenderInstance` if last reference) | None | Scales `MyEmitterPool->MaxActiveEffects` (`WorldInfo + 0xD90 -> +0x1DC`) by `ceil(DebrisLifetime)` (minimum `64`, cap `256`) |
| D7 | **Max draw count clipping** (`ParticleModuleRequired::MaxDrawCount`) | `0x10D02E0` / `0x1096820` / `0x1096D20` check `bUseMaxDrawCount` (`+0x5C` bit `0x200`) and pass `MaxDrawCount` (`+0xA8`) to dynamic data | **Yes — visual pop** (clips oldest/newest drawn shards without deleting them) | None | Raises `MaxDrawCount` to at least `DebrisMax + 1024` on classified debris emitters when `bUseMaxDrawCount` is enabled |
| D8 | **Component deactivation / offscreen freeze** (`SecondsBeforeInactive`, `HasCompleted`, `bKillOnDeactivate`) | `ParticleSystemComponent::Tick` (`0xD5CB90`) sets `bForcedInActive` (`+0x1E4` bit `0x4000`) when offscreen longer than `SecondsBeforeInactive` (`+0x214` / Template `+0xA8`); `HasCompleted` (`0xD56520` -> `0x10921A0`) waits until `ActiveParticles < 1`; `DeactivateSystem` (`0xD56480`) kills only if `bKillOnDeactivate` | Offscreen pauses CPU emitters without popping; `bKillOnDeactivate` pops on explicit deactivation | None | `FParticleMeshPhysXEmitterInstance::Tick` (`0x10AE7F0`) syncs `ActiveParticles` from `RenderInstance->NumRenderParticles`, so `HasCompleted` naturally waits for all stretched shards to finish fading |
| D9 | **Collision completion kill** (`ParticleModuleCollision` / `TdParticleModuleCollision`) | `0xF6AFC0` decrements `MaxCollisions` per bounce; at `<= 0`, `CollisionCompletionOption` (`+0xA8`) `0` (`EPCC_Kill`) immediately deletes the particle; `1..5` freeze/halt it. `TdParticleModuleCollision::vf168` (`0x12CA640`) plays impact audio (`ECPT_GlasShatterSmall/Medium/Large`, bullet shells) | **Yes** if `EPCC_Kill` is set; lying debris typically uses freeze/halt | None | Left unpatched so bounce physics and all `TdParticleModuleCollision` glass/shell impact sounds stay 100% stock |
| D10 | **Rigid-body fractured chunks** (`FracturedStaticMeshPart`) | `FracturedStaticMeshPart.uc` sets `LifeSpan = 15.0` (`Actor + 0xA0`); `FracturedStaticMeshActor::SpawnPartMulti` (`0xBB8420`) spawns chunks; `AActor::Tick` destroys them at `LifeSpan <= 0` | **Yes — hard pop** at `LifeSpan == 0` | None | Hooks `0xBB8420` to stretch `LifeSpan` by `DebrisLifetime` and tracks chunks (GC-validated via `GObjects`) to smoothly shrink `DrawScale` (`0xB8E6A0`) over the last `DebrisFade` seconds |
| D11 | **Kill volumes** (`ParticleModuleKillBox` `0xD6FB60`, `ParticleModuleKillHeight` `0xD6FFB0`) | Deletes non-PhysX particles leaving a box or falling below a height plane | Hard delete (intentional out-of-bounds cleanup) | None | Left stock |
| D12 | **Global resize cap** (`GEngine->MaxParticleResize`) | `FParticleEmitterInstance::Resize` (`0x1091F40`) checks `GEngine + 0x370` | Prevents new spawns if nonzero | None | Stock `TdEngine.ini` sets `MaxParticleResize = 0` (unlimited); no patch needed |

---

## 3. Debris Classification (How Physics Debris Is Separated From Other Effects)

1. **PhysX Mesh emitters (`ParticleModuleTypeDataMeshPhysX`, vtable `0x1CA88C8`)**:
   - Must have a 3D `StaticMesh` (`+0x54 != nullptr`).
   - `PhysXParSys->SimulationMethod` (`+0x6C`) `== 1` (`ESM_NO_PARTICLE_INTERACTION` — excludes SPH liquids like water/blood).
   - `bStaticCollision` (`+0x54` bit `0x4`) `== true` and `bDisableGravity` (`+0x54` bit `0x2`) `== false`.
   - `StaticMesh` and `EmitterName` must not contain excluded tokens (`smoke`, `steam`, `mist`, `fog`, `dust`, `muzzle`, `flash`, `spark`, `ember`, `fire`, `flame`, `blood`, `water`, `splash`, `rain`, `drop`, `flare`, `tracer`, `glow`, `beam`, `hud`, `checkpoint`, etc.).
   - Covers glass shards, wood splinters, plaster/concrete/brick chunks, paper sheets, cloth bits, ceramic tiles.
2. **PhysX Sprite emitters (`ParticleModuleTypeDataPhysX`, vtable `0x1CA8748`)**:
   - Stricter because PhysX sprites are also used for smoke, dust, steam, sparks, blood, and water.
   - Must satisfy `SimulationMethod == 1`, `bStaticCollision == true`, `bDisableGravity == false`, `ExternalAcceleration.Z <= 0`, pass the excluded-token denylist, **and** explicitly match a solid-debris token (`glass`, `glas`, `shard`, `debris`, `splinter`, `wood`, `plaster`, `paper`, `cloth`, `fabric`, `brick`, `concrete`, `tile`, `ceramic`, `chunk`, `chip`, `rubble`, `shatter`, `shell`, `casing`, `cardboard`, etc.) in `EmitterName` or `Material` name.
3. **Non-PhysX CPU Mesh emitters (`ParticleModuleTypeDataMesh`, vtable `0x1C631B0`)**:
   - Must have a `StaticMesh`, pass the denylist, and have either `TdParticleModuleCollision` (vtable `0x1D2B7C0`: non-PhysX glass shatter & bullet shells) or `ParticleModuleCollision` (vtable `0x1C9F5D8`) with `CollisionCompletionOption != EPCC_Kill`.
4. **Fractured mesh chunks (`FracturedStaticMeshPart`)**:
   - Spawned exclusively by `FracturedStaticMeshActor::SpawnPartMulti` (`0xBB8420`).

---

## 4. Curve Remapping, Smooth Shrink, and Cap Eviction

- **Curve-preserving lifetime stretch** (`CurveTime`):
  - For stretched lifetime $L = L_0 \cdot M$ ($M \ge 1$) and plateau point $\tau_{\text{hold}} \in [0.125, 0.90]$ (default `0.75`, or auto-detected via `DetectCurvePlateau` from `SizeMultiplyLife` right before any stock end-shrink drop):
    - Start $[0, \tau_{\text{hold}} L_0]$: $\tau = t / L_0$ (exact 1:1 stock speed).
    - Extended linger $(\tau_{\text{hold}} L_0, L - (1 - \tau_{\text{hold}}) L_0)$: $\tau = \tau_{\text{hold}}$ (holds steady; no slow-motion float or shrink).
    - Moved end $[L - (1 - \tau_{\text{hold}}) L_0, L]$: $\tau = 1 - (L - t) / L_0$ (plays stock tail at 1:1 stock speed).
  - At $M = 1$, reduces identically to $t / L_0$.
- **Smooth shrink** (`FadeScale`):
  - Over the final $F_{\text{eff}} = \min(\text{DebrisFade}, 0.5 L)$ seconds, scales mesh/sprite dimensions by $r^2(3 - 2r)$ where $r = (L - t)/F_{\text{eff}} \in [0, 1]$ ($C^1$ smooth at both ends, zero pop).
- **Cap eviction** (`EnforceDebrisCap`):
  - Counts non-fading (`(Flags & 1) == 0`, still in `Fifo`) debris particles across all active debris sets.
  - When count exceeds `DebrisMax`, ranks candidates by `EvictionScore = ageSeconds + distUnreal / 500.0f` (oldest and farthest first, but every piece in the picture after all others, the smallest of them first), selects top `excess` via $O(N)$ `std::nth_element`, sets `RelativeTime = EvictRelativeTime(...)` (remaining $= F_{\text{eff}}$, continuous `FadeScale == 1.0`), and calls `FPhysXParticleSet::MoveToDeathRow` (`0x10AD160`) so `DeathRow`'s heap priority stays exact and `0x10AD6E0` cleans them up cleanly once shrunk to zero.

---

## 5. Performance Analysis & Cost Estimate per 1,000 Pieces (`0x10D0780`)

### What stock `0x10D0780` costs per 1,000 shards (Box / LongBox / FlatBox mode)
Inspecting `0x10D0780` (`010d0000.c` and x86 disassembly) reveals why mesh debris dominates the game thread:
1. **Virtual `SizeMultiplyLife` lookup (`0x116A380`)** per particle per frame (~40–80 cycles).
2. **Collision-normal normalization, tangential rolling velocity, 3×3 matrix build, 3-axis alignment search, cross product, clamping, and quaternion integration** — 5× `sqrt`, 4× float divides, `fsincos`, ~270 cycles per particle even when stationary on the floor.
3. **Redundant `FQuat -> FMatrix -> FRotator -> FMatrix` roundtrip at `0x10D17C3`**:
   - Calls `0x1172000` (`0x4814E0` quat->matrix + `0x116F0A0` matrix->rotator: **3× x87 `fpatan` + `sqrt` + `0x4A0D70` `FRotationMatrix`**)
   - Immediately calls `0x4A0D70` (`FRotationMatrix`) **a second time** to reconstruct the exact same 3×3 rotation matrix that `0x4814E0` already computed! (~270 cycles of pure waste per shard every frame).
4. **Runs even when `dt == 0.0f`** (which happens on 7 of 8 frames at 500 FPS when `EffectsRate = 62`).

**Estimated stock game-thread cost per 1,000 glass shards (@ ~4.5 GHz):**
- ~580–650 cycles/shard $\approx$ **130–160 µs** without `SizeMultiplyLife`, or **180–260 µs** with `SizeMultiplyLife` — every single rendered frame!

### What our `MeshSetUpdate` (`0x10D1BBA -> MeshSetUpdate`) costs per 1,000 shards
1. **On `dt == 0.0f` frames (7 of 8 frames at 500 FPS with 62 Hz effects physics)**:
   - Single contiguous `memcpy` of `N × 48` bytes (48 KB for 1,000 shards) from `flatTransforms` into the GPU instance buffer.
   - Estimated cost: **~1.2–2.0 µs per 1,000 shards** (**~100× faster than stock**).
2. **On `dt > 0.0f` frames for resting shards** (`v < 0.2 m/s`, `|ω| < 0.2 rad/s`, aligned within `0.57°` for `0.25 s` real time; wakes immediately at `v >= 0.4 m/s`):
   - Advances `RelativeTime`, checks velocity & position drift, copies cached 48-byte transform. Skips all collision-normal, alignment, `SizeMultiplyLife`, and quaternion/matrix math.
   - ~30–40 cycles/shard $\approx$ **~7–10 µs per 1,000 resting shards** (**~18–25× faster than stock**).
   - Amortized across 500 FPS (1 active physics frame + 7 `dt == 0` frames): **~2.5 µs average per rendered frame per 1,000 resting shards** (< 0.13% of a 2.0 ms 500 FPS frame).
3. **On `dt > 0.0f` frames for actively flying shards**:
   - Eliminates `0x1172000` + `0x4A0D70` (~270 cycles saved) with direct `QuatToScaledBasis` (~20 cycles) and replaces virtual `0x116A380` (~60 cycles) with a 65-entry L1-hot LUT (~5 cycles).
   - Preserves exact rate-independent `BoxSpinStep` alignment (matching `src/phys/rate.cpp`).
   - Estimated cost: **~55–75 µs per 1,000 flying shards** (~2.5–3.5× faster than stock on `dt > 0` frames, and ~1.5 µs on `dt == 0` frames).

---

## 6. Verification Status

- **Verified offline**:
  - `build.bat` compiles `dinput8.dll` cleanly with zero errors and zero new warnings.
  - `test.bat` runs `tests/debris_test.cpp` across 31, 62, 124, 496, 992, and 3968 Hz (lifetime stretch, curve remapping, plateau detection, smooth fade, eviction ordering & continuity, rest hysteresis, direct quat-to-basis accuracy, velocity quaternion, rate-independent box spin, and positive/negative debris classification).
  - `tools/check.py` verifies all 9 patch sites in `src/phys/debris.cpp` match `MirrorsEdge.exe` 1.0.1.0 with zero overlap against `effects.cpp`, `rate.cpp`, `cloth.cpp`, or any other module.
- **Unverified in-game (game was not started)**:
  - Live visual check of shattered glass/wood/plaster/paper/cloth linger duration, smooth shrink-out, and absence of stretched smoke/sparks/muzzle/blood/water.
  - Live FPS / 1% low / frame-time benchmark on `ChaseFlyby` (with and without `DebrisLifetime = 4`) to measure real game-thread savings vs the code-level estimate.
  - Live verification that `TdParticleModuleCollision` audio cues and `FracturedStaticMeshPart` scale updates behave cleanly in gameplay.

## Movement between effects steps (measured in the flyby, one real shard)

| | steps a second | frames in which it moved | largest jump between two frames |
|---|---|---|---|
| maxSteps 4 (PhysX waits until 4 are due) | 15 | | |
| one step at a time | 62 | 42 of 400 | 8.6 units |
| one step at a time, gliding | 62 | 399 of 400 | 1.2 units |

Pieces glide from where they are drawn to their newest position (`GlideShare`, `Glide`). That adds at most one step (16 ms) of delay to the
piece and none to input. FPS 11-20 s: glass module off 665.5, lifetime 4 with a limit of 800 660.6, with 2000 606.6 and 629.6.

## Lying pieces leave the simulation (current design)

PhysX computes a lying shard exactly like a flying one, on one thread. With 6000 pieces a step took 13 ms, and because a new physics step
cannot start before the old one is done, everything else in the physics (rigid chunks, crates, bodies) stood still for up to 13.5 ms.

- A piece that rests for 0.6 s (or barely moves for 2 s) is removed from PhysX with the engine's own function and only drawn from then on.
- It lies for `DebrisLies` seconds (60), then until nobody looks, and shrinks over `DebrisFade` seconds (3). Those nobody sees go first when more than `DebrisMax` (4000) lie there,
  at most 40 for each effects step.
- Only pieces at full size are laid down. One that already shrinks finishes shrinking, or it would lie there tiny for a minute.
- One effect of a kind has to stay alive for all lying pieces of that kind: the first one that the engine still updates. Effects off screen are
  put to sleep, and if the first one sleeps, the next takes over.
- Pieces faster than 8 m/s and more than 20 m away shrink away within a second, but only once nobody sees them. They are about half of all
  computed pieces (down the front of the building).
- All other mesh particles (sparks) keep their stock lifetime and only move smoothly.

Flyby, 11-20 s: pieces kept only 4 times longer 583 FPS, 1% low 216; with this design 632 to 670 and up to 331; glass module off 669 and 292.
Frames without a physics step in the glass part: 1576 of 3211 before, 716 of 3339 now. Runs vary by about 5 %.

## Feet move lying pieces again

`[Physics] DebrisWakes=1` (default, no menu entry) lets moving bodies return full-size lying mesh pieces to their original PhysX fluid.
PhysX supplies all the motion. Setting it to 0 and restarting restores draw-only rest. `DebrisRests=0` already keeps all pieces in PhysX.

### Where the original game adds a particle

These addresses and offsets come from the 1.0.1.0 x86 instructions. All member calls below take `this` in ECX.

1. Emitter tick `0x10AE7F0` (`ret 8`) calls the manager at `0x10AE853`, registers the emitter at `0x10AE876` and ticks the base emitter
   at `0x10AE8C9`. Its call to `0x10AE610` prepares the spawn. `0x10AE757` and `0x10AE775` convert position and speed to metres (multiply by 0.02).
   `0x10AE7D9` stores the pending count at emitter +0x15C. That tick does not itself add to the fluid.
2. `0xAC2DB5–0xAC2DD8` and `0xAC1710–0xAC1733` fetch outstanding results and clear scene +0x7C. The call at `0xAC1757` runs
   `0xF8F990` (manager at scene +0x74, plain `ret`). Its active systems are at +0x14, count +0x18. `0xF8FA86` calls `0xE863A0`,
   which loads asset +0x90 and jumps to `0xE85A70`. When data is ready, `0xE85A99` calls `0xE84610` to handle deleted IDs
   and `0xE85AA0` calls `0xE846F0` to resynchronize packet order. `0xE8478D–0xE847C0` use the ID to write the new simulation
   index to both the render particle and the database.
   `0xE85AC0` sends pending deletions. `0xE85B3D` calls the mesh spawner `0x10ADEA0`.
3. `0x10AE050–0x10AE0AF` build a 64-byte particle descriptor, save the old simulation count at system +0x30 and call
   `0xE85D70(data, set)` (`ret 8`). Supply pointers to count, positions, velocities and optional lifetime at +0/+4/+8/+0xC,
   byte strides at +0x20/+0x24/+0x28, other fields zero. With ParticleReserve > 0, stock supplies 10000 seconds per fluid particle
   (`0x10AE035`). The visible lifetime belongs to the set. We leave the reserve free and never request more than the remaining room.
4. `0xE85D8E` ensures set registration. `0xE85DAB` calls fluid vtable +0x14 with the descriptor and zero. The wrapper at
   `0x1470660` forwards to its underlying fluid or returns zero if detached. It does not pass through `0x14715E0`. Clear the creation
   count at +0x34 before calling, since a detached fluid can leave the previous count untouched. For each returned ID at +0x24,
   `0xE85DB5–0xE85DD6` fill the 8-byte entry at system +0x0C indexed by ID with the set pointer, 16-bit render index and 16-bit
   simulation index. EAX returns the number accepted. The buffer bindings at `0xE86D0C–0xE86DA4` give 32 bytes per particle
   (XYZ, velocity, ID at +0x18) at system +8, separate 12-byte normals at +0x20.
5. For accepted entry j use old simulation count + j and the ID read back from that simulation row, just as at `0x10AE10D`.
   Call original `0x10ACFC0(&particle)` (`ret 4`, call site `0x10AE1AE`) once per accepted row in order. The set stride is 0x40
   (`0x10D0061`). Offsets +0/+4/+8/+0xC hold simulation index, ID, inverse lifetime and relative time. +0x18/+0x28/+0x34 hold
   quaternion, angular velocity and signed XYZ scale. `0x10AD066–0x10AD09C` copy the row, increment set +0x10, clear flags and
   insert it in the FIFO. No direct edits to indices, heaps or packet lists are needed.

### How waking uses that path

Mesh updates with lying pieces share one pending search using the actual positive effects dt. Zero-time updates request none.
The checked detour at `0xAC1757` runs the original manager first, then gathers and submits the nearest pieces in batches by set
before `simulate` at `0xAC1AE6`. It verifies the world scene, manager and cleared running flag. It never calls `Finish`, fetches
results or holds references across a physics step. A refused or excess piece remains in the lying array.

**Visibility.** Adding changes set +0x10 immediately. The current buffer and its count stay untouched until the next mesh update.
The manager at `0xF8F260` runs once per engine frame and passes its +0x48 time, even zero, through `0xF8F2CE`, `0xE8598E`,
`0xE84957` and `0x10D1BBA`. The stock update copies the count to render instance +0x14 at `0x10D07A3`, loops to the new count
at `0x10D1944` and the dynamic data takes that count at `0x10D053D`. Thus an add before that update is included immediately.
If the update already ran, that frame still has the lying copy. The replacement draws the set followed by the remaining lying rows.
It seeds both the cached transform and glide origin from the exact drawn matrix, sets resting and hasCached, resets still and
motion, and clears the new row's stale normal. It preserves the quaternion and signed scales including the size curve, starts
with zero linear and angular speed, and skips a second lifetime stretch and size curve. Lying down again keeps the remaining time.

**Contact.** The asset +0x54 bit 0 enables dynamic collision (`0xE86BFC`). `0xE86C9A–0xE86CDD` and `0xF8C6B0` put the fluid on
EffectPhysics (6), accepting Default (0), Pawn (2), GameplayPhysics (5) and FluidDrain (12). Skeletal collision masks come from
the component at +0x110/+0x114 and are applied to body shapes at `0xD4657D–0xD46603`. Actual contact depends on the level's
physics assets, including moving kinematic bones. No filters are changed. PhysX's filter (`setFilterOps(OR, OR, SWAP_AND)`, evaluated at `0x1005E840`
in PhysXCore.dll) is satisfied when either side accepts the other, so crates (GameplayPhysics) and the big glass chunks (EffectPhysics, but they accept
it) push small pieces too.

**What kicks.** Measured with all pieces left in PhysX (`DebrisRests=0`): the nearest body was a foot (index 12 or 15) in 168 of 171 kicks, 18 to 29 units from
the piece. The collision cylinder has no shape in PhysX. So the search follows the WorldInfo pawn list (+0xCE4, next +0x1D0, `0xEEF414`, `0xEEF4E7`) and takes
the bodies (instance +0x22C of the mesh, list +0x44, count +0x48) at most 60 units above or below the sole, which is location +0xE8 minus the cylinder's
half height (pawn +0x368, +0x1BC). They follow the animation and report no speed, so it comes from their place one search earlier (`Limbs`).
- The player's visible arms (`Mesh1p`, pawn +0x364 in first person) have collision switched off. The hidden third-person body (`Mesh3p`, +0x5DC) does
  the kicking, in the original too. `Bodies()` picks it.
- For a falling ragdoll the four lowest moving bodies count, with their own speed (`0xBD6E00`, matrix `0xBD6DB0`).
- The checked call at `0xEA3E71` records up to 32 eligible moving rigid bodies after `0xEA3980` has synchronized their speed (`0xEA3B89–0xEA3BA2`).
- Whether bullets and explosions move pieces in the original has not been measured.

## Wind on lying glass and other heavy pieces

`[Physics] DebrisWind=1` uses the same return to PhysX as feet. Set it to 0 and restart to keep only body wakes.
It requires both `DebrisRests` and `DebrisWakes`. The rule for flying litter below is independent.

The 1.0.1.0 radial and cylindrical force ticks call the fluid manager at `0xEA77BE` and `0xEA889E` when active and set to affect fluids.
The checked hook on `0xF8EEC0` copies the six box coordinates in Unreal units and passes the original arguments through.
The force object and box live on the stack. The actor address (ESI for radial, EBX for cylindrical) identifies the zone and is never dereferenced.
Up to 32 boxes stay active for 80 ms of real time after the last call. A moving zone replaces its previous box. Overflow drops the oldest entry.
World changes clear the list.

Each effects step with credit and lying pieces checks the set box first, then four positions at a time. Full-size pieces inside a box
can take the remaining places after moving bodies, sharing the 16 per step, 256 per second and 192 active limits. A refused piece can try
again. The box includes corners outside the actual force. Only the game's force on subsequent ticks can move a returned piece, so a
single impulse can end before a newly woken piece feels it. A short pass over a large pile can reach only part of it.

Inside active wind the usual slow-slide threshold no longer suffices to lay a piece down. Both the current speed and displacement must
be zero. A wind wake also gets at least two seconds of effects time in the fluid while the box covers it. When the piece lies again, it
remembers the newest wind it has tried there. Older overlapping boxes cannot wake it again. A fresh activation after a gap over 80 ms
or travel of any box face by more than 32 units since the last trial gives the wind a new number. Smaller movements still reach new pieces.
Changes of force strength alone inside an unchanged box are invisible to this hook. A set with no candidates skips further searches until
a box changes.

**Offline checks.** The mapped-image test exercises both calls through the stock manager, with stand-ins for force application and the
fluid. It covers a refused add, a slow slide, a stationary return, a new pulse and a world change. In the simulated steady pile each of
2,000 immobile shards woke once at 30, 62, 144 and 1,000 Hz. With 8,000 positions and 10 boxes, the x86 search medians over nine batches
of 120 were 0.011 µs outside the set, 1.021 µs to fill the queue on a grid, 40.223 µs to check an already tried grid, 35.516 µs with all
ten boxes covering all tried pieces, and 0.002 µs on the unchanged set after that scan. These times exclude engine calls.

**Game spot check.** A test-only DLL called the original radial actor tick with a 430-unit radius and strength 80
over dropped glass in `TT_EdgeA01_p` (11 parts ready, foot search reach set to zero). The first 16 pieces woke together and one
more followed. All 17 moved in the next second, 185 to 894 units, median 474. This used a controlled field. A helicopter, a
long stationary pile under a weak field and the return of all its active slots still need checking in a level.

At 2560×1440 with the same camera, the 8.1–9.8 s interval starting with wind gave 955.5 FPS, 645.6 FPS 1% low and 1.047 ms mean
with `DebrisWind=0`, and 948.4 FPS, 622.1 FPS 1% low and 1.054 ms with it on. Both samples had consecutive frame counters.
A foreground change during startup cut the planned repetitions short. The game was in front throughout these intervals.
One short pair with different numbers of pieces already lying cannot establish the performance cost.

## Litter in the wind

The levels blow paper and leaves around with effects that never end (`PX_FlyingTrash_*`, pieces live 3 to 20 s). Their fluids push up with 760 to 800 against a
gravity of 800. They passed as debris: four times the life, then laid down for `DebrisLies` seconds. In play, the floor collected about seven a second,
1,988 in all, that only feet could move. Pieces whose fluid pushes up with more than 700 now keep the original's life and always stay in PhysX. Litter that a level
places on the floor (`PX_SlideTrash_*`) has no end of life, and `LayDown` never took such pieces.
Measured in the game at the start of the Flight chapter, 40 s standing: 187 pieces lay with the old rule and 5 more came every second, 0 with the new one,
and the number of pieces in the air levels off by itself (240, 201, 176). The log names each kind once: `debris: S_FlyingLitter of FlyingTrash_Light, upward push 760: left to the game`.

Speeds up to 10 UU/s are ignored. The sweep covers two effects intervals ahead with 60 units of reach (30 woke too late: 112 kicks instead of 129) and 6 of
clearance. Whole sets are rejected by their box first, then four positions are tested per SSE block. Up to 16 pieces wake in a step, 256 per second,
and at most 192 returned pieces are simulated.

**The effect that draws them.** All effects of a kind share their pieces and only one stays alive for the lying ones. It used to be the first in the list that
was not asleep. The engine also creates effects in advance that never start (`bIsActive` 0x80 of component +0x1E4 is not set). When such a one was first, all
others ended, and every lying piece of that kind vanished in the moment the last flying one had landed, without being counted. `Runs()` now asks for an
active one, and `CountOrphans()` reports lying pieces that nothing draws any more.

**Measured offline.** `tests/debris_test.cpp` passed through the original manager, add, FIFO, packet remap and removal functions.
The test substitutes for the fluid and GPU. Both disappearance counts stayed zero. `tests/wake_test.cpp` measured geometry and selection with 8,000
pieces and 10 moving pawns. Median microseconds per search over nine batches of 120 in the x86 build were 0.015 outside the set box,
17.8 on a grid, 20.5 on the same grid in interleaved order and 57.0 in an interleaved dense pile. These times exclude engine calls.

**Measured in the game.** `UNBOUND_Harness_Glass=20,0.05` drops glass at the player's feet in a time trial (`TT_EdgeA01_p`), a script runs back and forth over
it. Distance one second after the kick:

| | kicks | < 10 cm | < 50 cm | < 2 m | farther | speed of the middle half |
|---|---|---|---|---|---|---|
| all pieces in PhysX (like the original) | 129 | 1 | 2 | 70 | 56 | 2.7 to 5.6 m/s |
| lying pieces woken, reach 60 | 135 | 0 | 8 | 61 | 66 | |
| lying pieces woken, reach 30 | 120 | 0 | 4 | 69 | 47 | 2.6 to 5.7 m/s (103 to 120 kicks) |

Before the fix of the effect that draws them: 0 kicks, and the glass was gone. Search: 4 to 20 us at worst, one per effects step.
Not seen in the game: a ragdoll or a crate moving over lying pieces, plaster and wood.
`UNBOUND_Harness_DebrisWakeLog=1` prints starting coordinates and displacement after one game second for up to 100 wakes
(200 lines). A near miss can legitimately give zero displacement. Use separate runs without that logging for frame times.

## Big chunks between physics steps

The large chunks that break off first (`FracturedStaticMeshPart`, made by `0xBB8420`) are not particles but rigid bodies in the main physics scene,
like crates. While the effects of the last step are still being computed no new step starts, so these chunks stood still, in 716 of 3339 frames of the
flyby and for up to 13 ms, and then jumped.

- `0xEA3980` takes place and speed of every loose object from PhysX in each frame. When time is owed to the physics, the object's picture is sent to the
  render thread (`0xBC3C70`) moved on by that time with its own speed and spin, at most 34 ms. The real place, collisions and game logic stay as they were.
- Setting `bIsMoving` makes the engine send the real place once more if the object has stopped.
- Ragdolls and other objects with a skeleton are not included. A chunk can be drawn a little inside a wall just before it hits it, for one frame or two.
- `[Physics] NeverWaitForEffects=1` (default 1, `unbound.ini` only, restart required; needs `EffectsOffGameThread=1`) skips starting a new physics step while the last effects step still runs, however late it is. Up to 0.1 s of the missed time is made up for. The rest is lost, and loose objects and glass move slower for a moment. Until 29 December 2026 frames waited at 0.1 s. In an office with 8,000 flying shards a step took 120 ms, which made every following frame too long to skip one, and the game stayed at 8 FPS until the glass lay still.
- `[Physics] KeepNewPieces=1` (default 1, not listed in unbound.ini, restart required; needs `NeverWaitForEffects=1`) keeps new shards and sparks over a skipped physics step. See "New pieces and skipped steps".
- `[Physics] BurstsOnce=1` (default 1, not listed in unbound.ini, restart required) keeps an effect from firing the same burst twice at high frame rates. See "The same burst twice".
- `[Physics] DebrisAtEffectsRate=0` (default 0, `unbound.ini` only, restart required) steps the rigid debris compartment (`PhysicsTimings[1]`) at `EffectsRate` too when `EffectsRate > 0`.
- `effects.cpp` asks PhysX for exactly the whole steps that are due. The engine's own particle clock (`0xF8EDD0`) compared with the step count of the
  previous frame and dropped the rest, so below 62 FPS pieces would have aged up to 17 % too slowly and paused in up to every eighth frame (simulated in
  `tests/effects_test.cpp`). It is replaced, switch `[Physics] EffectsClock` (default 1, not listed in unbound.ini). Above 62 FPS both do the same.
- Log every 5 s: `physics: ... rigid bodies drawn ahead`. Tested offline only (`tests/effects_test.cpp`), not yet seen in the game.

## Materials of flying and lying pieces stay loaded

All effects of one kind share one drawing record. It names the mesh and materials of the first effect. When that effect ends, the game can delete its material during the next search for unused objects, while other effects still draw with the record. On 29 December 2026 the game crashed at 0xD95DD6, on the render thread, 29 ms after such a search. Pieces that lie for minutes make this more likely than in the original.

`src/phys/particle_refs.cpp` keeps a list of the live drawing data (constructor 0xD9E120, destructor 0xD9E3D0). Before each search it protects every mesh and material named there. Afterwards it removes the protection again, so nothing stays in memory for good. `[Harness] ParticleObjects=1` only watches and logs each object that is deleted while drawn.

The crash was not reproduced: two watch runs in the same office with 152 searches, constant glass and two restarts found no such object, and neither did the flights. A run with the protection on (44 searches, two restarts) had no crash either. The cause is taken from the crash dump, not from a repeated crash. The offline test `particle_refs_test` covers the protection itself.

That protection introduced a crash at the change to the next chapter or to the menu (`0xFFA706`): in Unreal Engine an object keeps everything it is part of alive, so pinning one material of a flying piece kept the entire old level in memory across the chapter change. `src/phys/particle_refs.cpp` now walks each object's outer chain (`LevelOf`) and skips pinning anything whose level is neither the current world's persistent level nor a currently streamed level. Seen in the game every time before, gone since; also covered by `tests/particle_refs_test.cpp`.

## Pieces go with a restart from a checkpoint

Reloading a checkpoint reloads the script levels and makes broken windows whole again. With stretched lifetimes and resting storage, old shards would otherwise stay beside the restored windows. `HookReload` in `src/phys/debris.cpp` hooks the checkpoint reload function (`0x11C6360`) and clears all lying and flying debris pieces and fractured chunks on the next tick while leaving level litter (paper and leaves) untouched. Seen in the game: 898 lying and 15 flying pieces cleared on restart; also checked offline in `tests/debris_test.cpp`.

## New pieces and skipped steps

An emitter counts its new pieces (shards at `+0x15C`, sparks at `+0x13C`), and the next physics step hands them to PhysX (`0xAC1757`). The emitter's next update
(`0x10AE7F0`, `0x10AFB70`) starts counting from zero. The original has a physics step in every frame. `NeverWaitForEffects` leaves steps out, and earlier builds lost the pieces that were waiting then. A burst does not come twice.

An emitter with waiting pieces now pauses until a step has come, and makes up for the missed time in its next update. Three details:

- `0xF8F260` still runs once per picture, because it moves and builds the shards of all emitters.
- When a living spark dies during a pause, the last living one takes its place in the list, not a waiting one (`0x10D63B5`).
- A stopped shard effect without other pieces counts its waiting ones as active, otherwise the engine removes it.

With `EffectsRate=0` a late step also dropped the time beyond 0.02 s, and shards fell in slow motion. A late step may now be two (`StepsOwed`). With four,
a calculated place with 17 ms a step ended at one call every 81 ms.

Pieces thrown out in the flyby until level second 36, one flight each, a piece that was kicked and settled again counted once:

| | without | with | reference, no step left out |
|---|---|---|---|
| every frame, no limit, `EffectsRate=62` | 9,944 | 17,840 and 17,789 | 16,870 and 18,451 |
| every frame, no limit, `EffectsRate=0` | 3,898 | 17,254 | |
| every frame, limit 62 | | | 12,111 |
| `EngineRate=62`, no limit | | 11,655 | 11,766 |
| `EngineRate=62`, limit 30 | 6,566 | 12,100 | 12,082 |

The log says how many pieces waited: `physics: ... N new pieces kept over a frame`.

### Checking an impact in the Escape flyby

The helicopter fires in bursts of variable length with a variable pause between them. At 60 FPS one run had 18 shots followed by a 1.70 s gap. The next glass impact came at 27.870 s. Another had 19 shots followed by a 1.85 s gap. The first impact came at 28.209 s, outside a capture ending at 28.2 s. All 74 new pieces of that impact reached the next submission at 28.243 s. The PIECES counter refreshes every 0.2 s and includes older pieces that can expire at the same time.

In a diagnostic build we held the gunner to 17 shots, 0.12 s between shots and a 1.5 s pause. At 60 FPS the second burst hit at 27.752 s with EffectsRate 0 and 27.759 s with EffectsRate 62. Both showed glass, with all 66 and 70 pieces respectively submitted one frame later. Check the whole picture. In a separate run most bright shards appeared to the right of the original crop, which ended at 65% of the picture width.

For a natural break, compare the time of `EmitterPool.SpawnEmitter` with the emitter update and the next submission at `0xAC1757`. For repeatable input, the test build can also replay impacts at a fixed point in the flyby. Use `lab.FLYBY`, wait for the ready marker and set these variables at launch.

```ini
UNBOUND_Harness_CheckFlyby=1
UNBOUND_Harness_Glass=6,0.125
UNBOUND_Harness_GlassKind=PX_Impact_Glass_Slide_01
UNBOUND_Harness_GlassAt=27.5,2645,9588,7940
```

`GlassAt` supplies game time in seconds and world coordinates. A replay accepts up to 1,024 impacts and sends each on the first tick that reaches its time. The six extra requests appear as `glass: replay` in the log. Leave them off when measuring normal gameplay. The release build excludes this test tool.

## The same burst twice

The table above shows more pieces without a limit than at 62 FPS. A probe at the hand-over found the reason: `Glass` and `Glass_big` threw out their 100, 175
or 300 pieces at age 0 and again 1 to 15 ms later, when the effect changed its detail level (`SetLODLevel`, `0xD58930`).

Each detail level has its own list of fired bursts. For the new level the original marks the bursts that are earlier than the emitter's time. In the original
the first update takes that time past 0. PhysX emitters run on the particle clock, which gives 0 between two steps of 1/62 s, so above 62 FPS the time can
still be 0 after the first update, and a burst at 0 counted as new. Now a burst up to the current time counts as fired if the old level has fired any.

Pieces in the same flight with both repairs: 13,143 and 11,288 without a limit (`EffectsRate=0`: 11,979), 11,382 at 144 FPS, 12,169 with `EngineRate=62`.
At 62 FPS without a step left out: 12,111.

## Nothing goes while you look

Glass could still visibly pop out. The rule for far pieces above caused it: it asked only for speed and distance. In the corridor at the start of the flyby (game
time 8.8 s) the shards of the first window slide over the floor faster than 8 m/s, 20 to 25 m from the camera, and about 190 of them shrank away together, one
second after they broke. They were up to 60 pixels large. All earlier checks began at 11 s and missed it.

`src/phys/sight.h` projects a piece onto the picture. Far, old and lying pieces, the two limits, big chunks and falling loose pieces now all ask it: a piece may
only go when it is outside the picture (with a margin of a quarter) or smaller than two pixels. Walls in between are not looked at.

`UNBOUND_Harness_DebrisSight=1` counts every piece that begins to go, by cause and size in the picture, and logs each visible one. Whole flyby to 24 s:

| | visible pieces that went |
|---|---:|
| before | about 205 |
| now | 0 |

Short sparks and muzzle flashes (0.4 to 0.7 s) are not pieces and end as in the original.

## The shine fades instead of switching

Even after that, a white accent could disappear on a bunch of pieces at once right before the camera turns around (game time 16.1 s). No piece goes there.
The big and thin shards are not lit at all. Their white is a reflection, looked up by the angle of view in one small cube picture of the game,
`FX_TextureGeneric.cubemap.T_FX_CubeMap_Glint_Cubemap_01`: half white, half black, with an edge about 3 degrees wide. A flat shard sees nearly one point of it,
so it is white or it is not, and shards on the floor face the same way and switch together when the camera moves. The original does the same.

`src/render/glint.cpp` softens that picture on the sphere when it is loaded (9 ms, once per level), from the game's own file. Average brightness stays the same,
and neighbouring faces of the cube agree at their edges. `[Graphics] GlassShineSoftness` = degrees, default `40`, `0` = original (`unbound.ini` only, restart required; `[Modules] GlassShine=0` skips the module).

Glass patches of 8 x 8 pixels on the floor, followed from picture to picture, game time 15.3 to 16.15 s, one flight each, 121 pairs of pictures:

| | original picture | softened |
|---|---:|---:|
| jumps by more than 30 of 255 levels, per 1000 patches | 5.17 | 0.02 |
| jumps by more than 15 levels, per 1000 patches | 17.48 | 0.58 |
| most jumping patches in one picture | 55 | 1 |

Speed, 8 to 20 s, while other programs were busy: 629.5 and 603.3 FPS (1 % low 360, 342) before both changes, 619.9 and 602.3 (366, 349) after. Input delay 4.64 ms
before, 4.67 ms after, one run each. Not looked at: glass in other levels.

## Ground fog

The storm drain's fog (`GroundFog_high_movement`, up to 6,484 particles) slides over the floor. PhysXCore 2.8.0.7 (`+184B40`) raises a floor friction of zero to 0.001 *per contact step*, so more steps per second stop it sooner. Measured offline with the game's own library, mean speed over 20 s after a push of 15 uu/s:

| Steps per second | Before | Now |
|---:|---:|---:|
| 62 | 2.076 | 2.076 |
| 144 | 1.716 | 2.086 |
| 500 | 0.990 | 2.087 |
| 1000 | 0.634 | 2.088 |

`src/phys/effects.cpp` (`GroundFog`, `FogClock`) gives such fluids a PhysX compartment of their own at the original 62 Hz. Glass, sparks and smoke in the air keep their own clock. `SpriteStep` in `src/phys/debris.cpp` draws the fog in between.

On screen (`Gate1` checkpoint, 2560×1440, 20 s, one pair each) the speed of the fog changed less than from one run to the next, because the full fog had held the effects at 75 to 79 steps per second anyway. What the change brings there:

| | Before | Now |
|---|---:|---:|
| Effects steps per second, limit 500 | 79 | 172 |
| Effects steps per second, no limit | 76 | 168 |
| Average / 1 % low, limit 500 | 500 / 432 | 500 / 434 |
| Average / 1 % low, no limit | 684 / 563 | 689 / 561 |
| 1 % low with a glass burst, limit 500 | 355 | 370 |

The original game fell to 37 FPS at this place on the same PC. It gives the effects at most 0.02 s per picture, so its fog ran at 0.70 to 0.75 of real time and drifted longer: 0.72 uu/s after 12 s, against 0.22 to 0.33 in the mod. At a real 62 FPS the fog slows down as it does here. All fog is at rest after about 20 s until something pushes it, and its sprites keep turning.
