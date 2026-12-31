# Reflections on flat glass

The dark flank at the left of the SWAT Response view is the bevel of `Edge_Pt2.StaticMeshActor_1196`. The mesh is `B_C_06.C_06_02.S_C_06_02_F`. LOD 0 section 3 (first index 4818, 128 triangles) uses `B_C_06.M_C_06_02`. Section 4, starting at 5202, is the large [live mirror](REFLECTIONS.md) facing the player. Its resolution setting is independent.

The cooked material lists the 32-pixel `M_GenericCubemaps.Outdoors.CM_GenericOutdoors`. The persistent map supplies a chapter texture through `WorldInfo.CubeMapOverride` (+0xC84). Edge uses `M_GenericCubemaps.SP01a.CM_SP01a`. The draw has lightmaps at s0–2, the C_06_02 normal, specular and diffuse at s3–5, then a 256² sRGB cube with nine levels at s6. Both the live WorldInfo and the texture tracked at s6 gave the names in the table below. `CM_Office_01` is 512² and belongs to an office floor, `CM_GenericIndoors` is 128², and `CM_Elevator_01` is 256² with sRGB disabled.

## Survey

The cooked PC survey covered 679 maps, 1,727 UPKs and 18 script packages. Of those maps 402 reference a cube. There are 80 distinct named cubes. The survey joined material texture references, parent chains and texture parameter values to LOD 0 mesh sections, including component material overrides. Of 5,571 material and constant instance names, 1,843 could read a cube and 1,380 occur as map exports. This is an upper bound on material candidates. A parent default, disabled branch or fallback may be unused. The world override is another reason to verify the actual draw.

The table counts slots on placed static mesh actors with locations, grouped by name. Map counts overlap. It omits BSP, actors without an explicit placement, skeletal draws, runtime swaps and 24 components without a resolved asset. The size estimate uses the longest local axis of each indexed section times actor scale. A wide section can contain several small windows. At 2560×1440 and the measured horizontal projection near 1, a front-facing span of 400 world units at distance 4,000 covers about 128 pixels. A span of 2,048 at the same distance covers about 655. Obliquity, occlusion, component transforms and material masks can reduce the useful area.

| Surface family | Materials | Maps with placements | Slots | Span ≥400 | Span ≥2,048 | Treatment |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| Buildings | 263 | 107 | 4,713 | 4,419 | 4,245 | Use a local picture on the three verified bevels below. See [painted windows](#painted-windows) for the separate All buildings pass. Keep existing mirrors. |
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

`[Graphics] GlassReflections=3` puts the static city into supported windows with baked light. The city is not drawn a second time by the game. `tools/city` reads the player's own cooked maps once and writes one file for each map to `%LOCALAPPDATA%\Unbound\city` (`[Graphics] CityFolder`, default empty = `%LOCALAPPDATA%\Unbound\city`, `unbound.ini` only, restart required: a full path, or a folder beside the DLL, not a whole drive; `src/render/city_file.h` describes it). These files are made of game data and are never shipped.

`src/render/city_mirrors.cpp` follows the map and its streamed parts. A reader thread loads the file, the render thread hands over small pieces within a share of the picture time. Our renderer (`IUbCity`, `src/render/city_api.h`, patches `0007`, `0008`, `0011` and `0014` in `third_party/dxvk`) traces up to one ray per sample at half the picture height by default (`[Graphics] CityLines=0`, default `0` = half the picture height, or a positive line count capped at the picture height; `unbound.ini` only, restart required). `city_shader.cpp` exchanges the pixel program of glass between the base pass and the end of the lights. The city shows only once every visible part has arrived. Moving things, characters and water are not in it.

Because the city picture is applied to every lit surface that reads a cubemap by screen position and only the city's own walls block glass behind them, a streamed part that the game already draws (`LoadedLevel` present) before the city has finished uploading it and joining it into the renderer's tree has no walls in the picture. Its doors and metal could then show city glass behind them. `city_mirrors.cpp` now tracks already-drawn parts (`drawn`) and pending tree joins (`joining`) and withholds the city picture until every drawn part is finished and in the renderer's tree, logging how long it waited once resumed. This is a possible cause found in the code for a door showing city pictures; it is not proven in the game (tested offline in `tests/city_mirrors_test.cpp`).

There is no wait for the graphics card and no picture held back. A nested view of a live mirror keeps the stock glass. While waiting, or if a file or renderer is unavailable, the glass works as with 2 (Mirror). Once the city appears, the additional live capture stops. The original front mirror remains independent. The reader checks all tables at once and every piece against its sum before anybody uses it. One log line says what is wrong, and a file with a wrong piece is deleted so that `city.exe` makes it anew at the next start.

The root `build.bat` makes the 64-bit `city.exe` beside the 32-bit `dinput8.dll`. The [installer](../INSTALL.md) includes both and the renderer. Choose **Video → Unbound → World → Window glass → All buildings**. In the main menu you can select the option before entering a level. Preparation starts only in a level with a compatible renderer. A preview can prepare that level alone. Save Settings to prepare all maps, starting with the current one. Selecting another value stops preparation. The glass shows the city as soon as its data arrives. You can keep playing and check the description again at any time.

The Window glass description shows the current map number, progress and errors. It tells you when this level or all maps are ready. Each new map needs at least 2 GiB free to start. The complete set of 34 maps takes about 4.5 GB with Windows compression or 11 GB without it. Preparing all of them on eight processors took 292 s. If space runs low, free some. The next map tries again. If `city.exe` is missing, run Repair. For other failures, check `unbound.log` and the cache's `prepare.log`.

The tool gets up to eight processors the game does not use. If the game uses all of them, it gets only the first one, which the frame's threads avoid. Its eight threads on the game's own eight cores halved the frame rate even at idle priority, because a thread the picture waits for stood behind one of them for a whole time slice of Windows. Flight at 2560×1440 with All buildings on eight cores while a map is prepared, two runs each: 965 FPS on average with the tool on other cores (1 % low 660, longest frame 5.4 ms), 511 with eight threads on the same cores (1 % low 30, longest frame 64 ms), 972 on a single one of them (1 % low 620 to 723, longest frame 2.2 to 5.4 ms).

One background thread launches the tool and reads its progress over a pipe. Windows assigns the tool to a job during process creation so it ends with the game. Only completed files acquire their final names. The next launch checks the source records, skips current maps and removes recognised interrupted writes. A file of yours that has the name of a map stays, and that map counts as failed. The menu reads a snapshot only while showing the description. No status checks run during gameplay. When the renderer refuses a request the glass falls back to Mirror until you select All buildings again or enter another map. Streaming another part of the same map does not restart a refused request.

For short lab runs, set `UNBOUND_Graphics_CityFolder` to a private empty directory and `UNBOUND_Harness_CityMaps` to 1 or 2. Set `UNBOUND_Harness_CityFreeMiB` to 1 to exercise the disk warning without consuming space. This can only lower the reported free space. `UNBOUND_Harness_CityTimes=1` reports the start time and duration of each Clear in the mod, including whether the renderer reported a pending join.

Before these changes the Escape flight averaged 958.4 FPS with Sharp and 703.3 FPS with All buildings (1% lows of 609 and 446). This used 2560×1440 with 720 ray lines, seconds 1–59 of the level and three alternating runs per mode. Five views over the roofs of Edge, two runs each, 1116.0 and 738.1, and input delay in the flight, one run each, 3.50 and 4.28 ms, both before the rays moved behind the depth pass. Video memory of the city 514 MiB (Edge) to 848 MiB (Scraper). The rays run in front of the base pass, behind the depth pass and its visibility tests. In front of both they delayed the answers of those tests, `waits.cpp` waited for them in every second picture, and long and short pictures took turns (1 % low 373 in two flights, the average the same).

Two base pass calls and the entry of CE4850 have several users. They register with `RegisterBasePass` and `ub::beforeCaptures` in `effects.h`. Nobody else may patch CE6F91, CE70C0 or CE811B. The arms module compares the bytes around CE811B.

## Painted windows

Some large walls never sampled a cube. The old city pass had no reflection lookup to replace on those walls. Even the SP01 vista materials named `cubemap` use ordinary 2D pictures in the resolved graph. The SP02 material with a similar name does read a cube.

**Inventory.** On the installed PC data, `tools/city/facades.cpp` opened 679 `.me1` packages, read upright sections of placed static meshes with material overrides and included the built BSP. Of 2,369 distinct materials, 1,326 had no cube, including props and interiors. Five export reads failed, in `convoy_p` (1423), `mall_bac` (3153), `subway_nxtplat` (6599) and `subway_sky` (39, 40). The table covers the identified window candidates in B_ buildings, backdrops and related materials. Runtime substitutions, skeletal actors, failed or unresolved placements and unrecognised pictures remain possible gaps.

Count each (level part, actor, mesh) once per material. A wall may have several materials. The map column lists story packages that reference the part. Trials reuse many of these same placements. **Wall** estimates the largest possible section in thousands of pixels at 2560×1440 with a horizontal 90° view. Use the area within 30° of vertical, multiplied by `(1280 / distance in cm)²`, capped at the screen. Distance runs from a player start or checkpoint in the same persistent map to the centre of the largest upright triangle. This front-on estimate includes opaque wall and ignores occlusion and streaming. The route sample below uses the actual masks and CPU visibility in three maps. The two estimates answer different questions.

| Material | Story maps | Placements | Wall (kpx) | Pictures (pixels) | Separation |
| --- | --- | ---: | ---: | --- | --- |
| `B_Vista.SP01.MI_Vista_Buildings_Cubemap_Escape` | Escape | 4 | 2,542 | 2048² diffuse and specular | Measured strips and grids of `T_Vista_2_S`, with the Escape colour texture. |
| `B_BD_Skyscrapers.BD_Skyscraper_05.M_BDS05_04` | Convoy, Cranes, Edge, Escape, Factory, Mall, Subway | 17 | 3,686 | 1024² | Blue panes in two bands of `T_BD_10_04_DA`. Skip the lower entrance and railings. |
| `B_Vista.SP01.M_Vista_Buildings_Cubemap` | Edge, Escape | 14 | 2,456 | 2048² diffuse and specular | Measured strips and grids of `T_Vista_2_S`. Exclude sky, ground, vehicles and lettering. |
| `B_BD_Residential.BD_Residential_01.M_BDR01_01` | all ten below | 54 | 652 | 512×1024 | Pale blue upper windows of `T_BD_01_01_DA`, second UV set. Skip lower shutters. |
| `B_BD_Commercial.BD_Commercial_06.M_BD_20_03` | all ten below | 41 | 655 | 512×1024 | Only the short blue strip at top left in `T_BD_20_03_DA`. Check cutout alpha. |
| `B_BD_Skyscrapers.BD_Skyscraper_03.M_BDS03_03` | all ten except Stormdrain | 14 | 3,686 | 1024×256 | Narrow blue-grey strip between the braces and shaft. |

The ten are Convoy, Cranes, Edge, Escape, Factory, Mall, Scraper, Stormdrain, Subway and Tutorial. The trial references are Cranes A01, B01, B02, C01, D01, Edge A01, Escape A01, B01 and Mall A01 for all four BD rows. Add Convoy A01, A02, B01, B02 for the two skyscrapers and residential. Add Scraper A01 and Stormdrain A02 for residential and commercial. Add Scraper A01 for skyscraper 03 and Tutorial A01, A02, A03 for commercial and skyscraper 03. The vistas occur in the Edge and Escape trials of their respective maps. The R06 storefront occurs in Stormdrain A02.

### Which windows cover the most screen area

A cube sample alone missed an important distinction. Some visible towers already received a city ray, but the final material hardly showed the picture. In Edge view 03 the round tower uses `M_BDS01_03`, the banded slab and three-part panes use the Skyscraper 05 family, and the background includes Skyscraper 06 and SP01. View 06 includes `M_C_03_Facade` and Commercial 03 `M_BD_17_01`. View 08 includes `M_BDR04_01`. View 09 uses the SP01 vista on both towers. View 10 includes Skyscraper 08 at the left and the SP01 vista at the horizon.

The review used contact sheets of all 1,630 distinct texture inputs and larger copies of the facade maps. [The rules](../../tools/city/window_maps.inc) name each material, picture, size, UV set, cell boundaries, repeats and gain. The 121 materials share 85 measured layouts. There are 6 entries without a cube and 115 with one. Each produced a nonempty mask in the offline texture check. Only an exact match can add light. A particular placement still needs enough surface area, matching UVs and baked light. The tool produced 5 painted and 46 additional cube masks on Edge, 6 and 53 on Escape, 2 and 52 on Stormdrain.

**Route sample.** Use `window_area` with all level parts present. Trace four horizontal 90° views per player start or checkpoint and add 109 Escape flight views every half second from 0 through 54 s. Count the nearest visible wall within about 14° of vertical at the centre of each 5×5 block of a 1920×1080 view. For this ranking count the entire visible material, including frames. Take the B_ packages and the facade, storefront, slanted building, STBuildings, building cover, window plug and connecting bridge families. Each view has equal weight. For the Escape views use the Camera and Target tracks in the reproduction notes below. A sample represents 25 screen pixels in one view. These estimates account for occlusion. They do not weight views by play time.

| Rank | Facade without a cube | Samples | What the texture shows |
| ---: | --- | ---: | --- |
| 1 | `M_C_06_03` | 620,021 | Concrete panels and a vent. |
| 2 | `M_C_06_01` | 352,089 | Louvres and concrete. Glass is on 02. |
| 3 | `M_SP01BldCover_01` | 143,717 | Concrete trim. |
| 4 | `M_SP01_SlntdBld_10` | 104,539 | Cladding. The windows use 11 and 12. |
| 5 | `M_SP01BldCover_02` | 103,115 | Ribbed cover. |
| 6 | `M_RooftopPropsCluster` | 98,723 | Roof equipment. |
| 7 | `SP01.MI_Vista_Buildings_Cubemap_Escape` | 50,430 | **Added** from the specular map. |
| 8 | `M_BDR01_01` | 41,657 | **Added** upper panes only. |
| 9 | `M_BD_Skyscraper_14_01` | 36,155 | Open scaffolding. |
| 10 | `SP01.M_Vista_Buildings_Cubemap` | 33,392 | **Added** from the specular map. |
| 11 | `M_BDR04_04` | 11,565 | Blank wall and seams. |
| 12 | `M_BDS03_03` | 9,734 | **Added** the window strip beside the braces. |
| 13 | `M_BDS05_04` | 8,781 | **Added** two bands above the entrance. |
| 14 | `M_SP01StBuildings_03` | 5,530 | Concrete. |
| 15 | `SP01.MI_Vista_Buildings` | 5,516 | Glow composite without a separate pane map. |
| 16 | `M_BD_20_03` | 4,583 | **Added** the blue shop lights. |
| 17 | `M_BDR03_03` | 3,413 | Garage doors and rails. |
| 18 | `M_BDR02_04` | 3,265 | Vents. |
| 19 | `M_BDR05_03` | 3,262 | Closed shutters and fans. |
| 20 | `M_BDR03Alpha_03` | 2,786 | Perforated garage trim. |
| 21 | `M_BDR06_01` | 2,501 | Utility louvers. |
| 22 | `SP01.MI_Vista_Ground_Escape` | 2,170 | Ground portion of the atlas. |
| 23 | `M_R_06_Storefront_01_A` | 2,082 | None of its three meshes uses the window strip. |
| 24 | `M_SP01_SlntdBld_13` | 1,994 | Cladding. |
| 25 | `SP01.M_Vista_Buildings_Miller` | 1,464 | Unlit backdrop. |

The largest reviewed cube materials by the same measure are `M_C_06_02` (965,098), `M_C_03_Facade` (631,490), `M_BDR01_02` (323,643), `M_C_03_Storefront` (321,007) and `M_R_02_Facade_01` (267,739). Use the bars of the specular or colour picture to measure the grid once. On C06 the pane ends at a straight line above the vent. On Residential 01 the pale panels are glass and the dark recess stays outside. The mesh mirrors a half-pane at V = 214/1024. Give that join a full mask cell to prevent a line through the middle of the pane. The other large areas include the already reflective slanted tower and a glowing storefront colour variant.

**Pane area.** These are the largest single-view estimates in pixels after coverage and distance fade, before Fresnel. Zeros mean the sampled cameras missed the windows. View 07 below shows the commercial strip up close. CPU visibility and loaded parts can differ from the running game.

| Map | Views | Skyscraper 03 | Skyscraper 05 | SP01 vista | Escape vista | Residential 01 | Commercial 06 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Edge | 40 | 51 | 5,156 | 19,295 | absent | 7,196 | 0 |
| Escape | 169 | 2,300 | 3,187 | 10,286 | 21,508 | 45,040 | 16 |
| Stormdrain | 148 | absent | absent | absent | absent | 1,560 | 7 |

**Left alone.** The names below use the asset leaf and, for reused names, the package or group. Multiple counts in one row follow the material order. Distant emissive windows should keep their night lighting. An unlit shader, bloom pass, translucent surface or absent baked light is also outside this base-pass change.

| Material | Story maps | Placements | Wall (kpx) | Pictures (pixels) and reason |
| --- | --- | ---: | ---: | --- |
| `B_R_06.M_R_06_Storefront_01_A` | Mall, Stormdrain | 8 | 3,686 | 1024×2048 diffuse, 1024×256 detail, 512×1024 specular. Four bright rectangles at V 0.21–0.39, but the three placed meshes use other bands of UV1. |
| `B_RooftopPropsCluster.M_RooftopPropsCluster` | all ten and Boat | 607 | 3,686 | 2048² masked roof machinery. Coloured channels mix unrelated surfaces. |
| `SP09.M_SP09_City_New / Small / Glow`, `M_CityGlow3` | Scraper | 8 / 1 / 1 / 1 | 3,686 / 1,729 / 2 / 1 | 2048² lit skyline with noise, 512² layers and glow. Keep the painted lights at night. |
| `M_C_06_01 / 03`, `MI_C_06_03_Orange / Orange_Bounce` | Convoy, Cranes, Edge, Escape, Mall, Scraper, Subway, Tutorial | 98 / 105 / 6 / 2 | 3,686 / 3,686 / 473 / 3,474 | 1024×2048 louvres or vents, 512×1024 specular on 01. The single Edge `M_C_06_02_Reflection` (430 kpx) already has a live view. |
| `M_SP01_SlntdBld_10 / 13` | Edge, Escape | 7 / 3 | 3,686 / 1,493 | 1024² cladding and 512² dark surface. Glass is in other sections. |
| `M_SP01StBuildings_03 / 04`, `MI_SP01StBuildings_01 / 04_Yellow` | Escape | 15 / 3 / 2 / 2 | 2,485 / 845 / 68 / 89 | 1024² concrete and small tint tiles. |
| `SP01_HighriseConstruction.M_SP01_CeilingDetail_01` | Edge, Escape, Tutorial | 6 | 3,323 | 1024² fine stippling, no visible panes. |
| `SP08.M_SnipeBuildingWall / M_SP01StBuildings_03` | Convoy | 2 / 1 | 1,963 / 1,647 | 1024² blank concrete. |
| `SP09.M_SP09_ElevatorTower_02 / 02_Light` | Scraper | 11 / 11 | 1,295 / 26 | Two 1024² strips and cladding plus 512² light. Lift walls stay flat. |
| `M_BDR06_01 / 03` | Convoy, Cranes, Edge, Escape, Factory, Mall, Tutorial, also Scraper for 03 | 29 / 30 | 2,347 / 250 | 512×1024 louvres and 512² service panels, fans. |
| `P_SP01` and `I_Office.M_OfficeWindows_01` | Escape and Cranes, Edge, Factory, Mall, Scraper, Subway | 133 / 73 | 2,222 / 1,056 | 512² translucent office panes. |
| `M_BDR04_04` | all ten except Factory | 36 | 1,492 | 512×1024 blank panels. |
| `M_SP01BldCover_02 / 01` | Convoy, Escape | 3 / 3 | 1,204 / 879 | 1024² concrete with 512×256 ribs or tint. |
| `P_Generic.Windows.M_WindowPlug_01` | all ten except Cranes | 142 | 1,025 | 512×1024 boarding. |
| `M_WindowConstruction_03 / 04` | Convoy, Mall | 4 / 2 | 848 / 457 | 512² and 1024² construction panels. |
| `M_BDR05_03` | Convoy, Cranes, Escape, Mall, Stormdrain, Tutorial | 20 | 780 | 512×1024 closed shutters and fans. |
| `M_ElevatorVistaWindowsMasked_01` | Scraper | 1 | 682 | 512² unlit shaft backdrop. |
| `M_BDR03Alpha_03 / M_BDR03_03` | Convoy, Cranes, Edge, Escape, Factory, Stormdrain / Convoy, Edge, Escape, Mall | 19 / 17 | 679 / 284 | 512×1024 garage, rails and holes. |
| `M_WindowCover_02 / 01 / HalfLight_01`, `MI_WindowCover_HalfLight_02` | Factory, also Subway for HalfLight 01 | 6 / 5 / 9 / 2 | 633 / 163 / 293 / 44 | 2048² frosted cover, including translucent variants. |
| `M_BD_Skyscraper_14_01` | Edge, Escape, Mall, Stormdrain, Tutorial | 8 | 430 | 512² exposed scaffolding. |
| `M_BDR02_04` | all ten except Scraper and Tutorial | 35 | 266 | 512² vents and trim. |
| `M_SP08_BuildingConnectingBridge_01` | Convoy, Escape | 26 | 352 | 1024×2048 perforated panels and 256×512 trim. |
| `SP04.M_Vista_Distance` | Subway | 3 | 117 | 1024×128 skyline cutout. The horizon cutout has no separate pane signal. |
| `M_BDS08_03` | Cranes, Edge, Escape, Factory, Mall, Scraper, Stormdrain | 17 | 85 | 512×1024 plates. |
| `SP03 / SP01.M_Vista_Buildings_Miller`, `SP01.MI_Vista_Buildings` | Cranes / Edge / Escape | 1 each | 58 / 53 / 49 | 2048² panorama plus 64² layer. Unlit Miller variants, no separate reliable pane mask on the composite. |
| `M_FakeLit_Windows_SP07`, `M_Light_FactoryFakeWindowBloom_01` | Boat / Factory | 33 / 4 | 50 / 88 | Unlit constant colour and 512² bloom. |
| `SP06 / SP04 / SP00.M_Vista_Buildings` | Factory / Subway / Tutorial | 1 each | 34 / 33 / 15 | 2048² unlit backdrop, some with 64² layer. |

### Coverage and light

Painted ads, horizon cards, roofs and mechanical props get no general rectangle or brightness test. The tool requires the material, sampled texture path, size, coordinate scale and UV set to agree. It excludes unlit, unresolved, glowing and translucent materials and moving paint. The player’s tool integrates the area of half-open rectangles in atlas texels. One mask texel covers the edge, with another texel of falloff from bilinear sampling. The outline is independent of colour, dirt and shading. Use a 256² mask for ordinary windows. The 2048² vista atlas has bars only a few texels apart. Give it 1792² effective samples in an 8×8 array of 256² tiles, each with a 16-texel border from its neighbours. The panorama costs 5.33 MiB including mips. Clamp the derivatives on those tiles to stay inside their borders. The regular cube mask uses maxima and its sampler starts at mip 2, keeping the original 64² guard. On reviewed cubes the next layer or group of layers stores pane area. Both kinds of extra light require baked lighting and upright geometry (`abs(normal.z) < 0.2`). Other parts of the mesh still occlude the city.

The raster pass samples area with trilinear filtering. Each mip stores mean area. For narrow rows, estimate typical pane width and height from the rectangles, weighted by glass area. For each axis below four texels in the selected mip, fade toward a local 1∶2∶1 mean, reaching it at one texel. Write each filtered mip separately to avoid compounding the blur. At flat angles the texture gradients pick a smaller mip earlier. The mask includes a 90–100% gain per material. The screen stores a 24-bit plane index, two flags and six bits of filtered coverage. Only player-generated city files contain any masks.

**Shader selection.** Match the parent material's static parameters and material ID in the PC SM3 reference cache to the baked texture and vertex base passes. The two SP01 vistas share a set. `city_shader.cpp` checks the whole program hash, terminal RGB multiply-add, alpha move and free sampler 15. Cube programs also need the existing baked-light rule. Other cubes keep the ordinary lookup. Unknown paint programs and full samplers keep the game's output.

FP16 picture alpha between zero and one replaces the cube as before. Negative alpha carries painted glass. The part above one strengthens a reviewed cube. This lets walls on the same shader keep their original output. At full coverage the extra blend is `0.30 + 0.48 (1 − |N·V|)²`, about 34% at 45° and 78% at grazing incidence. Split the base pass between the original lit HDR result and the reflected colour. Leave alpha alone. The painted dark can brighten and the remaining interior light keeps its HDR range. The painted path never expands onto adjacent walls or fills a missing ray from unrelated planes.

The traced image uses the player's sky and clouds. For sky rays on reviewed glass, use the colour in the reflected direction and reduce all three channels together if they would clip. This preserves the colour ratios through the ray encoding. Geometry keeps a little haze and a blue tint for contrast. The final mixture still includes the underlying lit material.

**Compatibility.** Ship `0014-windows.patch` in the renderer build alongside the matching mod and `city.exe`. IUbCity is version 6, packs and offline scenes are version 5 and the preparation revision is 13. The shared `tools/city/city_version.h` also supplies the helper’s RCDATA record. The DLL checks that record on the worker and holds the file against modification through launch. With an old or unknown helper the DLL logs once and keeps its current map. A new helper serializes pack jobs and checks the destination again before each rename. It refuses a higher pack version or a higher tool revision in the current format. An old standalone binary cannot enforce that rule. A renderer mismatch leaves Mirror available. Older packs fail the freshness check but retain the recognised tag. Background preparation replaces them only once a complete new file is ready. The normal reader keeps running without waiting.

## Uneven glass and distance

Tune `UB_PANE_TILT`, `UB_PANE_BOW`, `UB_PANE_WAVE` and `UB_PANE_CM` together in `src/render/city_shader.h`. Rebuild the mod and its shaders. The renderer gets the same values through `UbCityView`. A wall often has no geometry for individual panes. Use a 180 cm grid in fixed world coordinates on the canonical plane. Cell tilt and bow ease to zero at the joins. A longer wave crosses the joins. Only the outgoing direction changes. Intersection, depth and history use the flat plane. Sharp samples its local cube with the changed direction. Mirror projects the difference into its live crop. The original front captures use the game's own material to show their picture. See [Planar reflections](REFLECTIONS.md).

All buildings separates the pane outline from the reflected light. Keep full screen resolution for the outline. At near-normal incidence on windows, fade out the odd ray columns between 2 and 4 m. At a cosine below 0.5 this early reduction disappears. At 0.7 or more, the two even columns and the original middle sample provide a continuous transition between full and half density. Keep the original texture footprint and the history for nearby objects. If the even neighbour is on another plane, keep the isolated ray.

Soften from 60 to 132 m head on. At a grazing angle the range shortens to 36–58 m. Widen the reflected footprint up to threefold. As the odd rows drop out, reconstruct light from a 3×3 quadratic B-spline over the remaining even rays from the same plane. Those rays move back to their centres as the spatial filter takes over from temporal reconstruction. The far path uses a quarter of the rays on broad glass. Preserve the skyline until the fade at 320–640 cm per pixel. Other surfaces retain their checkerboard, distance function and 40–80 cm per pixel fade.

## Reproduce the checks

Keep the generated files local. Use a read-only `CookedPC` source, an empty scratch directory and a 64-bit developer shell. Here `%COOKED%` points to the installed `TdGame\CookedPC` directory.

```bat
call build.bat build_w
call tools\city\build.bat facades build
call tools\city\build.bat window_area build
call tools\city\build.bat preview build
call tools\city\build.bat pane_check build
build\facades.exe "%COOKED%" build\survey
build_w\city.exe "%COOKED%" build\edge.city edge_p
build\window_area.exe build\edge.city edge_p build\survey\starts.tsv
build\pane_check.exe "%COOKED%" build\edge.city 20000
set UNBOUND_SHADER_OFFLINE=1
set "UNBOUND_SHADERS=%COOKED%\RefShaderCache-PC-D3D-SM3.upk"
call test.bat city_glass_test city_tool_test city_files_test city_shader_test city_process_test
```

`facades` writes the material list (flags and texture IDs, sizes and paths), upright sections (part, mesh, actor, material, light type, area, triangle centre and normal) and streaming references and start positions. Append `pictures` to export local review copies of all distinct input textures. Repeat the area and mask checks on Escape and Stormdrain. Pass a fourth argument to `window_area` to append a file of extra preview cameras. `pane_check` exercises the existing cube formulas. The synthetic tests exercise trim, UV changes, mips, tile seams, wrong textures and missing light. Check each four-connected component at 50% coverage against the perimeter of its bounding box, with filled centre, both sides at least two cells, and at most four missing corner cells. A hollow rim, saw teeth and a single notch all fail. Check the number and centre of every pane and known UV points on the affected buildings. The old thresholds failed this strict shape check on 120 of 121 inputs. Only `B_R_03.M_R_03_Storefront01` passed. This does not imply all 120 were rims. The new layouts pass on all 107,890 rectangles across all 121 inputs, counting reused layouts each time. The shader test checks tokens against the installed reference cache. Clear `UNBOUND_SHADER_OFFLINE` for the regular device tests.

**Offline findings.** Among 44,601 cached pixel programs, all 60 painted and 691 stronger cube base passes were present. Ten painted variants lack the vertex coordinate used by the ordinary cube heuristic. The peak equivalent angular shift in the synthetic grid was 5.252 pixels at the centre of a 2560×1440, 90° horizontal view. Across 0.36 mm centred on a grid join, the largest change was 0.00386 pixel. This tests the reflected direction. The visible edge displacement also depends on the distance to the reflected object. Distance and angle sweeps confirmed monotonic weights and 4, 2 and 1 rays per group of four on broad glass.

The original 64² cube guard matters. Starting those masks at 256² lost six samples in an earlier Edge test. In Stormdrain the original tool missed two points, 5 and 7 levels out of 255, on `B_R_05.M_R_05_Storefront_01` and `B_R_06.M_R_06_Facade_01`. On those two, scheduling rays from 2 levels instead of 4 caught both. Final `pane_check` runs at 20,000 points per masked cube material lost zero of 1,044,440 Edge, 1,269,119 Escape and 1,265,532 Stormdrain samples after cutouts. This checks scheduling. It does not establish that a new area mask follows every frame.

At 720 ray lines the 109 Escape cameras gave an estimated 30,280,557 candidate rays on the original city, 27,007,821 with threshold masks and 21,490,407 with measured panes. The 12–22 s and 35–45 s intervals gave 9,331,629 and 4,001,362 with the new layouts, down from 10,177,163 and 5,686,001. In Edge, 05-flats went from 501,145 to 429,096 despite filling the panel interiors. In 09-vista the count fell from 164,276 to 83,631. The offline estimate uses one centre per ray, the mask footprint at 2560×1440 and the same plane, instance and material for the even neighbour. It omits jitter, GPU reconstruction, the narrow-triangle test and all costs other than ray counts.

**In the running game.** Measured 2026-12-30 on a Radeon RX 7900 XTX at 2560×1440, before → after. Ultra Escape flight, two flights each: 591.3 and 588.6 → 590.0 and 586.7 FPS, 1% low 450.0 and 441.4 → 438.5 and 440.6. Frames, eight flights each in three rounds: 1126.2 → 1125.8 FPS on average, single flights 1116.1 to 1132.4 → 1110.1 to 1138.7. The new files were 0.8% slower in the first two rounds and 0.8% faster in the third, so this is the usual spread.

| Still view | FPS | Mean frame time |
| --- | ---: | ---: |
| 01-front | 542.8 → 538.9 | +0.013 ms |
| 02-bevel | 501.4 → 499.9 | +0.006 ms |
| 03-terrace | 775.2 → 734.1 | +0.072 ms |
| 04-tower | 674.1 → 636.1 | +0.088 ms |
| 05-flats | 799.8 → 666.7 | +0.250 ms |
| 06-oblique | 695.5 → 667.9 | +0.059 ms |
| 07-shops | 832.6 → 810.4 | +0.033 ms |
| 08-mid | 607.3 → 598.0 | +0.025 ms |
| 09-vista | 970.5 → 836.4 | +0.165 ms |
| 10-far | 678.6 → 668.5 | +0.022 ms |

Flicker: 120 pictures in a row at 120 per second, counting pixels that jump and jump back by more than 12 of 255 levels. 0.076% → 0.095% from second 20.8 and 2.679% → 2.688% from second 41.5. The start of the nine other chapters in four directions kept its frame rate, and the changes were in glass. Very distant towers reflected in 09-vista still have slightly blocky outlines. Input delay was not measured again.

**Visual check of the CPU pictures.** At 2560×1440, the share of pixels changing by ten or more display levels in at least one RGB channel was 8.77%, 61.30%, 16.41%, 9.51%, 33.45%, 24.93%, 4.74%, 21.75%, 24.41% and 11.39% in views 01–10. These differences include the bend and distance filter. In view 01 the broad front capture belongs to the game. In view 07 only a small strip of real panes is visible. Inspect the plain pairs first and then the absolute difference ×4. These CPU pictures approximate a single frame without the game's temporal reconstruction. Apply `(1 − exp(−1.3 × max(rgb, 0)))^(1/2.2)` to each channel before rounding to 8 bits.

Inspect these 860×420 crops at native resolution. The origin is the top left of the picture.

| View | Left | Top | Check |
| --- | ---: | ---: | --- |
| 02-bevel | 900 | 250 | Straight uninterrupted bands |
| 03-terrace | 1596 | 101 | Even reflections across the narrow rows on the left |
| 05-flats | 1450 | 149 | Light panel interiors reflect and dark recesses stay clear |
| 06-oblique | 1200 | 500 | Continuous upright bars and filled panes at bottom right |
| 09-vista | 1299 | 399 | Sky colour and soft silhouettes behind straight bars |

**In the game.** Use two builds with their matching Vulkan DLLs and private prepared folders. To prepare Edge with each build's `city.exe`, use `city.exe "%COOKED%" <private-folder> all edge_p current`. The comparison expects v4 before and v5 after. For the original city pass add `--before-version 2`. Run from a lab turn with no other game running, a fresh output directory and the same isolated lab profile for all three runs.

```bat
python tools\city\window_check.py --profile "%LAB_USER%" --out build\glass-run ^
  --before old\dinput8.dll old\d3d9.dll old\city ^
  --after build_w\dinput8.dll new\d3d9.dll new\city
```

The script uses `lab.launch` with isolated copies of the profile, checks `lab.ready`, foreground and the All buildings log, holds the world and waits for each view command. It records 1.25 seconds per view, then saves a BMP. `frames.csv` pairs each shot with average FPS, 1% low and mean and p99 frame times. The 120 s budget covers six Edge views (02, 03, 05, 06, 08, 09) across three launches, with glass off on the new build, then old 3 and new 3. A timeout or focus loss invalidates the run. Use `--list` to print the six commands offline. The short samples are for spotting problems. Repeat uncapped Ultra Escape ChaseFlyby runs at 2560×1440 with 720 ray lines, comparing seconds 1–59 on old and new 3. Check mean frame time against the 0.4 ms allowance, compare FPS, 1% low and input delay, repeat with Frames as a control and pan through the 30–180 m range to check motion and history. Inspect night lights in Scraper and verify flat floors, water and lift walls.

**Edge** `Edge_p?Loadcheckpoint=SWAT_Response?Game=TdGame.TdSPStoryGame`. Views 04–09 include inspection cameras away from the normal route. The game can have different streamed parts from the all-parts CPU scene. Check the loaded set if a building is absent.

| View | Command |
| --- | --- |
| 01-front | `@view -28500 2220 7280 -2350 6350` |
| 02-bevel | `@view -27646 1135 7100 -1850 12400` |
| 03-terrace | `@view 32208 -4811 15261 0 0` |
| 04-tower | `@view 76935 -23381 30400 1900 24576` |
| 05-flats | `@view 21990 17366 7026 0 32768` |
| 06-oblique | `@view 23290 20600 7724 -1500 -23250` |
| 07-shops | `@view -32687 11659 -3062 0 24576` |
| 08-mid | `@view -33850 2440 7100 1000 28960` |
| 09-vista | `@view -10600 183840 18641 0 25550` |
| 10-far | `@view -11295 -1929 6624 0 49152` |

For CPU pictures, convert pitch and yaw to radians with `π/32768`. Feed `preview` one line per view, `name x y z cos(p)cos(yaw) cos(p)sin(yaw) sin(p) 90`. Use the same v5 scene in both runs. The `previous` switch omits painted light and uses the old fade and plain normals. The `flat` switch isolates the warp by using new lighting with plain normals. Create the output folders first.

```bat
build\preview.exe build\edge.city build\before 2560 1440 1 previous < views.txt
build\preview.exe build\edge.city build\after 2560 1440 1 traced < views.txt
```

These additional 90° cameras follow the position and look-at target tracks of `Escape_R1_SPT` (Matinee `InterpData_0`, Camera and Target groups). Sample the cubic curves with tangents scaled by the time between keys. The seconds are track times. Camera shake, interpolation in the game and the start event may change the alignment. The roof and street views are Edge. The exit is Stormdrain. The last three cameras isolate the bend at 2560×1440 across two 38 cm steps.

```text
11-escape-150 1008.805 4365.090 12572.529 .045234 .911270 -.409317 90
12-escape-215 2257.140 8222.276 9135.357 .005320 .858461 -.512852 90
13-escape-355 9172.026 14639.241 6131.425 .590911 .445176 -.672787 90
14-escape-430 10661.653 18947.188 4389.963 .501090 .864829 -.031304 90
15-roof 32208 -4811 15261 .9 .45 -.12 90
16-street -36200 2800 7820 -.8 .58 -.49 90
17-exit 17624 3780 3870 1 0 .2 90
warp-1 -28438 1200 6880 .51 .86 .05 80
warp-2 -28400 1200 6880 .51 .86 .05 80
warp-3 -28362 1200 6880 .51 .86 .05 80
```

Raw RGB triples are little-endian floats. The local PNGs use the same display curve for both images, `(1−exp(−1.3 max(0,c)))^(1/2.2)`. The CPU tracer approximates the wider footprint and uses ray length for the near rim. It includes all parts and traces every pane sample. It omits live captures, GPU reconstruction, final game lighting and post-processing. Keep the previews, masks and review textures out of the distribution.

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
