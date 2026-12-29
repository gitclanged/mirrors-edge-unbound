# Polished floors

`[Graphics] FloorReflections=1` lets some polished floors reflect objects visible in the current picture. Set it to `0` for the original shading (default). The switch is live. It uses the shared pre-fog effect hook. No textures or map data are installed.

## Which materials qualify

The survey checked the cooked material and instance exports, their `ReferencedTextures`, parent and texture overrides, and level references. Join the prefix in the first column to each exact object name in the second column with a dot. The code compares the whole path without regard to case. A material in this table can receive the effect only when the engine submits it in the opaque, directionally lightmapped static list.

| Package and group | Objects | Evidence in the shipped packages |
| --- | --- | --- |
| `P_SP01.BSPMaterials` | `M_SP01_FloorTexture_01`, `M_SP01_FloorTexture_02` | `CM_GenericIndoors`, specular colour and power, Escape office |
| `i_Office.BSPMaterials` | `MI_OfficeFloor_02`, `M_OfficeFloor_03` | `CM_Office_01` on the instance, `CM_GenericIndoors` and a specular map on 03, Escape office and plaza |
| `i_Mall.BSPMaterials` | `M_MallFloor_01`, `M_MallFloor_02` | `CM_GenericIndoors` and specular inputs, mall |
| `i_Mall.BSPMaterials` | `MI_MallFloor_06`, `MI_MallFloor_09`, `MI_MallFloor_10` | `CM_Mall_01` on the BSP instances, mall and Escape plaza |
| `P_SP09.BSPMaterials` | `M_LobbyFloor_01`, `M_LobbyFloor_03`, `M_LobbyFloor_04`, `M_LobbyFloor_04b`, `M_LobbyFloor_04c` | `CM_Generic_01` and specular inputs, Scraper lobby |
| `P_SP09.InstanceMats` | `M_LobbyFloor_02_Black`, `M_LobbyFloor_02_White` | `CM_GenericIndoors` and `CM_Generic_01` respectively, Scraper lobby |

There are 16 entries. The seven Scraper materials require BSP model components because several lobby props reuse these materials. Other entries also occur on static meshes. A package's physical material for footsteps and collision does not determine gloss. For instance, the mall has a polished tile with a concrete collision sound, tile normals and an indoor cube. Its yellow carpet is a different material. The drain, subway, ordinary concrete and translucent water were left out. The station captures had too little illuminated tile to judge.

## Drawing a reflection

The checked calls at 00CE6F91 and 00CE70C0 bracket the two world base passes. At 00CE15B0 the engine draws first. The module checks the proxy, owner and reverse link. The name cache uses all three full FNames so addresses may be reused after travel. The draw list belongs to one view. A different view, an enlarged mirror's nested draw or more than 256 batches cancels the effect. Switching it off stops collection and GPU work. The checked hooks stay installed to support the live switch.

* The pointer at static mesh offset 0xD8 comes from 101DC50. BBFBB0 copies the component and bounds from +0x0C and +0x2C in that primitive. Before saving any D3D state, test the bounds against a radius of 17.8 m, a height below the camera of 4.4 m and the camera's horizontal field of view. The shader also limits sideways displacement to 7.6 m. This leaves room for the guard and the base of the sculpture ahead while skipping distant tiles to the sides. All three limits fade smoothly. With no surviving draws, no floor targets are allocated or drawn. An occluded batch can still trigger the trace.
* Use the engine's resolved FP16 base colour with linear view Z in alpha. Only the split path makes its own copy. A half-size pass rejects non-floor depth slopes, reflects the eye ray around world up in view space and finds the first visible crossing in twelve projected steps plus four subdivisions. The source footprint widens with distance. Mismatched depth, long rays and hits near a screen edge reduce confidence. The original cube and baked lighting remain wherever confidence reaches zero.
* Filter premultiplied hits into a quarter-size target before drawing the original triangles with their own vertex shader, culling and depth equality. Clip W from TEXCOORD5 and screen derivatives reject walls. Only RGB changes. The original depth, alpha, coverage and later draws are preserved. Materials with verified normal bindings use the original texture at sampler 3, bound to sampler 2 during replay. The mall uses the packed second UV, the office and lobby use scaled first UVs. Tile joints slightly disturb the reflection. Materials without verified bindings use the geometric plane.
* The table in floor_reflections.cpp assigns grazing weights of 0.39 to 0.60 and a luminance limit to each material based on its cooked specular and cube inputs and the captured lighting. These are authored approximations. There is no reconstruction of individual specular terms. The weight falls with angle, distance and confidence. The luminance limit helps prevent a lone lamp reflection from overwhelming dark tiles.
* At 2560×1440, the half and quarter targets use 7.03 and 1.76 MiB in D3DPOOL_DEFAULT. The split path needs another 28.13 MiB. Targets are lazy and reused until a reset or size/device change. Reset drops targets, shaders and outstanding geometry references. The CPU retains a fixed name cache and a bounded draw list. The shipping code uses no readback, temporal history, random offsets or frame queue.

The source predates translucency and Faith's first-person body. Screen-space reflection cannot reveal hidden or offscreen surfaces. Narrow objects can disappear and depth discontinuities can leave gaps. The extra resolve path and full-chapter coverage remain unverified.

## Dark strip at the bottom of the office floor

The trace faded twice. It reduced confidence as the reflected object left the view and again as the floor tile approached an edge. That second fade followed the camera across the tiles. Its width was 6% of the picture, or 86.4 pixels at the bottom and 153.6 pixels at the sides of a 2560×1440 view.

Keep the smooth fade on the hit. A tile right at the bottom can still reflect a wall near the middle of the picture. A hit that actually leaves the picture still fades into the original shading.

That fade used to be 6% wide on every side. In a level view the hit stays in the tile's column and cannot leave sideways, yet the outer 153.6 pixels on the left and right of a 2560×1440 view darkened. Now the fade is as wide as the distance the hit moved from its tile on that axis, at most the old 6%. Looking down moves hits outwards. The ones that leave still end in a smooth fade.

The floor test compares heights five pixels apart. It usually looks down the picture to avoid crossing from the foot of a wall to the wall itself. When that would take the sample past the last texel centre, it looks up instead and reverses the signed slope. The tolerance uses the magnitude of the slope. Scene reads stay between the first and last texel centres of the view, including the colour taps around a hit. The filter and replay already sample separate view-sized textures with clamped addressing. Their taps and the tile-normal offset cannot pick up another view. The extra 24 units in `Reach` pad a world-space batch bound. The device guard disables scissoring.

### Isolating the fade

The two reported pictures at 13.5 and 15.5 seconds of the Ultra recording matched the office architecture at 12.575 and 14.575 seconds of level time. In a diagnostic build the original trace, the trace with just the tile fade removed, and the corrected trace ran on the same input in each frame. Multiplying the second result by the old tile fade reproduced the first to within 0.00049 in confidence across both FP16 targets. All interior floor samples outside the fade matched exactly. On the bottom trace row, mean confidence over the sampled floor was 0.00027 / 0.68287 / 0.67773 and 0.00030 / 0.74620 / 0.74620 respectively.

The camera was level in both shots. The reflected direction had Z equal to one. Neither its fade nor the distance, sideways or height limits reduced the surviving hits on that row. Median gloss there was 0.646 and 0.640. The gradual change in gloss with viewing angle stays.

`tests/floor_edge_test.cpp` compiles the real trace and draws a flat floor meeting a wall on a hidden D3D9 device. The view has unrelated depth and colour on all sides. The test checks the last rows, every column of a level view, hits that leave to either side with the camera down and two corner hits that project back into the picture. It covers horizontal fields of view of 75°, 90° and 120° at 4:3, 16:10, 16:9, 21:9 and 32:9. The original trace and the version with just the tile fade removed both failed the bottom-row check. The corrected trace passed.

Cost: none measurable. Whole Ultra flights at 2560×1440 in turns, corrected trace 599.4, 595.5 and 597.6 FPS (1 % low 394, 398 and 406), original trace 597.2 and 596.8 (397 and 403). In the office part, 6 to 15 s of the flight, 620, 611 and 615 against 614 and 611.

## First-corner flicker in ChaseFlyby

A draw between the base pass and fog sometimes left a constant depth bias of approximately −0.00001 (`0xb727c5ac`) on the device. Both polished floor batches had originally used zero, so the same triangles at the shifted depth failed `D3DCMP_EQUAL` and the green wall reflection blinked out as the camera turned.

Save the constant and slope-scaled bias with each batch. Reapply them with the indices and vertex constants, skipping redundant writes between consecutive batches. The same geometry state object restores the incoming bias after the effect. A failed read rejects the batch and a failed write skips the draw. The depth comparison, culling, selected materials, shaders and reflection strengths stay unchanged. No extra rendering pass or frame history is needed.

### Isolating the fault

The test compared the original floor effect from `7c75990`, floors off, a redistribution of the 12 depth probes and a softer floor-height cutoff. At 6.500 s the metal doorpost and green wall appeared for one frame on black tiles in all three enabled versions. The two batches were still submitted. No overflow occurred. The private test build replayed the same triangles and depth test into a separate draw-ID and clip-W target, sampled every four pixels on each axis.

During the 210 consecutive frames from 6.000 s up to 7.750 s, all 95 frames with a bias mismatch retained at most one sample across the two draws. Correcting the bias alone recovered 22,759 to 36,494 samples per affected frame. The slope term was zero throughout. Restoring all 256 vertex constants alone gave the same result as the broken replay. Correcting the other tested states together with the bias gave the same coverage as correcting the bias alone. Using a less-or-equal test with the inherited bias would have admitted 656 extra samples across the affected frames. All 115 frames with matching bias kept their original coverage.

### Repeat flight

These were diagnostic runs at 2560×1440 with DXVK, HDR on, MSAA and ambient occlusion off. The harness stored half-size 8-bit previews on consecutive 1/120 s simulation steps. Each of the three repeat flights captured 1,920 frames from 4.75 s to 20.75 s. The recorded views and projections matched across the runs. The direct flyby used its game clock, streamed parts and visible scene to verify loading. The first room had 20 visible parts before capture.

For each floor draw, visible world points were tracked over three frames using depth and the recorded cameras. The corrected mask provides common support so losing the original reflection cannot hide its own failure. Subtract the floors-off preview luma from each enabled preview. Count a pulse if the middle difference is at least 8 codes above both neighbours or at least 8 below both. The table includes only draw-frames with at least 100 matched samples. A coverage loss means less than 1% of the corrected footprint survived the original replay. At 6.500 s the two original draws covered 23,334 and 12,340 samples, with zero on both immediately adjacent frames. After correction their counts over those three frames were 23,731 / 23,334 / 22,944 and 11,865 / 12,340 / 12,844.

| First turn, 6.000–7.750 s | Matched samples | Original pulses | Corrected pulses | Original rate | Corrected rate |
| --- | ---: | ---: | ---: | ---: | ---: |
| Draw 1 | 2,764,031 | 62,333 | 116 | 2.255% | 0.004% |
| Draw 2 | 3,024,023 | 129,783 | 1,268 | 4.292% | 0.042% |

Each draw lost coverage on the same 95 frames. The corrected replay kept continuous coverage while visible. Across the wider 5–12 s window the pulse rates were 0.851% → 0.034% on draw 1 and 4.573% → 3.502% on draw 2. Glass fragments and combat events differ between launches, and the 8-bit preview can clip HDR highlights. The wider measurement includes those differences. It cannot isolate every remaining change to the reflection itself.

### Appearance and motion at the four reference views

In each fully streamed story level the private harness took three 2560×1440 SDR pictures at each of 20 yaw positions and 20 forward positions. Each group shows reflections off, the original effect and the correction. The simulation advanced very little within each group. The largest difference between the original and corrected cameras was under 0.009 world units, with the same rotation and projection. Forward motion came from holding W. In the atrium, a displaced observer followed the player's displacement and bob in the observer's heading. In the office the first attempt stalled during a streaming or input transition; it was discarded and repeated earlier in the run.

The first stills preserve the red sofa and window streaks in the lobby, the dark office tiles, the blue sign at the landing and the reflections beside the yellow carpet. The landing and atrium pairs were pixel-identical. No office pixel changed by more than 3 codes in any channel, and 0.078% of lobby pixels did. Compared to reflections off, 23.35%, 16.22%, 9.93% and 3.62% of pixels respectively changed by more than 3 codes.

The following rates use the same three-frame pulse test at full resolution with at least 24 matched samples per draw-frame. Each row combines only the tracked points on that draw. The table includes every draw with at least 10,000 samples in either motion. IDs are local to a scene. No large coverage loss recurred in these views. Motion, moving actors and small shifts between exposures can change individual pulse counts. The largest lobby draw showed a small increase while running.

| View and draw | Turn, original → corrected | Forward, original → corrected |
| --- | ---: | ---: |
| Lobby 1 | 0.110% → 0.111% | 0.102% → 0.127% |
| Lobby 15 | 0.081% → 0.118% | 0.890% → 0.660% |
| Lobby 23 | 0 → 0 | 0.019% → 0.024% |
| Office 5 | 0.028% → 0.028% | 0.030% → 0.032% |
| Office 11 | 0.172% → 0.172% | 0.102% → 0.106% |
| Landing 1 | 0.008% → 0.008% | 0.024% → 0.026% |
| Landing 3 | 0.032% → 0.032% | 0.046% → 0.042% |
| Atrium 1 | 0.013% → 0.012% | 0.008% → 0.010% |
| Atrium 2 | 0 → 0 | 0.005% → 0.010% |
| Atrium 3 | 0 → 0 | 0 → 0 |

### Timing on 7c75990

Four separate uncapped flights in original, corrected, corrected, original order ran without screenshots or mask readback. Across the first turn at 6.000–7.750 s, the two runs per version averaged 711.68 → 708.70 µs for the GPU frame, 75.40 → 78.05 µs for the pre-fog effects and 542.05 → 505.00 µs for render-thread scene work. These are means of run medians. Average FPS was 863.8 → 892.6, the 1% low was 401.7 → 473.5 and the 0.1% low was 329.3 → 455.0. The very short sample and differences between flights preclude a speedup claim. Across 5–12 s the GPU frame was 825.68 → 809.15 µs and pre-fog effects measured 79.85 µs in both versions.

For the four reference views each cell below reads **off / original / corrected**, using DXVK, HDR and 4× MSAA and switching the effect live after streaming completed. Each setting has three 10.2 s windows, beginning 0.25 s after the switch. The sequence was original, corrected, off, corrected, off, original, off, original, corrected. Average FPS is the mean of the window rates. Each low uses the reciprocal of the mean duration of the slowest fraction of frames in a window. The last three columns are means of window medians. A first run that timed every rendering pass exhausted the pass timestamp slots in the mall and atrium; it was discarded and all four locations were repeated with timestamps just for the viewport and effects. All 256,947 GPU records in this repeat were free of overflow, dropped, disjoint and abandoned queries.

| View | FPS | 1% low | 0.1% low | Mean ms | GPU frame µs | Pre-fog µs | Render scene µs |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Scraper lobby | 601.8 / 569.6 / 569.8 | 546.9 / 519.2 / 514.5 | 519.1 / 500.7 / 461.5 | 1.662 / 1.756 / 1.755 | 1502.4 / 1593.1 / 1594.1 | 211.0 / 310.3 / 310.4 | 986.7 / 998.7 / 1001.8 |
| Escape office | 709.3 / 673.2 / 671.8 | 628.6 / 597.8 / 587.0 | 600.6 / 570.3 / 499.6 | 1.410 / 1.486 / 1.488 | 1270.9 / 1330.9 / 1329.7 | 215.2 / 289.5 / 289.4 | 604.2 / 616.6 / 618.2 |
| Mall landing | 679.8 / 660.2 / 659.1 | 602.9 / 594.5 / 585.4 | 580.1 / 563.8 / 502.5 | 1.471 / 1.515 / 1.517 | 1323.1 / 1370.1 / 1371.4 | 237.8 / 298.1 / 297.8 | 741.4 / 752.6 / 751.8 |
| Mall atrium | 750.2 / 729.1 / 729.0 | 680.5 / 651.7 / 635.6 | 639.1 / 624.7 / 513.5 | 1.333 / 1.372 / 1.372 | 1192.3 / 1224.1 / 1223.9 | 238.3 / 293.1 / 293.1 | 749.9 / 759.1 / 760.2 |

The largest increase over the original effect was 1.32 µs for the GPU frame, 0.10 µs for pre-fog effects and 3.08 µs for render-thread scene time. The change fits the 30 µs GPU allowance. No draw, copy or shader instruction was added.

The two slowest frames in every location were at 54 and 108 s of level time. Both landed in corrected windows. The game logged a 2.5–3.8 ms search for unused objects at those times. The game-thread world timer accounts for most of the spike. The table keeps these frames. As a sensitivity check the same two relative intervals were also removed from **every** window in all three settings, 8.85–8.95 and 9.35–9.45 s after each switch. That leaves 10.0 s per window. In table order the 1% lows then changed from 519 → 517, 598 → 595, 594 → 592 and 652 → 647 between original and corrected. The 0.1% lows changed from 501 → 488, 570 → 563, 564 → 556 and 625 → 596. The schedule and small tail samples leave the effect on lows unresolved.

In separate alternating runs at 4× MSAA and HDR, mean SendInput-to-GPU completion time went from 6.012 to 6.019 ms in the lobby (1,896 → 1,898 samples, p95 6.774 → 6.772 ms) and 5.203 to 5.215 ms on the landing (1,900 → 1,895 samples, p95 5.870 → 5.874 ms). Three 4.85 s windows per version exclude the switches. The mean pickup times also rose by 0.006 and 0.013 ms respectively. These measurements exclude the physical mouse and display.

Both 2560×1440 device resets returned success, first windowed and then full screen. The player died and respawned with QuickRestart active. The level also reloaded explicitly and travelled from Escape to Mall. The independent recovery run had at least 1,554 MiB of virtual address space free at the sampled tour steps. The additional state is two DWORDs per stored batch, or 2 KiB across 256 slots, plus two DWORDs during restoration. No extra texture or query ships with the change. The test builds used private switches, a draw mask for pictures and separate timing runs. The release patch has no diagnostic switches. Keep the current opt-in default.

## Original verification on 2c74957

The floor tests cover component and material selection, proxy identity, bounds under rotated and asymmetric projections, invalid draw ranges, partial failures, retained references and projected reflection rays. The pictures and timing probes are confined to a local test build of 2c74957. All game checks used a loaded story checkpoint at 2560×1440 with DXVK, sharp glass and live mirrors enabled on the RX 7900 XTX and 7950X3D.

Resolved scene colour, linear depth, the view and projection, and the per-material mask with geometric facing and tangent normals were captured once. A hidden D3D9 device ran the shaders on those buffers. Reprojected yaw and an approximate display curve helped select the filter. Only actual game captures count below.

### Picture and motion

The lobby, Escape office and mall landing improved visibly at full size. In the lobby the red sofa, guard, column lights and blue sculpture leave softer shapes across the tile joints. The guard reads as a silhouette. The office divider and doorway are now visible on the floor. The blue sign and railing reflect in the mall landing. The fourth view, the lower mall atrium, is excluded from that count. Its narrow tile strips reflect the columns, but most of the view is carpet. The separate camera also showed some exposure drift.

Off and on were compared at near-frozen poses in SDR with high precision off and in scRGB HDR, at 1× and 4× MSAA. The first 4× SDR tour stopped producing frames for the capture script after the office yaw burst and skipped the mall landing. The same tour subsequently captured all lobby frames. The other three combinations completed for all four sites. The share of pixels changing by more than three codes in any channel was 23.64% in the lobby and 16.21% in the office at 4× SDR and 10.74% on the landing at 1× SDR. Mean linear luminance changed by less than 1% at all four sites in the 4× HDR pairs.

The motion comparison used 16 pairs of poses per burst. For each pose the off image was subtracted from the on image, using the mean luma in 2×2 blocks in the lower half. The metric counts deviations above 8/255 from the mean of the previous and following samples. It includes moving edges and disocclusions.

* The turn advanced by 46 rotator units per pose. The lobby measured 0.207% at 4× SDR, down from 0.303% in the earlier version. The new 1× SDR, 1× HDR and 4× HDR results were 0.201%, 0.210% and 0.204%.
* At 4× SDR a forward key press in the lobby produced a running burst between 432 and 480 units/s. The paired poses used short holds with 1/62 s between positions. The error rate was 0.194%. The full picture's error rate went from 15.51% off to 14.87% on. The corresponding turn figures were 11.53% and 11.20%.
* The Escape office turn measured 0.867% at 4× SDR and the mall landing 0.135% at 1× SDR. As a diagnostic, adjacent samples were reprojected using the yaw increment and bilinear filtering. The office fell to 0.043%, the landing to 0.007% and the lobby to 0.030%. This suggests that moving contours explain much of the difference. It cannot guarantee stability. No forward result is available for the office or landing. The atrium camera was locked. Rapid turns, full-speed combat and looking directly down remain untested.

### Timing and recovery

The instrumented 4× HDR runs alternated the live flag six times in one process per scene. Each setting averages three 10.2 s windows beginning 0.25 s after a switch. FPS is the reciprocal of mean frame time. Lows use the slowest 1% or 0.1% of frames in each window. GPU timestamps covered the whole viewport and the pre-fog effects span. The render thread timer covered the scene at CE6C80, including collection and replay. The last three columns use means of window medians. All pairs read off → on.

| View | FPS | 1% low | 0.1% low | Mean frame ms | GPU frame µs | GPU pre-fog µs | Render scene µs |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Scraper lobby | 603.81 → 573.46 | 525.78 → 515.41 | 489.51 → 474.96 | 1.656 → 1.744 | 1499.30 → 1589.00 | 208.07 → 305.17 | 994.45 → 1012.97 |
| Escape office | 708.50 → 671.40 | 604.65 → 595.89 | 519.38 → 524.21 | 1.411 → 1.489 | 1271.27 → 1335.30 | 214.13 → 290.37 | 605.53 → 616.30 |
| Mall landing | 677.27 → 656.72 | 599.78 → 581.22 | 570.77 → 522.07 | 1.477 → 1.523 | 1327.67 → 1373.57 | 240.20 → 293.63 | 758.30 → 767.47 |
| Mall atrium | 751.41 → 731.67 | 671.50 → 648.36 | 587.44 → 611.75 | 1.331 → 1.367 | 1183.43 → 1220.87 | 234.03 → 290.17 | 762.00 → 776.80 |
| Edge glass control | 911.56 → 912.92 | 772.41 → 780.09 | 690.93 → 725.89 | 1.097 → 1.095 | 960.50 → 960.10 | 202.67 → 202.60 | 340.37 → 342.57 |

The lobby used 28 floor batches instead of 64 in the earlier version. With the trace and filter that adds 30 draws and zero copies. The GPU pre-fog increase of 97.10 µs fits the 100 µs target. The render scene increased by **18.52 µs**, above the 15 µs target. A timer around just the replay and shaders reported about 9.7 µs of CPU work, excluding collection. The glass control had no extra draws or copies. The timing harness reported no dropped, disjoint or overflowed GPU samples.

Separate 4× HDR runs tracked injected mouse movements from SendInput to GPU completion. Each setting used three alternating 4.85 s measurement windows after excluding switch boundaries. The harness followed all 3,993 lobby and 3,992 mall events, including switch boundaries. The launcher sometimes recorded a focus change before opening the map. No measured interval lost foreground. These results exclude physical mouse and display latency.

| View | Samples | Mean ms | Median ms | p95 ms | Mean pickup ms |
| --- | --- | --- | --- | --- | --- |
| Lobby | 1896 → 1902 | 5.685 → 6.018 | 5.693 → 6.010 | 6.434 → 6.784 | 0.884 → 0.923 |
| Mall | 1895 → 1904 | 5.057 → 5.249 | 5.037 → 5.262 | 5.712 → 5.897 | 0.789 → 0.826 |

Both 2560×1440 windowed and full-screen resets succeeded. Floor rendering resumed after suicide, quick restart (0.9 ms texture wait), explicit level restart and travel to the mall. The Edge glass capture completed six faces, verified a facade shader and left an unsupported pair alone. The smallest sampled free virtual address space was 1,406 MiB. Nested mirrors and the largest chapter end to end were not measured separately.

**Keep FloorReflections off.** The lobby lost 5.0% of average FPS, the 0.1% low fell below 500 FPS with either setting, and the input-to-GPU delay increased by 0.33 ms in the lobby and 0.19 ms on the landing. The improvement in appearance does not meet the combined time and latency goals.
