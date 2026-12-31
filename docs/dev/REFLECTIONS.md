# Planar reflections

**Two gameplay mirrors and one menu mirror** have live capture actors in this PC install. Sharp reaches full size on the Prologue glass and menu skyline at 2560×1440. Full adds detail to the player and catwalk reflected in the training monitor. The overlaid video keeps its own resolution.

In Video, change **Unbound** to **World** and choose **Reflections**. Cancel restores the previous choice. The new size applies on initialization or the next visible capture. In `unbound.ini` set `[Graphics] Reflections=0` for the original dimensions and update rate, `1` for Sharp (default) or `2` for Full. To remove the five original mirror hooks at startup set `[Modules] Reflections=0`.

The glass bend in [Window glass](GLASS.md#uneven-glass-and-distance) applies when Unbound samples the reflected view. These three original captures still use the game's own material program to display the image. The mod controls their size and capture timing. Their projection and sampling stay unchanged. The glass beside the Edge front mirror uses a separate program and does get the bend. The measured pane outlines and filtered distant light belong to the [All buildings city picture](GLASS.md#painted-windows). Sharp and Mirror only change the reflected direction.

## Cooked PC inventory

Scanned the package name tables in 679 maps, 1,727 UPKs and 18 script packages. Read matching target, actor, component and material exports, including nested texture sample coordinates. Sizes below are texels. All 11 distinct 2D targets and 20 cube targets inherit `PF_A8R8G8B8` from `Engine.u`. Map copies agree with the UPKs. A full screen here is 3,686,400 pixels. Map names and material references describe what can be rendered. Actual visibility still depends on streaming, the view, material parameters and scene culling.

| Map and actor | Target | Stock and share of screen | Sharp / Full at 1440p | Update radius / far cull in game units | Cooked readers |
| --- | --- | --- | --- | --- | --- |
| SP01 `Edge_Pt2`, ReflectActor 0 | `M_SP01.T_EdgeReflection_01_R` | 1280×720, 25%, single | 2560×1440 / 2560×1440 | 20,000 / 100,000,000 | `B_C_06.M_C_06_02_Reflection`, slot 4 of StaticMeshActor 1196 |
| SP06 `Factory_Arena`, ReflectActor 3 | `M_Reflections.SP06.T_TrainingFacilityMonitorReflection_01_R` | 512×256, 3.56%, two copies | 1280×720 / 2560×1440 | unlimited / 2,000 | `M_LCDScreens.Arena.M_ArenaLCDScreenMovieReflection_01`, `M_LCDScreens.BaseMaterials.M_LCDScreenMovieReflection_01`. StaticMeshActor 207 uses `M_LCDScreens.Arena.MI_ArenaComputerReflection_01` |
| Menu `TdMainMenu`, ReflectActor 0 | `UI_City.T_CityReflection_01_R` | 1280×720, 25%, single | 2560×1440 / 2560×1440 | unlimited / 10,000 | `UI_City.M_CityReflection_01` |

`Factory_Arena_Spt` contains another cooked copy of the monitor target and material without a second actor. `Edge_Pt1` has a reflection volume alone. Other material references to the Edge target in the library are `B_C_06.M_C_06_02_Edge01`, `M_SP01.M_C_01_Facade_Ref01`, `M_SP01.M_EdgeReflection_01` and `M_SP01.M_EdgeReflection_02`. The first contains multiple samples. The actual Edge map uses the single-sample reader above.

### Other 2D assets

No map with a live writer for any of these was found. The last column lists direct texture samples or parameter defaults in the library. These assets keep their original size.

| Target | Stock and share of screen | Readers found |
| --- | --- | --- |
| `M_SP01.T_EscapeOfficeReflection_01_R` | 1024², 28.44% | `i_Office.OfficeWindows_01.M_OfficeWindowsReflective_01` |
| `M_Reflections.SP06.T_TrainingFacilityDoorReflection_01_R` | 1024×512, 14.22% | none |
| `i_Maintenance.BSPMaterials.AugustDemoFloorReflection` | 512², 7.11% | `i_Maintenance.BSPMaterials.M_AugustDemoReflectionFloor_01` |
| `P_Generic.Elevators.T_ElevatorReflection_01_R` | 1024², 28.44% | `P_Generic.Elevators.M_ElevatorReflection_01` |
| `CH_Whiteroom.T_jocMirrorTest` | 1280×720, 25% | `CH_Whiteroom.M_jocMirrorTest` |
| `Engine_MI_Shaders.T_R2T` | 1024², 28.44% | `M_ES_Phong_Translucent_Liquid_Master_01` and `M_ES_Unlit_Translucent_Liquid_Master_01` in that package |
| `Engine_MI_Shaders.T_R2T_02` | 512², 7.11% | none |
| `B_Vista.Water.TextureRenderTarget2D_0` | 256², 1.78% | none |

### Cube targets and other probes

No map lists a cube target, a cube capture, a portal capture or a plain 2D capture actor. No direct material samples of the following cube targets were found in the UPKs. Values in parentheses are the side length of **each face**. `TextureCube` appears in 402 map name tables. Those baked environment textures have no live viewport to enlarge. The separate `SceneCaptureCharacterComponent` occurs in 69 maps and uses a small downward lighting probe (16×16, default 1 Hz). It is outside this patch.

| Package | Cube target names and side lengths |
| --- | --- |
| M_CubemapMaker | `T_CubemapGeneration_01` (128) |
| M_SP01 | `Edge_RenderToTexture_1024` (1024) |
| M_GenericCubemaps | `Outdoors.CM_SP01B_Outdoors` (512), `Outdoors.SP03_texture` (1024), `Outdoors.SP07_nighttime_cube` (256), `Outdoors.SP_02_Outdoors` (1024) |
| P_SP02 | `StormDrainWater_01.T_ShaftRef_CM` (128, render once) |
| L_ArtArea | `Cubemaps.IsThisWorking` (32), `Cubemaps.T_ArtArea_Cubemap_01` (512), `NYC_BD_Closeup_Cube.NYC_BD_Closeup_Cube` (128), `NYC_BD_Generic_Cube.NYC_BD_Generic_Cube` (256) |
| i_StormDrain | `BSPMaterials.T_StormDrainCube_01` (64, render once) |
| i_Boat | `Cubmaps.TEMPBoatCubemap` (256) |
| B_Vista | `CM_SP03_Vista` (128), `SP07.cubemap` (128), `SP08.Shard_Cupemap` (256), `SP09.T_Rooftop_` (128), `Water.CM_WaterCube_SP01_Edge` (256), `Water.CM_WaterCube_SP01B_Temp` (256) |
| i_SubWay | `TrainRideCubeMap.T_TrainrideCube` (512) |

## Engine path in 1.0.1.0

1. The main renderer calls `0xCE4850` at `0xCE811B` before drawing the player view. The reflect component builds its probe at `0xF99390` and `0xF97C70`. The plane passes through the actor location with normal along its forward direction. The component inherits LitNoShadows, FOV scale 1, no lite reflection and no owner occlusion test. The original `0xF95D80` gives show flags `040233C213003202`. The nested scene omits dynamic shadows, ordinary fog and stock post effects. It does not recursively invoke the main capture loop. Normal primitive visibility, LOD, draw distance and material rules still apply.
2. `0xF9BC80` checks the initialized resource, views and update gate. It records the world time **before** checking which views qualify. It drops a camera more than 100 units behind the plane. The Edge actor also requires the bounds of `TdReflectionVolume_1` near (-27552, 3472, 7584) to intersect the view frustum (`0x103C860`). Its streaming update limit is also 20,000. The other two actors have no linked volume.
3. `0xF960B0` makes the reflection matrix. `0x4465B0` combines it with the view. `0x5A62B0` transforms the mirror plane and `0xF97830` applies an oblique near clip to the projection so geometry across the mirror does not leak through. Far culling is a separate actor-relative squared distance passed to `FSceneView+0x244` and tested in `0xCE32F0` alongside ordinary draw distance from the reflected eye. It is independent of frame rate. The 2,000-unit limit on the monitor restricts what it shows, even with no limit on how far away the viewer can trigger an update.
4. The renderer checks scene buffer capacity (`0xCE8B20`) and scales the original viewport by target size divided by scene buffer size on each axis. `0xBC6980` builds the view, `0xCE7AB0` copies the rectangle and sets screen position scale and bias. `0xCE6C80` draws it. At `0xF9C303` the RHI resolves through `0x18B8F90`. A single texture aliases the surface. A paired target can swap read and write roles through `0x18B8E40`. With no eligible view the engine can still call resolve without a scene draw.

### Timing

The reflect component overrides the generic 30 Hz default with 1,000 Hz. `0xF97950` converts this to 0.001 seconds. `0xF96860` uses elapsed float world time since the last accepted update, with no remainder carried over. The test called the original gate once per input frame at `float(10 + i / Hz)` for one second, in range and unpaused.

| Frames in that second | 30 | 62 | 144 | 512 | 750 | 960 | 1,000 | 1,200 | 2,000 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Eligible updates | 30 | 62 | 144 | 512 | 750 | 960 | 576 | 600 | 848 |

Rounding, elapsed level time, pauses, time dilation and frame jitter can change the pattern. These are eligibility counts before plane and volume checks. At `0xF9BCE9`, Sharp and Full pass a tiny positive interval to the existing gate for its 1 ms probes. Zero would mean a one-shot capture. Each positive advance of the float clock qualifies. A frozen clock, distance, frustum and plane tests still work. Original uses the unmodified gate. This changes neither frame timing nor input scheduling.

In an SDR pan at 100 Unreal units/s on the menu with a requested 1,000 FPS, Sharp with the original gate drew 2,341 of 3,600 frames over 3.6 s. The 99th percentile of the displacement between successive displayed mirror views was 0.213 units vs 0.119 in the main view. With the new gate the mirror drew all 3,600. The capture pass changed from 0.105 to 0.158 ms on the GPU and 0.023 to 0.031 ms on the render thread. Without a limit the same pan drew 2,328/4,633 vs 4,186/4,186 and the pass grew from 0.083 to 0.164 ms on the GPU. These tests isolate cadence at the same target size. At 722 FPS on the moving facade the original gate already delivered all 2,458 draws in a steady 3.4 s sample.

## What changes

* **Dimensions.** The ceiling on each axis is the smaller of the backbuffer and current scene buffer. Sharp takes the larger of half that axis rounded up and twice the asset dimension, capped at the ceiling. Full takes the ceiling. Keep the original if either axis would shrink. With a reduced view the engine still renders the proportional rectangle. This avoids resizing the global scene whenever a mirror appears. At 1440p the extra raw A8 storage for a single 720p mirror is 10.55 MiB. The monitor pair adds 6.03 MiB on Sharp or 27.13 MiB on Full. Allocation alignment and temporary overlap can cost more.
* **Setup.** At `0xE7F125`, just before the deferred clear in `InitDynamicRHI`, try the three named assets when a backbuffer is available. At `0xF9BEEA` recheck after the stock visibility gates and before the first extent query. This covers early loads, live edits and output changes. Only the recognized 1280×720 single and 512×256 dual layouts qualify. A missing device or buffer leaves the original in place. The editor's 2048 property clamp is outside this path.
* **Resources.** Keep the engine wrappers, handles, flags and resolve link. Validate their types, dimensions, format, mip count, usage and pairing. Allocate the entire new set in the default pool before changing anything. Transfer the new COM references and release the old ones. The target object's size fields drive both resource and viewport getters. An allocation failure keeps the last usable size and logs once per attempted size. A different size or a new resource can retry. `0xE7F210` restores the asset dimensions and drops the tracking entry before the engine releases resources. There is no private D3D reference surviving a reset.
* **Sampling.** Each of the four map material graphs reads the target once via the red and green components of ScreenPosition with ScreenAlign enabled. No UV distortion, roughness blur or mip chain was found on these reads. For an enlarged capture the projected footprint is at most one source texel per axis per scene pixel, even when looking along the glass. A reduced viewport scales both rectangles. Keep the single mip and the original sampler. The RHI supports up to 16× anisotropy (`0x18B50E0`, `0x18B9B30`). This patch does not force the user's MaxAnisotropy to 16, introduce a negative bias, generate mips or blur every reflection. Thin lines in the capture still have only one sample per texel.
* **Effects.** The call at `0xF9C2C3` identifies the nested renderer only while it draws a successfully enlarged mirror. The ordinary AO depth formula uses just two projection coefficients and cannot recover view depth for a general oblique clip plane. Skip Unbound's AO/contact shadows and extra SMAA inside this draw. This also avoids repeatedly switching the SMAA scratch targets between capture and output dimensions or formats. The main view still gets its configured AO and edge smoothing, including smoothing the composited picture. Reflected corners may look lighter. Original-size captures keep their existing passes. Character lighting is independent and stays eligible. The HDR scene, tone map and output are unchanged. The capture keeps its own format, including FP16 if supplied. No new pass, timer, queue, wait or Present hook is added. Ordinary scenes only encounter the renderer identity checks in the existing effects hooks and size checks at target setup and release.

## Offline measurements

RX 7900 XTX, x86 DXVK from the lab's dxvk-ahead build. `tests/reflections_gpu.cpp` uses an invisible device, never presents and resets it between cases. The scene texture is 2560×1440 FP16. GPU timestamps surround a gradient fill, copying the active rectangle to the capture, then sampling it over the central quarter of the screen with 16× anisotropy. The monitor alternates two textures. Values are medians in **microseconds** for 151 interleaved trials per mode after 24 warmups. The first three columns are totals. The last three show the Sharp components separately. Medians need not add up.

| Test | Original | Sharp | Full | Sharp fill | Sharp copy | Sharp read |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Facade or menu A8 | 24.72 | 42.12 | 42.24 | 13.60 | 17.52 | 10.84 |
| Monitor A8 pair | 19.36 | 24.52 | 42.04 | 3.60 | 9.88 | 10.92 |
| Synthetic single FP16 target | 27.92 | 47.80 | 47.84 | 13.56 | 20.96 | 13.00 |

An earlier run with the capture allocated before the scene texture measured 52.36 → 103.16 / 103.24 µs for the facade and 36.00 → 50.16 / 99.36 µs for the monitor. The largest observed GPU delta in this workload was **+0.06336 ms**. It excludes real geometry, overdraw, materials, character lighting, effects and MSAA. See the live measurements below for the 0.10 ms budget.

For the effect decision, ran the existing `tests/effects_gpu.cpp` harness separately with its view at (0,0) sized like each capture in a full FP16 buffer. At 512×256, 1280×720 and 2560×1440 respectively, 150-round GPU medians were 22.4 / 47.0 / 121.0 µs for AO in the synthetic room and 23.2 / 44.7 / 119.8 µs for the city. The random-block SMAA stress case took 28.5 / 60.4 / 181.3 µs. These isolate the cost of running the full effects again inside the mirror. They are separate workloads and cannot be subtracted from the table as in-game savings.

The real matrix routine alone took about 4 ns. With the visible hook and mock device it took 12–14 ns. Repeated DXVK size checks took about 0.008 µs. In the table run, A8 replacement took 6.3–16.1 µs. Cold allocation reached **2.63 ms** in an earlier A8 run and **3.04 ms** with the synthetic FP16 case. The 0.05 ms render-thread budget can be exceeded on allocation. Doing this at initialization when possible moves that cost away from first visibility. Early loads, device changes and menu edits still need hitch checks.

`tests/reflections_test.cpp` runs the original probe, view and renderer constructors, time and distance checks, deferred clear registration, extent getters and D3D9 resolve code in a private test image. It substitutes the final draw and uses mock D3D objects. Checks include full and half viewports in all modes, screen scale, far cull, behind-plane rejection, matching the nested renderer only, repeated swaps, failure recovery, live reversals and restoring dimensions. `tests/menu_test.cpp` covers layout, section selection and pending edits. Those offline tests use no running level or visible window.

## In the game at 2560×1440

The test renderer was `final.dll`. Ordinary screenshots used SDR and 8-bit output. The timed windows used the shipped graphics settings including FP16 and automatic HDR. Both gameplay maps reported `start: ready` after the story game and streaming checks. Use the following commands with the test harness. A plain map name is insufficient for a story checkpoint. The eye moves independently of the pawn.

| View | Start | Tour commands |
| --- | --- | --- |
| Prologue facade | `Edge_p?Loadcheckpoint=SWAT_Response?Game=TdGame.TdSPStoryGame` | `@view -28500 2220 7280 -2350 6350` |
| Factory monitor | `Factory_p?Loadcheckpoint=Training_area_after_cs?Game=TdGame.TdSPStoryGame` | `@hold`, then `@view -1933 7429 -1253 -1900 15000` |
| Skyline | `TdMainMenu`, after the logo appears | `@view -218 -2176 40 900 13300` |

The normal `Training_area` checkpoint also worked, after a 79.8 s cinematic. Its after-cutscene checkpoint and WorldInfo.bPlayersOnly made repeated trials possible without soldiers killing the player. The monitor movie and world clock still advance. Match its movie phase separately for photographs. `@release` restores combat and `@player` restores the ordinary eye.

### First visibility

At initialization Sharp enlarged the facade 1.28 s before readiness, and the monitor 0.91 s before readiness. The menu can draw its first loading frame at original dimensions while the scene buffers are being established. At the facade, a camera traveling along negative X at 284 units/s from (-27450, 2220, 7280) first drew the mirror near X = -27664. There was no texture replacement on entering the view. The first render-end interval in ms was 4.719 / 1.991 / 1.976 for Original / Sharp / Full. Probe CPU time was 1.192 / 0.607 / 0.595 ms vs 0.352 / 0.320 / 0.320 median over the next 40 draws. There is extra work on the first draw even with the stock resource. These are individual crossings and include shader and driver warmup. The result rules out a deferred allocation in these runs, without establishing a bound on every first draw.

### Frame cost

Each view stayed fixed for nine distinct windows, in the order 012 / 120 / 201. Each mode has three runs of at least 10 s within the same loaded level. Changes use `@preview Reflections N`, which calls the menu listener. Exclude switching, screenshot readback, settling and the final GPU query drain. The table averages the three runs. FPS uses successive render-end timestamps, with 1% low equal to the reciprocal of the mean of the slowest 1% of intervals. GPU is the timestamp span of the viewport. Render is elapsed CPU time between the viewport hooks before Present, including waits there. The last two columns isolate the reflection probe. All times are ms.

| View | Mode | FPS | 1% low | Frame | GPU | Render | Probe GPU | Probe CPU |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Glass | Original | 732.2 | 638.7 | 1.366 | 1.194 | 0.901 | 0.344 | 0.498 |
| Glass | Sharp | 691.4 | 537.9 | 1.446 | 1.271 | 0.864 | 0.435 | 0.480 |
| Glass | Full | 691.5 | 534.6 | 1.446 | 1.271 | 0.866 | 0.435 | 0.481 |
| Monitor | Original | 820.7 | 649.7 | 1.218 | 1.045 | 0.678 | 0.169 | 0.348 |
| Monitor | Sharp | 824.5 | 665.7 | 1.213 | 1.032 | 0.609 | 0.199 | 0.308 |
| Monitor | Full | 670.9 | 571.9 | 1.491 | 1.291 | 0.651 | 0.441 | 0.297 |
| Skyline | Original | 1246.6 | 876.0 | 0.802 | 0.624 | 0.131 | 0.080 | 0.043 |
| Skyline | Sharp | 1149.1 | 971.3 | 0.870 | 0.702 | 0.106 | 0.157 | 0.043 |
| Skyline | Full | 1145.5 | 949.5 | 0.873 | 0.704 | 0.107 | 0.157 | 0.044 |

The skyline trials used two launches of six and three windows. The title screen stopped drawing the skyline at about 90 s. Discard intervals once its live target goes away. All accepted windows have contiguous sample numbers, the expected target width and the fixed camera. The monitor's movie varied with time, even with combat held.

Sharp met both budgets in all three views. The facade still lost 101 FPS at the 1% low. The facade series includes the particle reset fix below. Before that fix it measured 741.1 / 697.5 / 697.4 FPS and 665.7 / 545.0 / 540.2 at the 1% low. Monitor and skyline measurements preceded that fix. Full costs 0.246 ms extra GPU time over Original at the monitor.

In separate facade runs with a fixed eye, `Harness.Delay` tracked all 1,307 simulated mouse movements in each run. Original on the earlier build averaged 4.48 ms to GPU completion (p95 5.14). Sharp on the final build averaged 4.93 ms (p95 5.57). This comparison includes all intervening changes and does not measure physical display latency.

The first skyline implementation cost 0.059 ms extra render-thread time, despite almost identical CPU work inside the mirror. Visibility queries for the following scene were often late. Only in a picture with the enlarged city mirror (the unique 10,000-unit far cull), draw conservatively when a second late answer would otherwise block. Depth testing still hides occluded pixels. In the repeat Sharp reduced render time by 0.025 ms vs Original. Normal gameplay keeps the ordinary visibility policy.

### Image checks

* On the glass, the standard deviation of a four-neighbour luma Laplacian over a 1217×520 building crop increased from 19.3 to 35.9 on Sharp. The best integer shift within ±3 px after smoothing was (0,0). Thin cables, railings and windows are clearer. Bright roof edges are still susceptible to aliasing. No obvious stretch, offset seam, new clip edge or objectionable loss of contact shading showed up. The skyline has animated white glints. Its moving edge matches were within one pixel.
* Two synchronous 40-frame bursts at the facade were slowed by readback. A second harness path packed 40 native 460×292 crops on the card before reading the result. At 709 FPS none repeated and mean luma ranged from 184.31 to 184.79 on a 0–255 scale. On the moving skyline at a requested 1,000 FPS the mean absolute change between successive 528×236 crops ranged from 0.178 to 0.536 on Original, 0.298 to 0.338 on Sharp. These are rendered frames, without display scan-out measurements.
* The monitor is deliberately faint. In addition to the composite, `Harness.ShotMirror=1` read the resolved target before the LCD movie. Faith, her red glove and both soldiers appeared. The uniforms are dark. Folds and outlines show additional detail from Sharp to Full. Character lighting and detail were enabled. The smooth-arms renderer keeps its stock geometry in captures. This inspection does not isolate the contribution of each character setting.
* With scRGB and FP16 on, the 1217×520 facade crop at (728,380) had mean weighted RGB of 0.828 / 0.820 / 0.818 in backbuffer units. A repeat Sharp was 0.815. The exterior seen directly from the reflected eye (-27028,2220,7280), yaw 26418, horizontally reversed, measured 0.455 in that region. SDR also measured 208.0 / 206.1 / 205.6 out of 255 against 118.9 directly. This is a glass material with a different lighting path. Even Original is substantially brighter than that direct view. Enlarging the target preserves the game's treatment without forcing physical equality. The HDR skyline crop at (55,976), 756×293, had mean green of 0.836 / 0.837 / 0.836. The monitor's changing video precludes comparing unsynchronized HDR averages.

### Device reset and recovery

The pause menu previews a changed target or rollback once, even with a stopped world clock. Initialization requests one draw as well, so resetting the device during pause cannot leave the cleared mirror on screen. After resetting, Sharp was present behind the pause panel, on resume and again after dying and restarting at SWAT_Response.

Forced gameplay resets also exposed a separate DXVK error. Even with Reflections disabled, Reset returned `8876086C` with two resources outstanding. Temporary lifetime tags identified 3168- and 3360-byte dynamic vertex buffers created through `0xD958F1` for the mesh-particle instance pool. After that was fixed, the return to fullscreen still failed with 768- and 960-byte buffers from the direct emitter allocation at `0xD9E67F`. Switching both sites to managed storage fixed all eight transitions between windowed and fullscreen at 2560×1440, paused and playing, in SDR and HDR. Physical size changes were tested offline only.

In the flight a change of size then crashed the game in 5 of 5 runs, right after the reset, with GlassReflections 1 and 3 alike. It is a fault of the original game: the pool's `InitDynamicRHI` (`0xD9C420`) makes its two waiting buffers for 32 particles after a reset, but the pool's own number at `+14` keeps the old, larger value. The next emitter with more than 32 mesh particles writes past the end, over the header of the next buffer. `ParticleReset` now asks for as many as the pool remembers. Checked in the game: eight changes between 1920×1080 and 2560×1440 in the flight, with 1 and with 3, no crash.

## Against the version before, in the flight without a mirror

Three flights each in turns, final renderer: average 941 to 932, 1 % low 576 to 572, 0.1 % low 437 to 421, pictures over 2.5 ms 8 to 9.
Input delay in turns was 4.06 and 4.00 ms before, 4.14 and 4.05 ms after.

To isolate this loss, eight flights used one build with both modules switched independently. The second set reversed the run order. The scripted Escape flyby uses the interval from 1 to 59 seconds, with input tests from 11 to 19 seconds. ParticleReset with managed storage took the mean from 943.5 to 931.5 FPS (1.0599 to 1.0735 ms), the 1% low from 528.9 to 532.4 and the mean input delay from 3.628 to 3.690 ms. The difference persisted after the input tests ended (933.4 to 919.1 FPS). Reflections alone averaged 937.3 off and 937.7 on across the two particle settings.

The particle pool at 0xD9C200 can keep two streams locked across Reset. Freeing the underlying storage would invalidate the addresses the engine has saved. The revised ParticleReset keeps just the instance bytes on the CPU, with the same lock lifetime. At the D3D9 stream binding in 0x18BA1B0, it uploads them to a dynamic vertex buffer with DISCARD. Each slot has separate storage, so rebinding one cannot corrupt another. Ordinary vertex buffers pass straight through. Device reset drops only the uploads. The next bind repopulates them from the live instance bytes. DXVK's checks stay enabled. Disable with `[Modules] ParticleReset=0`.

The same fix runs on native D3D9, including fallback when the Vulkan renderer is missing. In Escape at 2560×1440, switching vertical sync on at 10 s succeeded with no tagged particle buffers left. Switching it off at 13 s returned `8876086C` with 17 default-pool buffers still alive from `0xD958F1`. With ParticleReset enabled, two on/off cycles and a switch to windowed mode succeeded with the same presentation settings.

Rebinding the same unchanged instance stream can reuse an upload. Each new allocation starts with all slot bits clear. Both locking and unlocking invalidate those bits. The unit test uses the original game's RHI lock, unlock, bind and release entry points, including a reset during a lock.

With the revised ParticleReset, four flights in on/off/off/on order kept Reflections on. These are two runs per setting on one build. The flight follows the lab's scripted ChaseFlyby route and timing convention. Its startup differs from interactive chapters and uses the Escape map and level clock checks from the flight tool. All four runs tracked every injected movement.

| ParticleReset | Average FPS | 1% low | 0.1% low | Frame ms | Input to GPU completion ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Off | 953.9 | 574.8 | 361.7 | 1.0483 | 3.602 |
| On | 959.8 | 570.0 | 367.0 | 1.0419 | 3.553 |

The previous average frame cost disappeared in this sample. The 1% lows varied considerably. The individual off runs gave 609.6 and 540.0, the on runs 599.8 and 540.3. Across seconds 20–59, after the input test, off averaged 941.5 FPS and on 943.9.

## The slowest frames on the Prologue glass

In the earlier nine-window capture, Sharp averaged 1.434 ms. The slowest 1% averaged 1.835 ms. The render thread inside the viewport went from 0.852 to 1.031 ms, including a probe increase from 0.464 to 0.566 ms. The rest of the interval went from 0.582 to 0.804 ms. The GPU span was almost unchanged at 1.268 and 1.267 ms. The single longest frame was number 30464, 42.356 s into the capture, at 2.920 ms. Only one of the 21,429 measured Sharp frames exceeded 2.5 ms.

The most common gaps between slow frames were 7, 14 and 21 frames, occurring just 7, 6 and 6 times. In the repeat, they were 18, 11 and 29. The slow frames showed the same CPU behaviour before and after the particle fix. There was no consistent periodic jump.

With the renderer's frame trace enabled, Sharp took 1.432 ms on average and 1.861 ms over the slowest 1%. The preceding Present spent 0.059 and 0.237 ms respectively waiting after queue submission. The gap outside Present grew from 0.499 to 0.592 ms and viewport CPU time grew from 0.873 to 1.031 ms. GPU time went from 1.261 to 1.254 ms. Measured at Present entry, the 1% low was 537 FPS. At return it was 603 FPS. This difference matters when comparing frame counters. Neither timestamp measures display scan-out. A short trial with Anti-Lag off still showed 0.057 and 0.237 ms of wait. Keep Anti-Lag and the existing queue policy.

## Extra live window

The glass module registers a unit plane and a world-space box through `mirrors.h`. `LiveMirrors` intersects the plane with the box once. It clips each polygon against the current view and picks the largest visible front face. A second request in the same frame can borrow the picture but cannot render another one. The material gets a smooth weight based on area, lead over the next candidate and distance to the plane. A missing, expired or failed view returns null. The glass material controls the still fallback.

The main capture iterator at `0xCE48C7` supplies the renderer. The window uses the same oblique projection as the stock probe, with no shadows, an 18,000-unit far limit and no nested screen effects. The constructor call at `0xF9C1B2` can narrow the frustum to the visible glass with room for bilinear samples. Only the horizontal and vertical projection columns change. Preserve the depth clip and place each pixel back at the original screen coordinates.

The window uses one single-level FP16 target in the default pool. At 2560×1440, Reflections Original requests 640×360 (1.76 MiB), Sharp 1280×720 (7.03 MiB) and Full 2560×1440 (28.13 MiB). Registering the first window prepares the texture before the plane enters view. The device reset callback releases it. Disabling `[Modules] LiveMirrors` removes both new call patches. The glass module can then use its local still.

The engine packs the cropped view at (0,0) in shared `SceneColor` (`0xCE7AB0`). It clears the dimensions reported by the target (`0xCE6E84–0xCE6ED8`). Once the projection is cropped, the temporary window target reports just the packed width and height. The texture allocation, sample grid and screen rectangle stay unchanged.

At Mall `R2_Stretch_Checkpoint`, `@view -17967 5262 4950 -1850 28784`, Full drew 1186×1440 but cleared 2560×1440. The main view leaves a gap in the street to the right. Marking just the mirror clear magenta turned the gap magenta through the main draw. Ending the clear at column 2048 divided the gap at that column.

The smaller clear preserves what the preceding view left in the gap. Resetting the device while holding this test camera still leaves the gap black with glass off, Sharp and Full alike. Returning to `@player` before repeating `@view` restores the street in all three cases.

The area part of the weight starts at 0.08% of the screen (54×54 pixels at 2560×1440) and reaches one at 0.86%. At weight 0 no second scene is drawn and the call returns null. The live shader blends from the still by this weight, or from the original sample when no still exists, so nothing jumps there. A crop narrower or lower than 32 pixels is widened to 32; earlier builds fell back to the full reflected view. `tests/live_mirrors_test.cpp` moves a window in from the screen edge through the original probe code. Neither change has been seen or timed in the game.

### Design: a window hidden behind something (not built)

A window in the view frustum but behind a wall still pays for the second scene, 0.19 ms on the render thread and 0.22 ms on the GPU in the table below. Measure a covered view at the Edge corner first. If the engine already drops the glass section there, step 1 alone is enough.

1. **Free signal.** `glass_reflections.cpp` already sees each draw of the glass section (`0x18BABC0`, first index 4818). Record the time of the last draw in the main view. No draw means the engine culled the building. This says nothing when another part of the same building is visible.
2. **Pixel signal.** Put a `D3DQUERYTYPE_OCCLUSION` query around that one draw, only when `Binding::Apply` has verified the shader. Hidden means zero samples passed. If the depth pre-pass (`0xCE55A0`) ran, the depth is complete by then. The game can skip that pass (see `src/harness/gpu_time.cpp`), so check which case applies at the three places. If a cover is drawn later the count is too high, which costs time but never hides a visible window. Do not use the engine's own answer for the actor (last render time at +0xA8), because it covers the whole building.
3. **Reading.** Keep a ring of four queries. Poll with `GetData(...,0)`, never with a flush and never in a loop, since nothing may wait for the GPU. With no free query, skip that picture. An unanswered or failed query counts as visible. Release the queries on device reset and when the window is unregistered.
4. **Fade.** Keep `seen` from 0 to 1 and use `weight * seen`. Hidden for 0.25 s without a break sets it to 0 at once, as nobody can see the change. The first answer with samples starts a rise to 1 over 0.15 s, in time and not in pictures. The existing weight 0 path then skips the scene. Start at 1 after registration, a reset or a camera cut, so that a cut never shows a fade.
5. **What shows.** A pane coming out from behind a corner shows the still for the delay of the query, about one to three pictures, and then fades to the live view. At 30 FPS that is up to 0.1 s plus the fade. If that is visible, widen the test with a slightly larger proxy of the pane, depth test on and all writes off, so the answer comes before the glass does.
6. **Cost, estimated.** One query pair and one poll per picture, a few microseconds on the render thread, while the pane is in view. Accept the change only if a visible pane loses less than 0.01 ms and a hidden pane gains most of the 0.19 and 0.22 ms. Measure input delay before and after, because this adds reads from the GPU.

Tests to write with it: no answer yet, late answers, a failed query, flicker between zero and a few samples, a reset with queries in flight, equal fade time at 30 and 1000 FPS.

### Repeat at SWAT_Response

Use the profile saved by setting texture detail and graphics quality to Highest in the main Video menu. Copy that profile for each launch. The game compares the saved graphics and texture groups byte for byte with its presets. The stock Highest profile has minimum and maximum shadow sizes of 32 and 1024, 2 shadow texels per pixel and OnlyStreamInTextures off. The Quality module overrides these in memory with 128, 2048, 3.5 and on. Writing those values to the INI by hand, or running a forced `setres`, can make both stock selectors show Medium on reopening. This does not reduce the four live values. Keep the reset profiles separate. Verify the preset again on the actual last profile used for measurements.

At 2560×1440 with the final renderer and HDR defaults, the front test used `@view -28500 2220 7280 -2350 6350` with Window glass set to Sharp. Order 0, 1, 2, 1, 2, 0, 2, 0, 1 gave three windows per mode of at least 10.2 s each with no missing frame numbers. Sharp restricts the enlarged front probe to the on-screen bounds of the known reader, keeping a filtering margin. Full renders the whole reflected view.

| Reflections | Average FPS | 1% low | Frame ms | GPU ms | Render thread ms | Probe GPU ms | Probe CPU ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Original | 736.9 | 621.3 | 1.3571 | 1.2030 | 0.8925 | 0.3661 | 0.4836 |
| Sharp | 751.2 | 574.3 | 1.3311 | 1.1582 | 0.7897 | 0.3338 | 0.4019 |
| Full | 710.6 | 551.3 | 1.4073 | 1.2521 | 0.8462 | 0.4241 | 0.4608 |

The 1% low on Sharp remains below Original. On the slowest 1%, GPU time stayed at 1.155 ms while the render thread grew to 0.967 ms, including 0.498 ms for the probe. Time outside the viewport grew from 0.541 to 0.774 ms. The worst Sharp interval was 2.046 ms at 24.626 s, frame 18606. None of 23,017 Sharp intervals exceeded 2.5 ms. The most common gaps were 6, 33 and 18 frames, with only 8, 7 and 6 occurrences.

Input delay in Original/Sharp/Sharp/Original order on this same build averaged 4.478 and 4.526 ms respectively, both with p95 of 5.129 ms. All 4,676 movements matched the renderer clock at +0x20. Earlier incomplete matches at +0x2A0 were discarded.

### Two reflections at the corner

The second series kept Reflections at Sharp, used the same view, order and duration, and changed only Window glass. The final shader for Mirror samples the linear capture once and rolls off sunlit highlights. Both earlier modes keep their original material paths. The three columns of timing below overlap. Each average and 1% low is the mean of three windows. No frame numbers were missing within any window.

| Window glass | Average FPS | 1% low | Frame ms | GPU ms | Render thread ms | Captures per frame |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Original | 736.0 | 546.6 | 1.3587 | 1.1866 | 0.8426 | 1 |
| Sharp | 731.0 | 560.1 | 1.3679 | 1.1983 | 0.8559 | 1 |
| Mirror | 630.1 | 484.5 | 1.5873 | 1.4169 | 1.0455 | 2 |

Sharp added 0.0117 ms on the GPU and 0.0133 ms on the render thread over Original. Mirror added another 0.2186 ms and 0.1896 ms over Sharp. Its individual 1% lows were 488.3, 481.2 and 484.0 FPS. Leave Window glass at Sharp by default. The worst intervals were 12.425 ms in Original (10.818 ms outside viewport rendering), 1.875 ms in Sharp and 3.594 ms in Mirror. Both the front Full and side Mirror runs had an outlier at 54.002 s, several seconds after the last setting change. Their causes remain uncertain.

In a moving approach from `@view -26100 1135 7100 -1850 12400 0 -145 0 0`, the first visible window capture was frame 4752. It took 1.491 ms overall, 1.018 ms on the GPU and 0.942 ms on the render thread. The medians before and after were 0.892 and 1.212 ms. None of the next 19 intervals was longer. The front reflection joined it on frame 12480 at 1.586 ms. The six still faces had taken 14.373 ms behind loading at level time 0.000 s. One approach cannot exclude a cold hitch elsewhere.

### Image and device checks

With HDR and high precision off, the front glass crop at (728,380), 1217×520, gave luma Laplacian standard deviations of 19.26, 36.30 and 36.40 for Original, Sharp and Full. Matching against Full found zero offset in each direction. Exposure was still settling across the three shots. Mean luma fell by 6.46 codes from Original to Sharp, while an uncovered wall fell by 7.43. Later, keeping Sharp on the front and switching Window glass through all three settings changed that front crop by only 0.30 codes. The monitor's animated video keeps running, so compare the underlying reflection of Faith separately.

The extra resolve at `0x18B8F90` used to swap the scene's read and write textures and whiten alternate frames. The new probe supplies a surface with no linked resolve texture and copies the resolved rectangle once. Two 40-frame moving captures at native pixel size showed no identical adjacent crops. Mean luma ranged from 212.08 to 212.48 on the front and 41.74 to 41.83 on the side. These short bursts were at 583 and 609 FPS with both mirrors active. They cannot exclude all shimmer or prove phase alignment at other rates.

In HDR, the side crop at (837,320), 816×715, had linear mean RGB (0.092, 0.126, 0.194) in Original, (0.091, 0.124, 0.192) in Sharp and (0.093, 0.127, 0.194) on returning to Mirror. At a different oblique SDR angle Mirror was darker than Sharp by 7.36 luma codes. It shows nearby geometry and keeps the authored sky beyond its range. It fades toward the authored sample near the edge. A missing capture uses the local still when available.

Windowed and fullscreen resets at 2560×1440 succeeded in play and pause with HDR on and off. A further HDR repeat in both states used the final window shader. The same renderer passed all twelve transitions. A separate issue showed up in the still image logs. During play the two release callbacks can discard the request to rebuild the six faces. The final change preserves a single retry for the same scene and site. Its duplicate callback and site change checks are offline only. Recheck the six-face log on a live unpaused reset.

Respawn, RestartLevel, travel to Factory and return to Edge each reached the ready marker. Minimum sampled free address space across these tests and resets was 1,473 MiB. No physical resolution change, complete campaign memory survey or display scan-out measurement was made.
