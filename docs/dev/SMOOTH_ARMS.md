# Smooth arms

The Video page toggles `[Graphics] SmoothArms`. It defaults to 1 for first-person hands, glove and arms.
Legs and shoes stay original in both settings. At 0 the original arm mesh is drawn. Both
settings reserve the enlarged buffers so the switch is reversible. At startup `[Modules] SmoothArms=0`
leaves the loader, buffers and draw path alone. This targets 1.0.1.0 x86.

## Geometry and lifetime

* `src/render/smooth_arms.cpp` reads LOD 0 only on the single-LOD path just before `D311A1 → D28380`.
  Check the complete VB and IB fingerprints, section boundaries, palette fingerprints, half UV format and
  stride against the local Fixer_1P package. The plan contains no engine pointers. Build once during
  startup and reuse it across stream-in and resource recreation. Close the build path at engine ready.
  If the asset was missing during startup, log a skip and keep stock geometry for this process.
* Keep all original vertices and indices at the front of the engine's own D3D9 buffers. IB upload at
  `EDE4EE`, alternating 44-byte CPU VBs at `108BE25`. Keep managed versus
  default pools, ownership and release in the engine. The D3D9 RHI returns the COM address plus four.
  Each successfully filled buffer gets a private tag. Failed new allocations or static uploads take the
  original path. A newly recreated arm buffer stays ineligible until a successful full skin upload.
* The arm stream comes from the finished skin array at `1091210`, after roll morphs and skinning. Replace
  that one lock, copy and unlock for an eligible buffer, then rejoin at `1091251` for the usual buffer flip.
  Write directly to the full DISCARD lock. No mapping reads. At Off, invalidate the tag and use the
  original upload. On takes effect when a complete new arm pose is available.
* At `CE80D0` sample the menu switch for the main scene. Suspend it through `CE811B → CE4850` for
  scene captures. `D2AFFA` adjusts the stack-local mesh element before `CharacterLight` records the range.
  Match the render object and active factory, ranges and buffer tags. The decision is shared across
  sections and passes. Each new range starts at original index count plus four times the old first index.
  No new draws, shader replacements, shadow-volume edits, physics, timing or presentation changes.
  The third-person body used in mirrors is a different mesh and fails the checks.

| Mesh | Original vertices | New total | Triangles before → after | VB bytes each | IB bytes including original |
|---|---:|---:|---:|---:|---:|
| Hands and arms | 4,037 | 14,935 | 6,876 → 27,504 | 657,140 | 206,280 |
| Lower body, offline experiment only | 3,120 | 11,600 | 5,378 → 21,512 | 371,200 | 161,340 |

Use one midpoint per indexed edge. For chord `d = b - a`, the PN displacement at half distance is
`(dot(d, Nb) Nb - dot(d, Na) Na) / 8`. Limit the sum of the absolute coefficients by 12% of chord length,
19% of the smaller incident altitude and 0.18 cm. Pin open, split, nonmanifold and sharp edges. Pin edges
between duplicate positions even if both triangles on a cuff share an index. Reject out-of-range indices,
degenerate input, palette overflow, unsupported layouts and counts that cannot be represented in 16 bits.

For arms, keep the two signed coefficients and UV0 in the edge table. Use the current posed endpoints and
packed normals in SSE2. The two spare UV channels on the CPU factory have no source on this mesh. Set
them to zero on new vertices. Interpolate packed tangent frames, keeping the mirror sign. At narrow,
strongly blended or cross-joint faces use the straight midpoint. This preserves fingertip curvature
while avoiding offsets across a folding knuckle.

The offline leg experiment evaluates before upload. The DLL leaves the static VB call at `D281A1` alone.
Only the `UB_ARM_GPU` test build enables that path. Blend in the same bone palette, break ties by skeleton index and keep
the byte sum at 255. There are 53 four-influence midpoints. The recorded SM3 programs use all four
slots, including the shadow program. An unobserved permutation that assumes only three influences
would need verification. The stock factory and matrices do all per-picture work on this mesh.

## Offline checks

Build the DLL with `build.bat build_arms`. The ordinary `test.bat` includes the synthetic count, degenerate,
code span and menu tests. For the separate lab replay use an x86 MSVC prompt in this checkout.

```bat
cl /nologo /std:c++20 /O2 /EHsc /arch:SSE2 /DUB_ARM_GPU /D_CRT_SECURE_NO_WARNINGS /Fobuild_arms\ /Febuild_arms\smooth_arms_test.exe tests\smooth_arms_test.cpp tests\stubs.cpp /link /BASE:0x10000 /FIXED /SECTION:.game,ERW
python tests\smooth_arms_lab.py <CH_TKY_Crim_Fixer_1P.upk> build_arms --bench
python tests\smooth_arms_lab.py <CH_TKY_Crim_Fixer_1P.upk> build_arms --gpu <d3d9.dll> <RefShaderCache-PC-D3D-SM3.upk>
```

Use NumPy and Pillow. Point `UNBOUND_EXE` at the original executable.
The reader passes package data in memory to the compiled production subdivision and skinning code.
`smooth_arms_hand.png` is the resulting reference pose under neutral shading, with a fingertip detail below.
The four morph trials apply the real position deltas and approximate their normal changes before skinning.
The synthetic poses rotate each active bone at its bind pivot about each local axis and include compound bends.
They do not reproduce the game's animation or morph evaluation.

## Why this combination

The CPU replay compares 21 interleaved batches of 64 calls to `skin.cpp` plus the final copy in memory.
For the expanded-skin comparison, repack 14,935 vertices into rigid and soft runs using up to four weights.
That estimate omits expanding morphs. Leave the original 4,037-vertex loop in place and add midpoints
during the upload. This works even when the engine takes the morph path.
There is no per-picture game-thread work in this design.

A vertex texture would need a fresh posed stream and compatible versions of the five observed arm
vertex programs. Two endpoint lookups per vertex over six passes would be 179,220 lookups before
caching if used for the entire stream. Even restricting those to midpoints gives 130,776. This was
a design estimate only. It leaves less room for other SM3 features and a missed pass would break
depth agreement. The selected path uses the same vertices and indices in each pass.

The GPU replay loads the eleven recorded SM3 vertex programs from the local shader cache. It uses
a synthetic orthographic bind pose, constant colour pixel shader and 30 indexed draws per picture,
six per section including the extra lighting draw. At 2560×1440, alternate Off, On, On, Off. Discard
24 warmups and take 100 samples per setting. GPU timestamps surround the draws. The CPU measurement
includes the upload and submission and excludes waiting for timestamp results. Off uses a stock-sized
dynamic VB for the comparison. Both settings use the enlarged IB. No Present or game process.

## Offline results with the original two-mesh experiment

Warm medians in µs on the RX 7900 XTX. The first three rows measure the same arm skinning and
memory copy with different mesh work. The D3D rows start with a completed original pose, so the
offscreen submission delta already includes the additional arm work.

| Test | Off | On | Added |
|---|---:|---:|---:|
| CPU skin and copy, original | 32.98 | — | — |
| CPU skin and copy, A, add posed midpoints | 32.98 | 64.79 | 31.82 |
| CPU skin and copy, B, expanded input | 32.98 | 131.81 | 98.83 |
| DXVK upload and draw submission | 12.50 | 54.80 | 42.30 |
| DXVK GPU | 30.40 | 60.44 | 30.04 |
| Native D3D9 upload and draw submission | 14.40 | 56.80 | 42.40 |
| Native D3D9 GPU | 30.76 | 65.60 | 34.84 |

Both backends passed two resource creation and reset cycles, including alternating dynamic buffers,
changed source rejection and a pending upload held at stock for the rest of its picture. These are
isolated tests with synthetic engine objects. The initial plan build cost 1.84–2.78 ms per asset.
The shipping path confines this work to startup. The 50 µs target
has limited margin. An earlier DXVK trial measured a GPU delta of 61.84 µs.

The real package produced 10,898 new arm vertices and 8,480 new lower-body vertices. In bind pose
5,531 and 6,941 of these moved over 0.001 cm from their straight midpoints. Maximum movement was
0.178 cm and 0.180 cm respectively. The two hand silhouettes differed over 0.304% of their union.

The repeat with the arms-only build measured 33.45 µs for stock skin and copy, 65.35 µs for A and 132.45 µs
for B. Replaying both meshes added 42.80 µs in CPU submission and 31.40 µs on the GPU.
Both resource cycles and resets passed again. See the live tests below for the arms-only cost.

Across 413 upper and 97 lower poses, all 1,148 upper and 762 lower duplicate pairs matched bit for bit.
No child had zero area. Both sets of midpoint UVs matched within the precision of their stream.
No arm child reversed against its parent. Maximum arm displacement was 0.179 cm. The legs had **32
child normals facing away from their parents** across 16 stress poses and six source faces (zero-based
689, 690, 691, 1311, 1634, 2954). None reversed at rest. The greatest leg displacement from the posed
straight midpoint was 0.537 cm. Blending the weights and then transforming the midpoint differs from
transforming each endpoint separately. Even with all curvature removed, the weight blending alone
can do this.

## Live checks on 1.0.1.0

One 2560×1440 instance ran at a time. Pictures used HDR and HighPrecision off.
Performance runs used the defaults. Count only time trials after the ready line. The scripted Escape
flyby has no ready line. Check its world clock and the visibility of the requested parts instead.

### Geometry and pictures

On TT_EdgeA01_p the original skin and glove draws covered 0 + 4,967 and 14,901 + 1,909 (first index
and triangle count). With Smooth Arms on, all five submissions per section covered 20,628 + 19,868
and 80,232 + 7,636. In the capture these were depth, base, two lights and shadow depth.
CharacterLight also reported its additive repeat drawn for both materials. The CPU declaration
retained its three UV pairs. The larger draw ranges require both the verified index upload and the
successful arm buffer upload. This checks the geometry selected at submission.

For the Off control, compare a separate link that omits the module. Across different game launches the
lighting probe constants varied. Even isolated arm material draws could differ by one channel level.
A lab-only replay drew both first-person sections with the game's own shaders on a cleared target
with the same PS c2–8 and c20 lighting inputs. All six 2560×1440 arm images from three punching poses
were byte-identical between Off and the omitted module. Whole-scene screen captures across launches
were not identical. The separate test code is absent from the performance DLL.

Use the scripted wall approach, punch and look-down slide on Edge, and the roof jump, landing and
roll on TT_ScraperA01_p. Freeze the clock to a microsecond per tick during paired captures and allow
several buffer flips after switching. The fingertips and glove outline soften. The nail boundary,
folds, cuff and glove stitching remain distinct. A small angular notch already present on the thumb
remains. No new obvious open seam, swelling or shading jump was visible in the inspected arm crops.
The Scraper route reached a vault, with no sustained hanging grab. The first held picture of
the reach had more motion blur than the second in both settings. Compare the same picture
number across separate Off and On runs for that pose.

The Shots burst harness sampled 40 consecutive pictures at half resolution in greyscale. In the wall
burst from level time 10.7 s, compare a left hand region x=175–604, y=350–719. Retain levels 73–217
at least three pixels inside the mask across three successive pictures. The mean absolute difference
from the average of the two neighbours was 1.96 levels Off and 1.97 On. Both 99th percentiles were
11. This includes animation, texture detail and residual motion.

### Why the legs stay original

A temporary draw observer used the 12 active bone matrices in VS c5–40 on the 4,581-triangle
trouser section. It transformed the parent and each child and tested the sign of their normal dot
product. Counts below are parent reversals in the sampled draws. A repeated pose can contribute
more than once. A reversal signals a geometric fold risk even when the affected face is occluded.

| Route | Sampled draws | All faces | 689 | 690 | 691 | 1311 | 1634 | 2954 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Edge approach and slide | 575 | 652 | 0 | 3 | 1 | 0 | 6 | 23 |
| Edge looking down | 375 | 689 | 1 | 5 | 14 | 0 | 15 | 0 |
| Scraper jump and landing | 475 | 1,169 | 2 | 14 | 14 | 0 | 20 | 14 |
| Scraper landing into roll | 350 | 798 | 0 | 10 | 15 | 0 | 10 | 14 |

Five suspect faces and additional faces reversed in actual animation. The shoe toe and trouser outline gained some
roundness. The risk at the joints outweighed that improvement. The DLL leaves leg indices, vertices,
factory and draw ranges original, including when Smooth Arms is on.

### Startup and cost

In all eight Escape flights the plan was built once before engine ready, taking 1.94–2.18 ms.
The plan stays in memory. Resource recreation rechecks the source buffers and uploads the stored
indices. It never sorts edges or rebuilds the subdivision table.

At 2560×1440, average the per-run results. For the 1% low use the reciprocal of the
mean of the slowest 1% of frame intervals. The flyby uses the full 1–59 s window.
All 20 requested parts were visible at the check around 10 s. The second row excludes the opening.
The time trial uses a run, jumps, slide and wall approach after the countdown, at the game's own
rate. Read 12.5–19.25 s on the level clock. Slight variations in landing time are possible.

| Scene | FPS Off → On | 1% low Off → On | Mean ms Off → On |
|---|---:|---:|---:|
| Escape, four flights each in alternating order | 945.1 → 944.1 | 578.8 → 585.1 | 1.0581 → 1.0592 |
| Same flights, 10.5–59 s | 929.4 → 929.6 | 571.5 → 576.9 | 1.0760 → 1.0758 |
| Edge, one run each without profilers | 971.6 → 971.8 | 703.8 → 692.9 | 1.0292 → 1.0290 |
| Edge, four runs each with Slow and Gpu | 959.0 → 939.3 | 703.8 → 682.6 | 1.0428 → 1.0647 |

Run the profiled trials in order Off, On, On, Off, On, Off, Off, On. Average each run first.
Slow measures wall time, which can include scheduling gaps. Remove wait_render from the game
interval and end_frame from the render interval. Use total from Gpu with all nine pass hooks.
The window includes 25,893 Off and 25,361 On samples for each timer.

| Edge time in ms | Off mean | On mean | Added mean |
|---|---:|---:|---:|
| Render thread | 0.9901 | 1.0284 | 0.0384 |
| Game thread | 0.6614 | 0.6649 | 0.0035 |
| GPU | 0.8759 | 0.8911 | 0.0152 |

The three means are below 0.05 ms. The render measurement has the least margin. Pairing adjacent
runs gave one increase of 0.0575 ms. These results describe average cost on the test machine.

### Recovery and switching

In the paused Edge trial, the Video page previewed Off, On and Off. Cancel restored On. See
[Menu](MENU.md) for the two UI sizes. At 2560×1440 the D3D9 device reset to windowed and back
to full screen, both returning zero. The post-reset draw log still showed the two expanded
arm ranges in all five passes. The three leg sections used their original ranges.

The scripted death command returned the time trial player to a nearby position. A subsequent
punch drew correctly. The draw capture after the command showed both expanded sections again.
The change from Edge to Escape required the explicit story game mode to get the flyby.
A separate RestartLevel run showed the Escape clock reset and all 20 requested parts visible
at 11 seconds on both sides of the reload. Neither run rebuilt the plan. These tests did
not cover physical device loss or a mirror close-up.
