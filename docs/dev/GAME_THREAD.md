# Game Thread Optimization Report (`FastTick`)

Target profile: `Escape_p` flyby, 688 FPS, 2560x1440, PhysX effects on, Ryzen 7950X3D.
At **688 FPS**, one frame budget is **1453.5 us** (`1%` of thread 552720 = **14.5 us/frame**).

Implementation: [src/core/fast_tick.cpp](../../src/core/fast_tick.cpp) (registered as `UB_MODULE(fastTick, "FastTick", ...)`).
Offline verification and benchmarks: [tests/fast_tick_test.cpp](../../tests/fast_tick_test.cpp).

---

## 1. Profile Breakdown of Thread 552720 (Game Thread)

Self time by module (`profile.txt`, 4578 samples):
- `MirrorsEdge.exe`: **54%** (~785 us/frame)
- `ntdll.dll`: **26%** (~378 us/frame)
- `MSVCR80.dll`: **6%** (~87 us/frame)
- `win32u.dll`: **4%** (~58 us/frame)
- `dinput8.dll`: **4%** (~58 us/frame — includes `fastmath.cpp`'s `FMatrix::Rotator` hook called from `FUN_010d0780`)
- `PhysXCore.dll`: **3%** (~44 us/frame)
- `wrap_oal.dll`: **1%** (~15 us/frame)
- `d3dx10_35.dll`: **1%** (~15 us/frame — `D3DXMatrixInverse` via `FUN_0044a940`)

Note on `within` stack attribution: 32-bit FPO stack scanning picked up stale return addresses and UTF-16 strings on the stack (e.g. `SpriteComponent_vf214` = `0x00680073` = `"sh"`, `FontImportOptions_vf120` = `0x006F0072` = `"ro"`). The real top-level split inside `FEngineLoop::Tick` (`0x404BD0`, 90%) is:
- `UTdGameEngine::Tick` / `UGameEngine::Tick` (`0x11C8150` / `0xECD580`): **70%** (`UWorld::Tick` 57%)
- `FRenderCommandFence::Wait` (`0xB30CA0`): **20%** (calling `appSleep(0)` `0x10ED040` = 20% and `PeekMessageW` `0x10ED5F0` = `win32u.dll` 4%)

### Root Causes of `ntdll.dll` (26% Game Thread, 14% Render Thread)
1. **`FRenderCommandFence::Wait` (`0x00B30CA0`, ~16–20% game thread `ntdll` + 4% `win32u`)**: The render thread (thread 551532) is at 104% of a core, so at the end of every tick `FEngineLoop::Tick` spins waiting for the previous frame's render fence, calling `FlushThreadedLogs()`, `PeekMessageW(..., PM_NOREMOVE | PM_QS_SENDMESSAGE)` (`win32u!NtUserPeekMessage`), and `Sleep(0)` (`ntdll!NtYieldExecution`) on every loop iteration.
2. **`GMalloc` = `FMallocThreadSafeProxy` (`0x409BB0`/`0x409C30`/`0x409CB0`) wrapping `FMallocWindows` (`0x40A0B0`/`0x408FF0`/`0x409110`) (~6–10% game thread `ntdll` + 1.1% self in `0x40A0B0` + 17% within `0x409C30`; 10–14% render thread `0x409CB0`/`ntdll`)**:
   - Every allocation/reallocation/free installs a C++ SEH frame (`FS:[0]`), calls `TryEnterCriticalSection`/`EnterCriticalSection` (spin count 4000) and `LeaveCriticalSection` on **one global `CRITICAL_SECTION`** shared by the game thread, render thread, and worker threads.
   - `FMallocWindows::Free` (`0x409110`) calls `VirtualFree(..., MEM_RELEASE)` immediately whenever a 64 KB pool drops to zero live blocks, and for every allocation > 32 KB — causing kernel transitions and 16-core TLB shootdowns on per-frame temporary arrays (`TArray<FBoneAtom>`, deferred tick lists, dead particle lists, render commands).

---

## 2. Implemented Optimizations

Every optimization can be toggled individually in `unbound.ini` under `[FastTick]` (all default to `1`, restart required; `0` turns that hook off).

Original (62 Hz) restores both original `MatrixMath` functions. Small rounding differences can change [player position and velocity](EXACT62.md). Every frame uses the configured hooks.

GT1 (the memory manager) was rewritten and lives in `src/core/heap.cpp`, see [HEAP.md](HEAP.md). GT2a and GT2b (particle maths inside `0x10D0780`)
are gone: that function has one caller, `0x10D1BBA`, which `src/phys/debris.cpp` replaces. It calls the original only when its table of sets is full.

| ID | Engine target(s) | Profile share | What changed | Float diff | Measured ns/call (before -> after) | Expected gain (us/frame @ 688 FPS) |
|---|---|---|---|---|---|---|
| **GT3** | `FUN_004465b0` (`FMatrix::operator*`, `MatrixMath`) | **1.2%** self (~17.5 us) | CPUID-guarded 128-bit VEX AVX2+FMA (`vbroadcastss` + `vfmadd231ps`), zero stack frame, zero spills, alias-safe (`out==a`/`out==b`), never dirties upper YMM (zero `vzeroupper` / AVX-SSE transition stall); falls back to original on non-AVX2 CPUs | Max norm-scaled rel diff **3.27e-7** over 1.5M inputs (~1 ULP from FMA single rounding) | **11.14 -> 3.89 ns** (2.86x vs MSVC 2022 C++; ~3.5–4x vs game's MSVC 2005 12-spill code) | **~10–12 us** |
| **GT4** | `FUN_0044a940` (`FMatrix::Inverse`, `MatrixMath`) | `d3dx10_35.dll` **1.0%** (~14.5 us), hot inside `AnimNodeBlendPerBone` & `AnimNodeAimOffset` | Replaces `d3dx10_35.dll!D3DXMatrixInverse` with SIMD affine fast-path (`col3 == (0,0,0,1)`, 99.9% of bone/actor transforms) + general 4x4 2x2-submatrix block inverse, falling back to stock on singular/non-finite determinant (`|det| <= 1e-18`) | Affine `|M*M^-1 - I|` max **1.68e-6** (1M inputs); general `|inv - refDouble|` max **3.17e-7** (500K inputs) | **27.41 -> 10.34 ns** (2.65x vs inline scalar; ~3.5–4x vs DLL call) | **~10–12 us** |
| **GT5** | `FUN_00b2e670` (`FStreamingManagerTexture::UpdateResourceStreaming`, `TextureStreamingRate`) | `0xB2F550` 0.8% + `0xB2F3B0` 0.7% = **1.5%** self (~22 us) | Stock scans `TotalTextures / 10` per frame regardless of `dt` (69 full scans/s at 688 FPS vs 6.2/s at 62 FPS, 11x too often). Accumulates `dt` and executes at stock 62 Hz cadence; flushes immediately on `dt <= 0`, `dt >= 1/62`, world change, or high-priority level-load streaming (`+0x28 != 0`) | Exact at 62 Hz (verified at 31, 62, 124, 496, 992, 3968 Hz) | 11x fewer calls @ 688 FPS | **~20 us** |
| **GT6** | `UObject::CallFunction` (`0x114A7E0`) & `UObject::ProcessInternal` (`0x1148D50`) (`ScriptVM`) | `0x114A7E0` 0.7% self / **12%** within; `0x1148D50` **12%** within | `CallFunction`: checks `iNative != 0` (and `FUNC_Native` with `Object_vf100`) *before* reserving the 1080-byte stack frame, SEH `FS:[0]`, and security cookie; delegates script calls to original (preserving `src/core/script.cpp`'s `0x114AB09` patch). `ProcessInternal`: removes security cookie, skips virtual `vf100` on standalone local actors/objects (`NM_Standalone`, no `DemoRecDriver`, `Role >= 2`), inlines 64-bit `ProbeMask` bit test (no `__allshl` call) | Exact (no float math) | `CallFunction` native: **4.78 -> 2.22 ns** (2.15x); `ProcessInternal` entry: **2.85 -> 1.86 ns** (1.53x) | **~15–25 us** |
| **GT7** | `SkeletalMeshComponent::Tick` -> `UpdateSkelPose` (`0xD24DA2 -> 0xD235C0`, `OffscreenSkelRate`) | `AnimNodeBlendBase_vf140` **11%** within (~160 us) | Throttles `UpdateSkelPose` to stock 62 Hz only for components unrendered for `> 0.25 s`, non-player (`!IsA(TdPlayerPawn)` and not `bOnlyOwnerSee`/`bOwnerNoSee`/`bOwnerNoSeeWithShadow`), no root motion (`RMM==PendingRMM==2`, `RMRM==0`), no active physics/cloth, and stable LOD/refpose. `TickAnimNodes` still advances animation clocks every tick; flushes immediately upon becoming visible | Exact at 62 Hz; full frame rate when visible (verified 31..3968 Hz) | 11x fewer pose evaluations for offscreen meshes @ 688 FPS | **~20–50 us** (scene-dependent on offscreen animated actors) |

The microseconds above are estimates from the profile, not measurements in the game.

---

## 3. Investigated and Skipped Items

| Target | Profile share | Why skipped |
|---|---|---|
| `FRenderCommandFence::Wait` (`0x00B30CA0` / `0x10ED040` `Sleep(0)` / `0x10ED5F0` `PeekMessageW`) | 20% within (`ntdll` ~16–20%, `win32u` 4%) | The game thread only enters this loop because the render thread (104% core) finishes later. Replacing `Sleep(0)`/`PeekMessageW` with a hybrid `_mm_pause()` spin or event touches thread scheduling/wait timing, which requires a live before/after input-delay measurement. The memory manager without a lock (HEAP.md) speeds up the render thread and shortens this wait without touching it. |
| `AnimNodeBlendPerBone_vf140` (`0xCF8D40`) & `AnimNodeAimOffset_vf140` (`0xCFA8B0`) direct rewrites | 0.9% self / 0.8% self | Both are below 1% self individually; both get substantial speedups automatically from the memory manager (temporary `TArray<FBoneAtom>` allocations), **GT3** (`FMatrix::operator*`), **GT4** (`FMatrix::Inverse`), and **GT7** (offscreen 62 Hz throttling). |
| `FUN_010949f0` (`FParticleEmitterInstance::Tick`) | 0.8% self | Below 1% of the game thread; runs once per emitter instance (not per particle). |
| `FUN_00b527a0` (`FActorIteratorBase::operator++`) | 0.8% self | Below 1% of the game thread; tight 40-instruction leaf loop bound by L2/L3 cache misses chasing `Actor*->bDeleteMe` pointers across `ULevel::Actors`. |
| Line checks (`FUN_00c10f70` `UWorld::MultiLineCheck`, `FUN_00c14910` `UWorld::SingleLineCheck`) | < 0.7% self (absent from `profile.txt`) | Below 1% in the profiled scene. Note for future active-gameplay profiling: `FUN_00c10f70` zero-initializes all 64 stack `FCheckResult` structs (4,864 bytes) and calls `qsort` even for 1 hit; worth revisiting if a gameplay profile shows `0xC10F70` >= 1%. |
| `FUN_0080f720` (`TMap<FName, UFunction*>::Find`) | 0.7% self | Below 1% of the game thread. |

---

## 4. Compatibility with Other Modules

- **`src/phys/rate.cpp`** hooks `0xD24D55`/`0xD24D5E` (sleep counter), right before the call at `0xD24DA2` that GT7 redirects. No bytes overlap.
- **`src/core/script.cpp`**: Patches `0x114AB09` inside `UObject::CallFunction` and checks `fn->Func == 0x1148D50`. Our `0x114A7E0` hook delegates all non-native script calls to `oCallFunction` (executing `0x114AB09`), and our `0x1148D50` hook preserves the function address `0x1148D50`.

---

## 5. Checked again (GT3 to GT7)

- **GT3, GT4**: calling conventions and `ret` sizes match the disassembly, and no caller of `0x4465B0` or `0x44A940` relies on a register surviving the call.
- **GT5**: starting the clock from zero after every turn lost the remainder, so 72 FPS gave 36 scans a second and 100 FPS gave 50. The remainder is
  kept now: 62 a second on average at any rate above 62. While a level loads (`+0x28`) every frame still scans, as before.
- **GT6**: correct. `tests/script_vm_compare.cpp` runs the original machine code next to the rewrite: 2.2 million `ProcessInternal` and 0.5 million
  `CallFunction` calls on random functions, objects and byte code gave the same calls, script positions, flags and results. Not covered: functions
  whose object index is -1 (they go to the original).
- **GT7**, two mistakes fixed. Two unseen characters whose object numbers are 1024 apart shared one clock and reset it for each other, so above 62 FPS
  neither pose was ever updated; now such a pair is updated every frame (tested in `fast_tick_test`). And the first pose after a pause got the whole waiting time as its step, which
  could have made root motion too slow for that frame; it gets the real frame time now.
  With the default settings of a mesh (`bUpdateKinematicBonesFromAnimation`), characters that have a physics body are never slowed down.

## 6. Not seen in the running game yet
Frame rate before and after, characters entering and leaving the view (GT7), and textures sharpening after a level load and a fast turn (GT5).
