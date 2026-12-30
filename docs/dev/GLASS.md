# Reflections on flat glass

The dark flank at the left of the SWAT Response view is the bevel of `Edge_Pt2.StaticMeshActor_1196`. The mesh is `B_C_06.C_06_02.S_C_06_02_F`. LOD 0 section 3 (first index 4818, 128 triangles) uses `B_C_06.M_C_06_02`. Section 4, starting at 5202, is the large [live mirror](REFLECTIONS.md) facing the player. Its resolution setting is independent.

The cooked material lists the 32-pixel `M_GenericCubemaps.Outdoors.CM_GenericOutdoors`. The persistent map supplies a chapter texture through `WorldInfo.CubeMapOverride` (+0xC84). Edge uses `M_GenericCubemaps.SP01a.CM_SP01a`. The draw has lightmaps at s0–2, the C_06_02 normal, specular and diffuse at s3–5, then a 256² sRGB cube with nine levels at s6. Both the live WorldInfo and the texture tracked at s6 gave the names in the table below. `CM_Office_01` is 512² and belongs to an office floor, `CM_GenericIndoors` is 128², and `CM_Elevator_01` is 256² with sRGB disabled.

## Survey

The cooked PC survey covered 679 maps, 1,727 UPKs and 18 script packages. Of those maps 402 reference a cube. There are 80 distinct named cubes. The survey joined material texture references, parent chains and texture parameter values to LOD 0 mesh sections, including component material overrides. Of 5,571 material and constant instance names, 1,843 could read a cube and 1,380 occur as map exports. This is an upper bound on material candidates. A parent default, disabled branch or fallback may be unused. The world override is another reason to verify the actual draw.

The table counts slots on placed static mesh actors with locations, grouped by name. Map counts overlap. It omits BSP, actors without an explicit placement, skeletal draws, runtime swaps and 24 components without a resolved asset. The size estimate uses the longest local axis of each indexed section times actor scale. A wide section can contain several small windows. At 2560×1440 and the measured horizontal projection near 1, a front-facing span of 400 world units at distance 4,000 covers about 128 pixels. A span of 2,048 at the same distance covers about 655. Obliquity, occlusion, component transforms and material masks can reduce the useful area.

| Surface family | Materials | Maps with placements | Slots | Span ≥400 | Span ≥2,048 | Treatment |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| Buildings | 263 | 107 | 4,713 | 4,419 | 4,245 | Use a local picture on the three verified bevels below. Keep distant facades, window strips painted into walls and existing mirrors. |
| Other glass and mirrors | 139 | 127 | 1,832 | 502 | 130 | A clear continuous wall could benefit after checking its geometry. Keep frosted office partitions, tinted railings, lamp covers and skylights. |
| Doors and gates | 54 | 215 | 5,461 | 600 | 361 | Keep. Much of the sample is hardware, frames, garage metal or moving doors. |
| Transport | 113 | 36 | 713 | 312 | 26 | Keep. Car windows are angled, often curved or moving, and share a draw. |
| Water | 25 | 11 | 57 | 57 | 33 | Keep the moving normal, sky and horizon cues on waterfalls, pools and vista water. |
| Interiors | 413 | 164 | 17,485 | 4,690 | 382 | Keep floors, ceiling frames, maintenance metal and pipes. |
| Lifts | 50 | 49 | 774 | 288 | 14 | Keep the authored cabin and shaft lighting. |
| Characters and equipment | 80 | 1 | 1 | 0 | 0 | Exclude eyes, teeth, visors, weapons and all skeletal draws. |
| Effects and interface | 64 | 6 | 58 | 16 | 2 | Exclude breakable panes, shards, decals, particles, HUD and UI. |
| Remaining props and materials | 642 | 260 | 29,192 | 6,539 | 543 | Keep the soft shine on vents, scaffolds, cables and other props. |
| All | 1,843 | 328 | 60,286 | 17,423 | 5,736 | 1,279 different placed meshes |

Examples that informed the cutoff include `P_SP03.M_OfficeWindows_02` (two slots, up to 5,875 units, a metal cube), `P_SP01.SP01_GlassWallFrosted_01.M_SP01_GlassWallFrosted_01` (35, 352), `i_Office.OfficeDoorFrame_02.M_OfficeForstedGlassMasked_01` (53, 405), `VH_Common.M_Windows_Solid_BoatPDeck` (74, 323), `VH_Truckbase_02.M_Windows_Solid` (67, 241), `B_Vista.Water.M_VistaWater` (one very large section), `CH_Celeste.MI_Celeste_Eyes` and `FX_GlassEffects.Materials.M_FX_OfficePaneBreakable_01`. The last material spans up to 5,108 units. Size alone would pick it incorrectly.

## Selected planes

The material alone has 162 placed slots on 12 meshes. Even the verified section contains several planes. Match the sublevel, section range, object transform and shader pair. Use the intersection with the bevel to select its 814-unit width, with a short fade at the edges. One probe covers the adjacent panes on this plane. Choose its height near the player's route and put it 64 units outside the wall. Its position is fixed in the level.

| Checkpoint | Part and actor | Centre at route height | Chapter cube | Surroundings used for parallax |
| --- | --- | --- | --- | --- |
| Edge, SWAT_Response | Edge_Pt2, 1196 | −27275, 2036, 7008 | SP01a | Opposite wall near y=936, west wall near x=−36462 |
| Cranes, SP03_Rooftop_02 | Cranes_Roof_Bac2, 28 | 34389, −8127, 6112 | SP03 | Far skyline, building near x=56540 |
| Mall, R2_Stretch_Checkpoint | Mall_R2_Bac, 67 | −18868, 5633, 4944 | SP05 | Commercial wall near y=1884, northern facade near y=10400 |

The proxy walls come from horizontal ray intersections with placed building triangles at the capture heights. The central outward rays meet geometry at approximately 1,112, 23,632 and 20,143 units respectively. A box cannot represent every roof, corner and occlusion. The Mall box favors the nearer walls on either side over the deep central gap. It is an approximation for movement near each window.

## Operation

`[Graphics] GlassReflections=0` keeps the original material. Starting in this mode takes no photograph. Switching off after a capture keeps the photo warm for previews until the scene changes or the device resets. `1` (default, live in Video) uses a local still. `2` requests one screen-aligned view from the mirror provider, falling back to the still on a missing picture. A build without that provider has a null stand-in. An unsupported surface or failed capture keeps the original.

Six linear 1024² FP16 faces with mipmaps take about 64 MiB in the default pool during capture. The load pass filters them into a linear RGBA8 contrast cube (32 MiB with mips) and releases the FP16 cube. Doubling the resolution would quadruple both pixel count and storage. Only one site is resident. There is no readback, system copy, external bake or disk cache. A disk cache would require invalidation for different streamed sets, materials and graphics options. The engine creates the private views in its capture phase, before the main view. They exclude skeletal meshes, dynamic primitive and decal lists, translucency, HUD and post effects. The normal view retains its lists and draw order.

At a verified material draw the module inserts a compiled fragment after the environment lookup in an in-memory copy of the game's shader. The mod ships only the new fragment. The original program still handles the masks, lighting, tint, fog, alpha and depth. The fragment reconstructs the view ray, intersects the window, reflects the ray and projects it against the local box. Trilinear cube filtering handles minification. This permutation has no separate roughness texture lookup at the environment sample. No other material is opted in by the name of its cube.

The still contributes local contrast relative to mip 6. A symmetric floor makes the gain approach one where both samples are black. Broad colour changes from the chapter cube remain visible. This avoids replacing tinted windows with fully reflective chrome. The first implementation did both samples in the material and added 0.0233 ms on the GPU in a close view of Edge. Doing the division during capture leaves one additional sample during play. The optional live provider supplies a cropped, screen-aligned linear picture and the material limits its contrast too.

## Loading, reset and fallback

All three checkpoint loads reached a complete, blocked tick at world time zero. The first renderer saw a world age under 0.1 ms, sometimes after the block flag had cleared. Capture on the first complete view during the opening 0.1 s, a blocked transition or pause. The three comparison runs took 18.78, 8.58 and 9.99 ms of CPU work for capture and filtering, well before the half-second readiness signal. Even a single face during play could cause a late frame. There is no recurring update. Switching on after a cold start in Original takes the first still at once once the site is streamed in.

Keep the result fixed while neighbouring parts come and go. A new view of the sky or a prop streamed in later cannot update the baked view. Retire the photo when the selected part leaves or the scene changes. A newly streamed site with no loading transition uses the original until capture is allowed. The shared effects reset callback releases the default-pool texture and shader references. After a reset, reconstruct the photo on the next eligible view. Viewports with scene buffers smaller than a face keep the original.

The indexed draw hook selects one section, checks the four transform rows and verifies the shader pair (FNV-1a 3773aaf5 / baa95438). Other passes including the observed 68e21f42 / bfde834e pair keep the stock program. The alternate program uses s14, pixel constants c32–38, relocated literals c48–63 and scratch r16–31. It restores the sampler, texture, constants and shader after the draw. A signature or byte mismatch leaves the stock path in place. Disable the module completely with `[Modules] GlassReflections=0`.

## All buildings at once

`[Graphics] GlassReflections=3` puts the static city into every window that carries baked light. The city is not drawn a second time by the game. `tools/city` reads the player's own cooked maps once and writes one file for each map to `%LOCALAPPDATA%\Unbound\city` (`[Graphics] CityFolder`, default empty = `%LOCALAPPDATA%\Unbound\city`, `unbound.ini` only, restart required: a full path, or a folder beside the DLL, not a whole drive; `src/render/city_file.h` describes it). These files are made of game data and are never shipped.

`src/render/city_mirrors.cpp` follows the map and its streamed parts. A reader thread loads the file, the render thread hands over small pieces within a share of the picture time. Our renderer (`IUbCity`, `src/render/city_api.h`, source `third_party/dxvk/0007-city.patch`) traces one ray for each pixel at half the picture height by default (`[Graphics] CityLines=0`, default `0` = half the picture height, or a positive line count capped at the picture height; `unbound.ini` only, restart required). `city_shader.cpp` exchanges the pixel program of glass between the base pass and the end of the lights. The city shows only once every visible part has arrived. Moving things, characters and water are not in it.

Because the city picture is applied to every lit surface that reads a cubemap by screen position and only the city's own walls block glass behind them, a streamed part that the game already draws (`LoadedLevel` present) before the city has finished uploading it and joining it into the renderer's tree has no walls in the picture. Its doors and metal could then show city glass behind them. `city_mirrors.cpp` now tracks already-drawn parts (`drawn`) and pending tree joins (`joining`) and withholds the city picture until every drawn part is finished and in the renderer's tree, logging how long it waited once resumed. This is a possible cause found in the code for a door showing city pictures; it is not proven in the game (tested offline in `tests/city_mirrors_test.cpp`).

There is no wait for the graphics card and no picture held back. A nested view of a live mirror keeps the stock glass. While waiting, or if a file or renderer is unavailable, the glass works as with 2 (Mirror). Once the city appears, the additional live capture stops. The original front mirror remains independent. The reader checks all tables at once and every piece against its sum before anybody uses it. One log line says what is wrong, and a file with a wrong piece is deleted so that `city.exe` makes it anew at the next start.

The root `build.bat` makes the 64-bit `city.exe` beside the 32-bit `dinput8.dll`. The [installer](../INSTALL.md) includes both and the renderer. Choose **Video → Unbound → World → Window glass → All buildings**. In the main menu you can select the option before entering a level. Preparation starts only in a level with a compatible renderer. A preview can prepare that level alone. Save Settings to prepare all maps, starting with the current one. Selecting another value stops preparation. The glass shows the city as soon as its data arrives. You can keep playing and check the description again at any time.

The Window glass description shows the current map number, progress and errors. It tells you when this level or all maps are ready. Each new map needs at least 2 GiB free to start. The complete set of 34 maps used about 4.4 GB with Windows compression or 10.6 GB without it. If space runs low, free some. The next map tries again. If `city.exe` is missing, run Repair. For other failures, check `unbound.log` and the cache's `prepare.log`.

The tool gets up to eight processors the game does not use. If the game uses all of them, it gets only the first one, which the frame's threads avoid. Its eight threads on the game's own eight cores halved the frame rate even at idle priority, because a thread the picture waits for stood behind one of them for a whole time slice of Windows. Flight at 2560×1440 with All buildings on eight cores while a map is prepared, two runs each: 965 FPS on average with the tool on other cores (1 % low 660, longest frame 5.4 ms), 511 with eight threads on the same cores (1 % low 30, longest frame 64 ms), 972 on a single one of them (1 % low 620 to 723, longest frame 2.2 to 5.4 ms).

One background thread launches the tool and reads its progress over a pipe. Windows assigns the tool to a job during process creation so it ends with the game. Only completed files acquire their final names. The next launch checks the source records, skips current maps and removes recognised interrupted writes. A file of yours that has the name of a map stays, and that map counts as failed. The menu reads a snapshot only while showing the description. No status checks run during gameplay. When the renderer refuses a request the glass falls back to Mirror until you select All buildings again or enter another map. Streaming another part of the same map does not restart a refused request.

For short lab runs, set `UNBOUND_Graphics_CityFolder` to a private empty directory and `UNBOUND_Harness_CityMaps` to 1 or 2. Set `UNBOUND_Harness_CityFreeMiB` to 1 to exercise the disk warning without consuming space. This can only lower the reported free space. `UNBOUND_Harness_CityTimes=1` reports the start time and duration of each Clear in the mod, including whether the renderer reported a pending join.

Measured at 2560×1440, 720 ray lines: flight, level time 1 to 59, three runs each in turns, 958.4 FPS with 1 and 703.3 with 3 (1 % low 609 and 446). Five views over the roofs of Edge, two runs each, 1116.0 and 738.1, and input delay in the flight, one run each, 3.50 and 4.28 ms, both before the rays moved behind the depth pass. Video memory of the city 514 MiB (Edge) to 848 MiB (Scraper). The rays run in front of the base pass, behind the depth pass and its visibility tests. In front of both they delayed the answers of those tests, `waits.cpp` waited for them in every second picture, and long and short pictures took turns (1 % low 373 in two flights, the average the same).

Two base pass calls and the entry of CE4850 have several users. They register with `RegisterBasePass` and `ub::beforeCaptures` in `effects.h`. Nobody else may patch CE6F91, CE70C0 or CE811B. The arms module compares the bytes around CE811B.

## Checks at 2560×1440

RX 7900 XTX, 7950X3D, DXVK final, scRGB HDR, FP16 backbuffer, Anti-Lag 2. The isolated test build included the live mirror provider under development, the GPU harness and a test-only bridge to the same preview callback as the menu. Only the still was enabled during timed comparisons. Every row uses the same fixed camera and fully loaded checkpoint in one process. Alternate Original and Still three times each, 10.3 s per window with settling time excluded. FPS comes from successive render-end timestamps. The 1% low is the reciprocal mean duration of the slowest 1%. Numbers are means of three windows. There were no missing frame IDs within any timed window. Each run dropped one query outside those windows.

| View | Average FPS 0 → 1 | 1% low FPS | Frame ms | GPU ms | Render thread ms | Extra GPU ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Edge, front mirror visible | 687.4 → 686.1 | 548.1 → 549.8 | 1.4550 → 1.4575 | 1.2885 → 1.2922 | 0.9130 → 0.9151 | +0.0037 |
| Edge, close | 1063.2 → 1040.2 | 806.2 → 790.3 | 0.9405 → 0.9613 | 0.7602 → 0.7737 | 0.3219 → 0.3196 | +0.0135 |
| Cranes, close | 1047.5 → 1026.7 | 761.0 → 783.4 | 0.9547 → 0.9740 | 0.7707 → 0.7820 | 0.3600 → 0.3566 | +0.0113 |
| Mall, close | 1056.9 → 1035.6 | 836.7 → 818.4 | 0.9462 → 0.9657 | 0.7711 → 0.7822 | 0.4244 → 0.4271 | +0.0111 |

Edge used `@view -28500 2220 7280 -2350 6350` and `@view -27646 1135 7100 -1850 12400`. The other close views were `@view 35289 -8498 6240 -1850 28784` and `@view -17967 5262 4950 -1850 28784`. The front mirror alone took 0.4554 ms of GPU time in both wide runs. Across all four scenes there were ten frame intervals over 2 ms in Original and six in Still. The longest were 6.29 and 6.24 ms respectively. The average GPU budget was met, but a hard guarantee on individual frames is unsupported.

The Edge close-up measured injected mouse movement to GPU completion. Both average and median were 3.24 ms in both modes. The 95th percentile went from 3.64 to 3.69 ms and the 99th from 3.82 to 3.83 ms. The test build fixed the harness clock at the renderer's real time (+0x28) after automatic discovery selected a spurious offset in an earlier run. All 1,039 and 1,043 events matched. This excludes display scanout.

SDR comparisons used HDR and HighPrecision off. The Edge flank shows individual windows and wall seams. Mall shows roof equipment and the skyline. Some shadows are deeper and the brightest panes still clip. Cranes has the weakest result, with stepping along the skyline at an oblique angle. In a 48-picture sideways pan across Edge, 448×512 at native resolution, the median fraction changing by more than eight luma codes was 0.57% in both modes and the 95th percentile was 0.61% in both. This short check cannot exclude shimmer on long traversals.

The photo survived death and respawn. RestartLevel and travel from Edge to Cranes each captured again. Both paused resets (windowed and fullscreen, same resolution) succeeded and rebuilt the cube. The first rebuild took 43.9 ms while paused. An earlier forced unpaused window change with players-only enabled failed with DXVK 8876086C in both Original and Still. At least 1,554 MiB of address space remained in the final test logs. No full campaign memory sweep or physical resolution change was performed.

The optional live provider in this test build produced a side view but could turn the existing front mirror white in Edge. Its later fix for the extra resolve was not in this test build. Recheck both mirrors together before enabling that provider. The standalone fallback returns the still.

## Pipes that were too shiny

The game asks for anisotropic filtering on every texture, also on the cubes that chrome and glass reflect. The Radeon driver for Direct3D 9 offers only linear filtering for cubes and
ignores the wish. DXVK carried it out with 16x and read the finest picture of the cube on curved pipes (size 0 instead of 4), so they mirrored far too sharply.
`third_party/dxvk/0006-cubes.patch` adds `d3d9.anisotropicCubes` to the renderer and switches it off for `MirrorsEdge.exe`.

201,515 chrome pixels at the same camera and exposure, compared with Windows' renderer: 9.79 of 255 off before (one in twenty by 59 or more), 0.51 after (one in twenty by 2 or more).
Six flights in turns, second 34 to 47: card 928 to 909 µs, render thread 766 to 765 µs, 925 to 941 FPS, 1 % low 630 to 627. The reflections of windows (still and live) keep their detail.
Open: a car in daylight was not compared.

## The live mirror with anti-aliasing

With 4X the resolve averaged the depth that the scene keeps in its alpha. One covered sample of four gave 500 instead of "a quarter", counted as fully covered, and houses got a dark outline. Before the resolve a pass now caps the alpha
of every sample at 2 (MIN), so it says 1 + coverage afterwards. Dark outline of the roof at Edge: 57.9 of 255 deep before, 22.6 after, 21.8 without anti-aliasing. Cost 0.024 ms on the card. A device that refuses the resolve
is asked once, before a second scene is drawn, and shows the still picture. Changing from Original to Sharp or Mirror in a loaded level now takes the still picture once (10 ms).

Edge, corner with the window, 2560x1440, HDR, ULTRA with 4X: Sharp 584 FPS, 1 % low 472; Mirror 533 and 433. Six trips Edge - Escape - Edge, four window changes and a death: nothing piles up.
Thin aerials still sparkle a little (0.092 % of the pixels, 0.067 % with Sharp). Not tested: a change of the resolution, two windows that want the second mirror at once (offline only).
