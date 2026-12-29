# Character models and textures

`[Graphics] CharacterModels=1` (default `1`, live in Video) gives Faith's third-person face, upper body and lower body the larger versions of the game's own shaded colour, normal and specular maps. It also adds a soft highlight to her hair and upgrades two small upper-body sections visible from first person, Celeste's cloth specular map and the standard Pursuit suit's specular map. `0` restores the stock textures and hair lighting. The live handler previews and reverts the value. To omit even the tracking and binding hooks, use `[Modules] CharacterModels=0` before starting the game.

## What fits

| Surface | Shipped D / N / S widths | Selected widths | Why |
|---|---|---|---|
| Faith, third-person face, upper and lower | 512 / 512 / 512 | 1024 / 2048 / 2048 | Same atlas on the posed cinematic character. Use the three `_C_shaded` colours with the existing generic materials. The 2048 unshaded colours rely on different cloth and skin shaders. |
| Faith, hair | Shared dummy maps and a black multiplier | 1024 / 1024 normal and specular | Add a soft highlight on the two opaque hair sections, preserving their original coverage. |
| Faith, first-person trunk | 512 / 512 / 512 | 1024 / 2048 / 2048 | Shares the upper material on 158 + 639 triangles. |
| Faith, first-person trousers and shoes | 2048 / 2048 / 2048 | Same | Already cinematic on 4,581 triangles. |
| Faith, first-person arms and glove | 2048 / 2048 / 1024 and 1024 / 1024 / 512 | Same | Already the best animated pair. Both use the skin SH parent `M_skinJocTest3_SH`. Keep the four roll morphs, CPU skinning and Smooth Arms. |
| Celeste, unmasked | 2048 / 2048 / 1024 cloth, 2048 / 2048 / 2048 skin | 2048 / 2048 / 2048 | The skin's larger `Celeste_Merged_S_2k` also covers the cloth. The masked pursuit character is a separate suit. |
| Standard Pursuit | 2048 / 2048 / 1024 | 2048 / 2048 / 2048 | The V2 package includes the original suit at higher resolution. Use `T_CopPursuit01_S` there, excluding the different `T_CopPursuit01_V2_S`. |
| Riot, Patrol PK | 2048 / 2048 / 1024 | Same | Riot 02 and 03 are separate uniform variants. Keep the 01 material and visor. |
| Kate, Miller, Ropeburn, Kreeg, SWAT and sniper | 2048 / 2048 / 2048 | Same | Already the finest matching animated assets. |
| Jacknife, Pope, Support and regular Patrol | 2048 / 2048 / 1024 | Same | No matching finer animated material found. Pope is already a fixed pose. Patrol heads have individual 1024 / 1024 / 512 sets. |

### What the packages show

The three Faith poses have 19,997 triangles each, the same as the skinned mesh. Comparing UV masks at 2048 square against `dualHair01`, intersection over union is 99.9995% for face, 99.9804% for arms, 99.9995% for lower and 99.9996% for upper cloth. Both small first-person trunk regions lie within the corresponding cinematic masks. Index order differs. No vertices are exchanged. The neck correction reads the atlas split on the skinned character.

`CINE_Female1p` is a single-root mesh with **581** triangles and no weapon socket. Its five sections cover arm, glove, upper skin, legs and shirt. The first two overlap 98.7% and 98.6% of their own rasterized UV coverage with the respective gameplay atlases at 512 square. The other three overlap 99.2%, 99.7% and 99.9% with their third-person counterparts. Its default materials include generic upper body and cloth. The ordinary 6,876-triangle upper body has 74 bones, 48 active, and separate arm and glove skin materials. Replacing it would lose articulation. The static glove with 6,892 triangles has no finger rig either.

The `TdPlayerPawn` third-person mesh has `bRenderInLiteMirror` and remains a shadow caster with `SetOwnerNoSeeWithShadow` in first person. A Factory monitor rendering that mesh can use the same bindings. There is no added screen pass in the reflection. Depth-only shadows have no new geometry or opacity. `TdMainMenu` has no embedded CH skeletal character. `Scraper_Heli_Spt` includes the cinematic skin, hair and head resources. Native cinematic material overrides, lashes, hair coverage, eyes and dummy maps stay intact. In particular, `CINE_Female1p` in a cutscene does not establish which overrides a track will apply.

A box reduction to 512 square over the relevant section UV mask gives mean absolute channel differences of 1.02, 5.96 and 2.80 out of 255 for the shaded head, upper and lower colours. Celeste cloth and original Pursuit specular differences are 1.26 and 1.54. Pursuit V2 has a difference of 15.57. Riot 02 and 03 differ by 26.93 and 25.23, with average changes of about −17 and −23. The latter replacements change the finish substantially. The 12,167-triangle Riot SK2 uses 80 bones and one section. The 11,738-triangle Riot SK uses 88 and has a distinct visor. Patrol Editor combines the head and uniform into one rig, unlike the modular gameplay body.

`AITemplate_Gunner` selects Support LowPoly, present in eight map packages. Both Support meshes have identical 88-bone reference skeletons. Their RightWeapon socket offsets differ, (2, 3.25, 4) on full and (0, −0.74, −3.69) on LowPoly. Retain the authored gunner. Normal Support already has the fine LOD. `AITemplate_PatrolCop1` names a missing Head_3. No invented fallback. Character Detail remains responsible for LOD distance, including attached heads.

No generated enlargement is included. The earlier local 2× glove filter changed average colour by only 0.189 out of 255 after reduction to a 256-square atlas. It sharpened compression and could emboss paint with the synthetic normal. No clear in-game case for that treatment on gloves, heads or highlights has been established.

## Implementation and checks

The reader accepts only the indexed PC 536/43 package, expected file length, full-chain CRC32, LZO block structure and DXT1 dimensions. The last three levels in the package are all stored as one 4×4 block. A missing or changed source leaves that map original. Nothing is written into the game directory. The 11 replacements and two additional hair chains total 25,865,048 bytes (24.67 MiB). Preparation and upload require at least 1,100 MiB of free address space. Only copies in D3DPOOL_DEFAULT persist. The operating driver may have additional allocations.

The creation calls at `00C04E4A` and `00C05157` supply the owning UTexture for initial and streamed resources. Require a matching full object path, class of texture wrapper, dimensions, mip count, DXT1, sRGB, compression and group. The destructor at `018B7A30` removes old identities. The checked binding at `018BA5CE` dispatches directly to the original SetTexture on an ordinary bind. A 4096-entry filter counts live candidate identities. Aliases still require exact pointer and device equality before changing the texture argument. The 11 substitutions preserve the sampler, shader, mesh, animation, sockets and physics. The lighting classifier gets the original material identity and texture flags for replacement normals. Projected captures remain eligible. The shared effects callback uploads the prepared maps at a scene boundary and releases them on reset. No changes to Present, input, simulation or render pacing.

### Neck and hair

The dotted blue line sits between two UV islands on the **same head colour map**, around v=0.828 and 0.923. On 17 front edges, with 16 bilinear samples per side and edge, the mean absolute RGB difference rose from 9.70 to 39.36 on a 0 to 255 scale. Just 1.5 texels inside, the latter fell to 4.64. The normal map difference went from 2.71 to 2.62 and specular from 1.56 to 2.34. The dark gutter bled into the edge of the larger shaded colour.

During preparation, read 21 pairs of UVs after checking the length and vertex-buffer CRC of CH_TKY_Crim_Fixer. Sample both interiors, blend to a common colour along the split, extend four texels into the gutter and refit the touched DXT1 blocks. Only the 1024 and 512 levels change. Mean differences across the same edges fell to 0.80 and 1.29 respectively. A different vertex buffer leaves the original head colour bound. No normals or material boundaries are blended.

A separate audit compared split edges to points just inside the islands on all changed surfaces. It covered 197 head, 255 upper cloth, 41 upper skin, 256 lower, 574 Celeste cloth and 964 Pursuit internal edge pairs, plus joins between sections. Thresholds alone also flag real features such as clothing edges. They cannot establish the absence of a visible seam.

The original hair light pass uses a zero RGB multiplier and shared dummy maps. Character Light rejects the unrecognized normal. The hook at `00BB93B0` checks the light pass, two exact index and vertex ranges, both shader hashes, the black material, sampler settings and additive render states. It reuses the skinned vertices and the game's light constants, sampling the matching cinematic normal and specular maps. Depth must be equal and only RGB is written. The original shader, textures and render states are restored immediately. No global substitution of a dummy map.

Each hair section also appears with a different pixel shader. Caching the matching vertex and pixel programs alone still left two bytecode checks per picture. The hook now remembers the last nonmatching pixel shader as well. It holds a reference to each cached program until replacement, reset or a change of setting. This prevents address reuse. A failed bytecode read leaves the cache alone and the game draws its original pass. The next encounter retries the read.

Run `test.bat` and optionally `build\tests\character_best_test.exe "<game>\TdGame\CookedPC\Characters"` to check the original replacement packages against independent top-mip checksums. The tests need no extracted assets.

## In-game checks

In-game captures used a temporary camera and setting control on base `53b7532`. The comparisons used a fixed camera and near-stopped simulation at 2560×1440, DXVK, HDR and high precision off. Hair and video playback can still move. The clearest differences are Faith's eye tattoo, shoulder tattoo, pores, hair, trouser pockets and shoe stitching. Smooth Arms and Character Detail remained enabled. The final integration on `8bdb90a` was checked offline.

* **Faith.** Checked front, sides, back, arm and glove, waist, legs, shoes and different camera distances in Edge A01. The blue row of dots is gone. For a picture-space check, use x=1150–1439 and y=1260–1334 of the close face view. In each column, take the largest absolute deviation of the RGB average from the two adjacent rows' mean. Averaged over columns this gave 18.56 levels before repair, 4.46 with original textures and 1.33 after repair. In a 350×186 patch across the top of her hair the original was flat 3/255 with Character Light either on or disabled as a module. Best averaged 24.9/255 with a standard deviation of 6.7. At extreme close range the old polygon edges are still visible.
* **Other seams.** Ten views of Celeste in the tutorial and six of a standard Pursuit cop in Factory covered the head, back and limbs. Their specular changes are subtle. Celeste's bright hair edges and stretched underarm patch are present in both settings. No comparable new dotted line was apparent. Coverage is limited by poses and the dark uniform.
* **Cutscenes.** The capture harness requested the shipped Kismet scenes after loading the relevant levels. Kate appeared in Escape Office, Miller and Ropeburn together on the Subway catwalk, and Ropeburn in the Cranes office. Close cameras followed the animated characters. Faith's `CINE_Female1p` followed the Office animation but had no recorded draw in the native view. Revealing it for inspection showed a partial body, including separated arm geometry. This does not prove a normally visible cutscene arm replacement. The normal first-person rig stays in use. Pope was already posed. Jacknife and Kreeg were checked as placed actors, including a visibility override for Kreeg.
* **Reflections and shadows.** In Factory the live 2560×1440 monitor capture contains Faith, with all nine maps and the hair pass logged. The LCD movie makes her very faint in the composite. On Edge the rooftop shadow retained the same silhouette. The menu showed the skyline, with no character to upgrade. The moving skyline and LCD movie are unsuitable for exact pixel comparisons.
* **Lifecycle.** Edge reset at 2560×1440 and rebuilt all 13 chains. Health went from 100 to zero, the old pawn disappeared and the new pawn returned at 100. The game passed the readiness check after death, explicit restart, reload and travel to Escape Plaza. The pause menu switched Character models to Original and back to Best, including a new upload. This test linked the pending menu implementation. No settings were saved.
* **Cost of switching.** The package read, checks, padding and decode took about 70–77 ms on warm storage. Re-enabling can hitch. No package read or upload occurred during timed samples. The lowest sampled free address space after readiness was 1,373 MiB during the reset and travel series. This is not an all-chapters minimum.
* **Limits.** With `[Modules] CharacterLight=0`, the original black hair and the added strands were both reproduced. The stub-only control reached the title and story menus, but the game ignored the isolated level and input commands. A clean gameplay comparison without Unbound remains open.

### In motion

At 2560×1440, SDR, with Character Models, Character Light and Smooth Arms on, the play harness recorded both Character Detail 0 and 2 after the readiness check. At the reference 62 ticks/s, Edge A01 reached jump, fall, wall climb and right wall run. Scraper A01 reached vault (move 9 at 2.71 s) and skill roll (move 91 at 5.24 s). In sampled pictures of the reach, glove, bare fingers, landing and roll, no open joint, broken wrist or new intersection appeared. Motion blur limits the fingertip check. In the Escape office, a test command fired the shipped sequence's touch output. Kate and Pope were in place in the game's camera. No doubled heads or missing visible parts appeared across the 18 samples.

The third-person test used the game's free camera with a private orbit around Faith on Edge A01. The camera advanced 24 rotator units per tick. The Factory test read the live monitor texture before the LCD movie. In both settings the two hair passes each drew once per captured frame. On the earlier build there were two extra shader hash attempts per frame. After the change there were three initial checks, then six pointer hits and zero further checks per frame. Switching Character Models off removed both draws. Switching it back on repeated the three checks. These counters came from a private test build.

To separate the texture change from mesh distance, keep Character Detail at 2 and compare Character Models 0 and 1 in one process. For each 40-picture orbit, measure the 38 interior pictures. Compute integer luma `(B + 2G + R) / 4`. Estimate displacement between the two neighbours by local gradient fitting on a grid every eight pixels, using 17×17 windows. Bilinearly sample each neighbour halfway towards the other. Count a reversal when the centre is more than eight levels above both neighbours or below both.

| Native region (x, y, width, height) | Mean per picture, Original | Mean per picture, Best |
|---|---:|---:|
| Face (768, 16, 1024, 1408) | 0.8615% | 0.8954% |
| Hair highlight (1070, 186, 350, 186) | 0.0000% | 0.0015% |
| Eye tattoo (993, 636, 130, 146) | 0.3401% | 0.1729% |
| Neck split (1150, 1260, 290, 75) | 0.0016% | 0.0000% |
| Back (960, 16, 640, 1408) | 1.7237% | 1.7481% |
| Pockets (1160, 661, 240, 160) | 0.1461% | 0.1755% |

The largest crops include background and moving edges. Registration can itself increase the count on fine detail. Neither the small increases nor an inspection of the original frames showed a repeatable flash, a broken highlight or a return of the dotted seam. This covers a short arc and the inspected lighting only.

The wall-run hand looked brighter in one launch. With the pose held and Character Detail switched through 0, 2, 0, 2, mean hand brightness rose through 72.0, 73.8, 75.3, 76.5 and the adjacent wall through 71.0, 72.7, 74.2, 75.5. The change continued in the same direction when switching back. The cause of the drift is unknown.

### Six Patrol officers

A private build on `6919355` with the shader cache change placed six living Patrol officers on the Edge rooftop and held combat still. All six had just rendered at both ends of each test. At 2560×1440 with HDR on, each view had three pairs of 10.5 s samples in order 0/2, 2/0, 0/2. Only Character Detail changed. GPU is total GPU time, render is the render interval less `end_frame`, and the 1% low uses the mean of the slowest 1% of intervals. Each run has equal weight.

| View | Detail | GPU ms | Render ms | Frame ms | FPS | 1% low |
|---|---:|---:|---:|---:|---:|---:|
| Near | 0 | 1.399 | 2.220 | 2.225 | 449.7 | 327.2 |
| Near | 2 | 1.397 | 2.207 | 2.211 | 452.2 | 316.1 |
| Farther | 0 | 1.473 | 2.293 | 2.298 | 435.4 | 319.8 |
| Farther | 2 | 1.476 | 2.311 | 2.316 | 432.0 | 312.1 |

Both views used the finest mesh at both settings. These figures leave the cost of extending mesh distance open. Without the GPU and render profilers, one extra near pair averaged 601.8 and 604.6 FPS with 1% lows of 342.9 and 385.0. That single pair cannot establish a change in lows.

With Detail 2, Cranes Plaza (`SP03_Plaza_01`) had the least free address space among the ready checkpoints sampled. The longer tour on `cf5c3ef` reached 1,765 MiB private usage with 1,295 MiB of addresses free. A shorter tour on `37aa664` with the change and no private capture code reached 1,620 MiB with 1,459 MiB free there. The routes differed, so the difference cannot be attributed to the patch. Other points in the campaign could use more memory.

### Sampler CPU cost

The capture build traced 118 complete pictures per scene at the checked engine SetTexture call. An x86 replay used the actual pointer sequences and a stand-in COM method. Each time below is the median of 12 timed repetitions minus the direct-call baseline, in microseconds per picture. It estimates the lookup cost in isolation. It excludes the driver and the two hair draws. None of these traces produced a false hit in the candidate filter. A unit test covers aliases. Off still tracks resource lifetimes for live changes.

| Scene | Calls per picture | Matches | Previous lookup | Filter | Off |
|---|---:|---:|---:|---:|---:|
| First person | 700.9 | 14 | 2.196 | 0.274 | 0.144 |
| Face | 620.9 | 24 | 1.947 | 0.381 | 0.155 |
| Factory | 857.9 | 24 | 2.649 | 0.291 | 0.099 |

### Timing

The Edge A01 measurements used the release build on `53b7532`, 2560×1440, scRGB HDR, FP16, DXVK final and Anti-Lag 2. Each launch contributes 10.5 seconds after readiness. Order reversed in successive pairs. FPS is the reciprocal of the mean render-frame interval. A 1% low uses the mean of the slowest 1% of intervals. Scene CPU and total GPU are per-run medians averaged across runs. Times are in ms. Focus was restored where needed at startup and verified before sampling.

| View | Setting | Runs | FPS | 1% low | Mean frame | Scene CPU | Total GPU |
|---|---:|---:|---:|---:|---:|---:|---:|
| First-person start | 0 | 6 | 934.9 | 774.2 | 1.0697 | 0.3655 | 0.9001 |
| First-person start | 1 | 6 | 934.0 | 757.3 | 1.0707 | 0.3671 | 0.9000 |
| Face close-up | 0 | 3 | 1238.6 | 932.6 | 0.8074 | 0.3419 | 0.6417 |
| Face close-up | 1 | 3 | 1207.3 | 758.5 | 0.8284 | 0.3753 | 0.6577 |

First-person lows were 779, 778, 765, 775, 774, 774 off and 773, 772, 775, 675, 773, 775 on. The means differ by 17 FPS and the medians by 1.5. The 675 run is included. Nine of its eleven frames above 2 ms clustered over 37 ms, with physics waits up to 2.92 ms and no texture copies. The earlier 63 FPS gap did not repeat consistently. Six pairs do not rule out a smaller change. A separate first-person input probe tracked 1,444 movements per setting. Injection to GPU completion averaged 3.614 / 3.626 ms, excluding display latency.

The face close-up cost 0.021 ms per frame on average. All three pairs were slower with Best. Their 1% lows were 963, 927, 908 off and 914, 710, 653 on. This view includes the two extra hair draws and the larger maps together. Best had 26 frames over 2 ms across the three samples, versus four with Original. The two slowest Best runs had peak frame times of 15.96 and 9.78 ms. Their game-thread physics waits peaked at 11.19 and 7.43 ms, respectively. Neither run recorded texture copies during the sample. The stalls remain in the figures and their cause is unresolved.

### Escape flyby

Six paired runs ran in alternating order. A test-only check logged readiness after the streaming and pawn checks held for half a second with input disabled for the scripted flight. The 1–59 s interval matches the standard report. The 10–59 s interval skips the empty opening. The slowest ten-second interval, selected by mean frame time across all twelve runs at whole-second starts from 10 to 49, was 40–50 s. The lows use the reciprocal of the mean time of the slowest 1% or 0.1% of pictures in each run. Averages below give each run equal weight.

| Seconds | Setting | FPS | 1% low | 0.1% low | Mean frame (ms) |
|---|---:|---:|---:|---:|---:|
| 1–59 | 0 | 929.1 | 555.9 | 377.2 | 1.0763 |
| 1–59 | 1 | 933.2 | 587.0 | 417.4 | 1.0716 |
| 10–59 | 0 | 912.0 | 546.8 | 367.3 | 1.0965 |
| 10–59 | 1 | 917.5 | 579.9 | 408.8 | 1.0899 |
| 40–50 | 0 | 861.3 | 563.3 | 437.6 | 1.1611 |
| 40–50 | 1 | 871.4 | 584.4 | 418.1 | 1.1477 |

The full-flight figures in launch order are in FPS.

| Run | Setting | Average | 1% low | 0.1% low |
|---:|---:|---:|---:|---:|
| 1 | 0 | 933.7 | 611.3 | 477.1 |
| 2 | 1 | 933.4 | 579.4 | 409.0 |
| 3 | 1 | 926.2 | 519.1 | 374.1 |
| 4 | 0 | 928.9 | 577.4 | 380.3 |
| 5 | 0 | 925.5 | 555.2 | 436.4 |
| 6 | 1 | 930.7 | 590.5 | 439.6 |
| 7 | 1 | 938.4 | 592.7 | 408.7 |
| 8 | 0 | 923.5 | 519.1 | 343.1 |
| 9 | 0 | 934.1 | 581.0 | 371.0 |
| 10 | 1 | 937.5 | 628.9 | 439.0 |
| 11 | 1 | 933.1 | 611.5 | 434.0 |
| 12 | 0 | 928.9 | 491.6 | 255.2 |

Enabled flights prepared the maps but logged no replacement bind or hair draw. They exercise the common sampler check. The difference changes sign from pair to pair. These data do not show a consistent flight penalty or establish a speedup. The heavy interval had a lower mean 0.1% low with Best and one enabled 1% low of 494 FPS. The requested performance floor remains unproven.

### Integration check

The build on `8bdb90a` passed all 47 test programs. The panel test failed in parallel and passed on its isolated retry. The game-file check matched 329 patches with zero problems. The optional package test verified 13 chains totalling 25,865,048 bytes and rejected every intentionally incorrect checksum. The module uses the existing effects registration and reset callbacks. It requires no change to the shared renderer.

## Reading the inventory

The tables cover 32 CH packages, 67 skeletal LODs, 63 static exports (including props and test pieces), 223 material records and 287 textures. For **Cooked into**, the search covered 679 maps, 18 root script packages and Startup_int. Package presence identifies a potential use, not a confirmed on-screen draw. TdGame is shared by levels. A dash means no corresponding cooked export found or no dedicated texture reference. The role column also uses player and AI template assignments. The best compatible model is the finest existing skeletal LOD for that role. Static meshes are never substitutes for an animated rig.

Material names are unique per row. Texture names give the character-specific default bindings with width in texels. D, C and DA indicate diffuse or colour, N normal and S specular. The tables include masks and exclude generic shared dummy maps, ramps, eye and teeth resources in CH_Materials. Some names recur in different packages. Only the full object path identifies the resource.

## All 39 skeletal meshes

| Package and export | Triangles, finest first | Role and choice | Materials | Character textures and widths | Cooked into |
|---|---:|---|---|---|---|
| `CH_Celeste.SK_Celeste` | 15050 | Tutorial. Best mesh. Upgrade cloth S | alphablend, MI_HairWTF, MI_Celeste_Teeth, MI_Celeste_Merged_ClothB, MI_Celeste_Merged_SkinB, MI_Celeste_Eyes | eyeShader 256, Celeste_Merged_N 2048, Celeste_Merged_D 2048, Celeste_Merged_TM 512, Celeste_Merged_S_2k 2048, Celeste_Merged_S 1024 | Tutorial_p, Edge_Pt2_Spt, Subway_NxtPlat_Spt |
| `CH_Ghost.SK_Ghost` | 3392 | No placed rig found | M_GhostMaterial_01 | — | — |
| `CH_Kreeg.SK_Kreeg` | 11993 | Best rig for this role | MI_Kreeg_Teeth, MI_Kreeg_Cloth, MI_Kreeg_Skin, M_Kreeg_Unlit, MI_Kreeg_Eyes | Kreeg_Merged_N 2048, Kreeg_Merged_D 2048, Kreeg_Merged_S 2048 | Escape_Plaza_Spt, Convoy_Conv_Spt |
| `CH_Miller.SK_Miller` | 20255 | Best rig for this role | MI_Miller_Eyes, MI_Teeth, MI_Miller_Merged_Cloth, MI_Miller_Merged_Skin, Unlit, M_Miller_Brow, MI_MillerKlurre | Miller_Merged_N 2048, Miller_Merged_D 2048, Miller_Merged_S 2048, Miller_Merged_TM 512, Miller_Lashes 256, Miller_Brow 256 | Subway_RbMiller_CS, Scraper_Lobby_Spt |
| `CH_Peds.SK_Ped_ConstructionWorker` | 684 / 192 | Best rig for this role | M_Peds_Shadow_01, M_ConstructionPed | T_Peds_Shadow_01 64, T_ConstructionPed01_C 512 | Stormdrain_All_SPT, Stormdrain_StdE_Spt, Stormdrain_Std_Spt, Boat_End_Spt, Convoy_Chase_Spt |
| `CH_Peds.SK_Ped_Female01` | 668 / 192 | Best rig for this role | MI_Ped01, M_Peds_Shadow_01 | T_Peds_C 1024, T_Peds_Shadow_01 64 | Tutorial_LW, Edge_Pt1_Peds, Edge_Pt1_Spt, Edge_Pt2_Lw, Edge_Pt2_Peds, Escape_Intro_LW, Escape_Plaza_LW, Escape_R1_LW, Escape_St1_LW, Stormdrain_All_SPT, Stormdrain_boss_Spt, Stormdrain_Roof_LW, Cranes_Plaza_LW, Cranes_Puzz_LW, Cranes_Roof_LW, Subway_MoPu_Spt, Subway_NxtPlat_Spt, Subway_Stat_Spt, Mall_HW_Spt, Mall_MallExterior_Lw, Mall_R1_Spt, Mall_R2_LW, Convoy_Chase_Spt, Convoy_Conv_Lw, Convoy_Mall_Lw, Convoy_Roof_Lw, Convoy_Snipe_Lw, Scraper_Out_Spt |
| `CH_Peds.SK_Ped_Female02` | 638 / 192 | Best rig for this role | MI_Ped06, M_Peds_Shadow_01 | T_Peds_C 1024, T_Peds_Shadow_01 64 | Edge_Pt1_Peds, Edge_Pt2_Peds, Subway_NxtPlat_Spt, Subway_Stat_Spt, Convoy_Chase_Spt |
| `CH_Peds.SK_Ped_Male01` | 648 / 192 | Best rig for this role | MI_Ped09, M_Peds_Shadow_01 | T_Peds_C 1024, T_Peds_Shadow_01 64 | Tutorial_LW, Edge_Pt1_Peds, Edge_Pt1_Spt, Edge_Pt2_Lw, Edge_Pt2_Peds, Escape_Intro_LW, Escape_Plaza_LW, Escape_R1_LW, Escape_St1_LW, Stormdrain_All_SPT, Stormdrain_boss_Spt, Stormdrain_Roof_LW, Stormdrain_StdE_Spt, Stormdrain_Std_Spt, Cranes_Plaza_LW, Cranes_Puzz_LW, Cranes_Roof_LW, Subway_MoPu_Spt, Subway_NxtPlat_Spt, Subway_Stat_Spt, Mall_HW_Spt, Mall_MallExterior_Lw, Mall_R1_Spt, Mall_R2_LW, Boat_End_Spt, Convoy_Chase_Spt, Convoy_Conv_Lw, Convoy_Mall_Lw, Convoy_Roof_Lw, Convoy_Snipe_Lw, Scraper_Out_Spt |
| `CH_Peds.SK_Ped_Male02` | 648 / 192 | Best rig for this role | MI_Ped13, M_Peds_Shadow_01 | T_Peds_C 1024, T_Peds_Shadow_01 64 | Edge_Pt1_Peds, Edge_Pt2_Peds, Subway_NxtPlat_Spt, Subway_Stat_Spt, Convoy_Chase_Spt |
| `CH_Pigeon.SK_Pigeon` | 2916 | Best rig for this role | M_Pigeon_01 | T_Pigeon_01_DA 1024 | Tutorial_Spt, Edge_Pt1_Spt, Edge_Pt2_Spt, Escape_Intro_Spt, Escape_Plaza_Spt, Escape_St1_Spt, Stormdrain_All_SPT, Stormdrain_Roof_spt, Stormdrain_Std_Spt, Cranes_Plaza_Spt, Cranes_Puzz_Spt, Cranes_Roof_Spt, Subway_Roof, Mall_HW_Spt, Mall_MallExterior, Mall_R1_Spt, Mall_R2_Spt, Mall_Roof, Factory_Arena_Spt, Factory_Pursu_Spt, Factory_Roof_Spt, Convoy_Chase_Spt, Convoy_Conv_Spt, Convoy_Roof_Lw, Convoy_Roof_Spt, Convoy_Snipe_Spt, Scraper_Out_Art |
| `CH_Rat.SK_Rat` | 1256 | Best rig for this role | MI_Rat_Brown | Rat_N 256, Rat_C 256, Rat_S 256 | Escape_Intro_Spt, Stormdrain_All-std_Slc, Stormdrain_All_SPT, Stormdrain_Std-StdP_Slc_Spt, Stormdrain_StdE-Out_slc_Spt, Stormdrain_StdE, Stormdrain_StdP_Spt, Stormdrain_Std_Spt, Cranes_Off_Spt, Cranes_Roof_Spt, Subway_FanP_Spt, Subway_MoPu-Ren_Slc, Subway_MoPu_Spt, Subway_NxtPlat_Spt, Subway_Plat-Tunnel_Slc, Subway_Plat_Spt, Subway_Ren_Spt, Mall_HW-R1_Slc, Mall_HW_Spt, Mall_Mall-Roof_Spt, Mall_Mall_Spt, Mall_R2-Mall_Slc_Spt, Mall_R2_Spt, Convoy_Chase_Spt, Convoy_Conv-Snipe_Slc_Spt, Convoy_Conv_Spt, Convoy_Roof-Conv_slc_Spt, Convoy_Roof_Spt, Convoy_Snipe-Chase_Slc, Scraper_Out-Deck_Spt, Scraper_Out_Art |
| `CH_TKY_Cop_Heavy.SK_TKY_Cop_Heavy` | 12167 | No placed rig found | MI_TKY_Cop_SWAT | T_TKY_Cop_SWAT_N 1024, T_TKY_Cop_SWAT_D 1024, T_TKY_Cop_SWAT_D_white 512, T_TKY_Cop_SWAT_S 1024 | — |
| `CH_TKY_Cop_Patrol.SK_TKY_Cop_Patrol` | 9016 / 2663 / 787 | PatrolCop, PatrolDummy. Best modular body | MI_TKY_Cop_Patrol_Eyes, MI_TKY_Cop_Patrol_PK | T_TKY_CopPatrol_01_N 2048, T_TKY_CopPatrol_02_D 2048, T_TKY_CopPatrol_01_S 1024, T_TKY_CopPatrol_01_Fresnel 256 | TdGame |
| `CH_TKY_Cop_Patrol.SK_TKY_Cop_Patrol_Editor` | 11232 | One-piece editor version. Keep separate | MI_TKY_Cop_Patrol_PK, MI_TKY_Cop_Patrol_Eyes | T_TKY_CopPatrol_01_N 2048, T_TKY_CopPatrol_02_D 2048, T_TKY_CopPatrol_01_S 1024, T_TKY_CopPatrol_01_Fresnel 256 | Stormdrain_StdE_Spt, Stormdrain_Std_Spt, Mall_Mall_Spt, Boat_Cont_Spt |
| `CH_TKY_Cop_Patrol.SK_TKY_Cop_Patrol_Head_1` | 2216 / 696 / 178 | Unused head. Distinct head | MI_PatrolCop_Head_V4 | patrol_V4_N 1024, patrol_V4_D 1024, patrol_V1_S 512, patrol_V1_F 128 | — |
| `CH_TKY_Cop_Patrol.SK_TKY_Cop_Patrol_Head_2` | 2400 / 742 / 200 | PatrolCop. Distinct head | MI_PatrolCop_Head_V4 | patrol_V4_N 1024, patrol_V4_D 1024, patrol_V1_S 512, patrol_V1_F 128 | Edge_Pt2_Spt, Escape_Plaza_Spt, Escape_R1-R2_Slc, Escape_St1_Spt, Stormdrain_All-std_Slc_Spt, Stormdrain_All_SPT, Stormdrain_StdE_Spt, Stormdrain_Std_Spt, Cranes_Off_Spt, Cranes_Plaza_Spt, Subway_Plat_Spt, Subway_Tunnel_Spt, Mall_HW-R1_Slc, Mall_HW_Spt, Mall_Mall_Spt, Mall_R2_Spt, Factory_Pursu_Spt, Convoy_Conv_Spt, Convoy_Mall_Spt, Scraper_Deck_Spt, Scraper_Lobby_Spt |
| `CH_TKY_Cop_Patrol.SK_TKY_Cop_Patrol_Head_4` | 2300 / 790 / 198 | PatrolCop2. Distinct head | MI_PatrolCop_Head_V2 | patrol_V2_N 1024, patrol_V2_D 1024, patrol_V1_S 512, patrol_V2_F 256 | Edge_Pt2_Spt, Escape_Plaza_Spt |
| `CH_TKY_Cop_Patrol.SK_TKY_Cop_Patrol_Head_5` | 2300 / 790 / 198 | PatrolCop3. Distinct head | MI_PatrolCop_Head_V3 | patrol_V3_N 1024, patrol_V3_D 1024, patrol_V1_S 512, patrol_V2_F 256 | Edge_Pt2_Spt |
| `CH_TKY_Cop_Patrol.SK_TKY_Cop_Patrol_PK` | 11254 / 3211 / 886 | Remington and SteyrTMP. Keep Riot material | CH_TKY_Cop_Riot.MI_TKY_Cop_Riot | T_TKY_CopRiot_01_N 2048, T_TKY_CopRiot_01_D 2048, T_TKY_CopRiot_01_S 1024, T_TKY_CopRiot_01_FMask 256 | Escape_St1_Spt, Stormdrain_StdE_Spt, Cranes_Plaza_Spt, Subway_Tunnel_Spt, Mall_R2_Spt, Factory_Pursu_Spt, Convoy_Conv_Spt, Convoy_Mall_Spt, Scraper_Lobby_Spt |
| `CH_TKY_Cop_Patrol_Female.SK_TKY_Cop_Patrol_Female` | 16194 | Best rig for this role | MI_Kate_Teeth, MI_Kate_Eyes, CH_TKY_Crim_Fixer.unlitAlpha, MI_Kate_Skin, MI_Kate_Hair, MI_Kate_Cloth | lashes3 128, T_CopPatrolFemale_01_N 2048, T_CopPatrolFemale_01_D 2048, T_CopPatrolFemale_01_TM 256, T_CopPatrolFemale_01_S 2048 | Escape_Off_CS, Escape_Off_Spt, Scraper_Heli_Spt |
| `CH_TKY_Cop_Pursuit.SK_TKY_Cop_Pursuit` | 10498 / 3008 / 835 / 835 | PursuitCop, PursuitDummy. Upgrade S | MI_TKY_Cop_Pursuit | T_CopPursuit01_N 2048, T_CopPursuit01_D 2048, T_CopPursuit01_S 1024 | Factory_Arena_Spt, Factory_Pursu_Spt, Convoy_Conv_Spt, Convoy_Roof_Spt |
| `CH_TKY_Cop_Pursuit_1P.SK_LowerBody` | 3928 | No placed rig found | CH_TKY_Cop_Pursuit.MI_TKY_Cop_Pursuit | T_CopPursuit01_N 2048, T_CopPursuit01_D 2048, T_CopPursuit01_S 1024 | — |
| `CH_TKY_Cop_Pursuit_1P.SK_UpperBody` | 8696 | No placed rig found | MI_Pursuit_1P_blue | 1p_Pursuit_N 2048, 1p_Pursuit_cloth 512, 1p_Pursuit_mask2 256, 1p_Pursuit_mask1 256, 1p_Pursuit_C 2048, 1p_Pursuit_S 2048 | — |
| `CH_TKY_Cop_Pursuit_Female.SK_TKY_Cop_Pursuit_Female` | 11032 | Celeste, SniperCeleste. Best masked rig | MI_CopPursuitFemale | TKY_CopPursuitFemale_01_N 2048, TKY_CopPursuitFemale_01_D 2048, TKY_CopPursuitFemale_01_S 2048 | Subway_Roof_Spt, Mall_Mall_Spt, Mall_R2_Spt, Mall_Roof_Spt, Boat_Chase_Spt, Boat_Deck-Chase_Spt, Boat_Deck_Spt, Boat_End_Spt |
| `CH_TKY_Cop_Riot.SK2_TKY_Cop_Riot` | 12167 | Different rig, no visor section | MI_TKY_Cop_Riot | T_TKY_CopRiot_01_N 2048, T_TKY_CopRiot_01_D 2048, T_TKY_CopRiot_01_S 1024, T_TKY_CopRiot_01_FMask 256 | — |
| `CH_TKY_Cop_Riot.SK_TKY_Cop_Riot` | 11738 / 3267 / 902 | RiotCop. Best matching rig | MI_TKY_Cop_Riot, M_TKY_Cop_Riot_Visor | T_TKY_CopRiot_01_N 2048, T_TKY_CopRiot_01_D 2048, T_TKY_CopRiot_01_S 1024, T_TKY_CopRiot_01_FMask 256 | Subway_FanP_Spt, Mall_Mall_Spt |
| `CH_TKY_Cop_Support.SK_TKY_Cop_Support` | 11748 / 3013 / 917 | Support. Best regular model | MI_TKY_Cop_Support_eye, MI_Cop_Support | T_TKY_CopSupport_01_N 2048, T_TKY_CopSupport_01_D 2048, T_TKY_CopSupport_01_S 1024, T_TKY_CopSupport_01_Fmask 256 | Escape_Plaza_Spt, Escape_R1_Spt, Escape_St1_Spt, Stormdrain_All_SPT, Stormdrain_Std_Spt, Cranes_Plaza_Spt, Cranes_Roof_Spt, Mall_HW_Spt, Mall_Mall_Spt, Boat_PDeck_Spt, Convoy_Mall_Spt, Scraper_Deck_Spt, Scraper_Heli_Spt, Scraper_Lobby_Spt, Scraper_Mill_Spt, Scraper_Shaft_Spt |
| `CH_TKY_Cop_Support.SK_TKY_Cop_Support_LowPoly` | 917 | Gunner. Keep for weapon alignment | MI_Cop_Support | T_TKY_CopSupport_01_N 2048, T_TKY_CopSupport_01_D 2048, T_TKY_CopSupport_01_S 1024, T_TKY_CopSupport_01_Fmask 256 | Escape_Plaza_Spt, Escape_R1_Spt, Escape_St1_Spt, Stormdrain_All_SPT, Stormdrain_Std_Spt, Cranes_Plaza_Spt, Cranes_Roof_Spt, Mall_HW_Spt |
| `CH_TKY_Cop_SWAT.CH_TKY_Cop_SWAT` | 12413 / 3104 / 932 | Assault, Dummy. Best | MI_TKY_Cop_SWAT_SH, MI_TKY_Cop_SWAT_eye_SH | T_TKY_Cop_SWAT_N 2048, T_TKY_Cop_SWAT_D 2048, T_TKY_Cop_SWAT_S 2048, T_TKY_Cop_SWAT_AO 1024 | TdGame |
| `CH_TKY_Cop_SWAT.SK_TKY_Cop_SWAT_Sniper` | 12305 / 3465 / 1028 | SniperCop. Best | MI_TKY_Cop_SWAT_Sniper, MI_TKY_Cop_SWAT_eye | T_TKY_Cop_SWAT_Sniper_N 2048, T_TKY_Cop_SWAT_Sniper_D 2048, T_TKY_Cop_SWAT_Sniper_S 2048, T_TKY_Cop_SWAT_FMask 256 | Stormdrain_All_SPT, Stormdrain_StdP_Spt, Factory_Roof_Spt, Scraper_Roof_Spt |
| `CH_TKY_Crim_Fixer.SK_TKY_Crim_Fixer` | 19997 | Faith 3P. Best rig. Upgrade D/N/S | None, unlitAlpha, MI_Faith_Lowres_Face, MI_Faith_Lowres_Upper, MI_Faith_Lowres_Lower, MI_Faith_Lowres_Glove, M_Faith_Eyes, MI_Faith_Lowres_Hair | lashes3 128, Faith_Body_N 512, Asia_Fixer_Face_C_shaded 512, Faith_Body_S 512, Asia_Fixer_Upper_N 512, Asia_Fixer_Upper_C_shaded 512, Asia_Fixer_Upper_S 512, Asia_Fixer_Lower_N 512, Asia_Fixer_Lower_C_shaded 512, Asia_Fixer_Lower_S 512, Faith_Glove_C 1024 | TdGame |
| `CH_TKY_Crim_Fixer_1P.CINE_Female1p` | 581 | Single root. Keep authored role | CH_TKY_Crim_Fixer.MI_Faith_Lowres_Upper, CH_TKY_Crim_Fixer.MI_FaithNew_Upper, CH_Faith_Cinematic.MI_FaithCine_Lower_Cloth, CH_Faith_Cinematic.MI_FaithCine_Upper_Cloth | Asia_Fixer_Upper_N 512, Asia_Fixer_Upper_C_shaded 512, Asia_Fixer_Upper_S 512, Asia_Fixer_Upper_C 512, Asia_Fixer_Upper_TM 128, Faith_Cine_Lower_N 2048, Faith_Cine_Lower_C 2048, Faith_Cine_Lower_S 2048, Faith_Cine_Upper_N 2048, Faith_Cine_Upper_C 2048, Faith_Cine_Upper_Fresnel 256, Faith_Cine_Upper_S 2048 | Tutorial_p, Edge_Pt1_CS, Edge_Pt2_Spt, Escape_Intro_Spt, Escape_Off_CS, Escape_Plaza_Spt, Stormdrain_All_SPT, Stormdrain_boss_Spt, Cranes_Off_Ropeburn_CS, Cranes_Puzz_Spt, Subway_MoPu_Spt, Subway_NxtPlat_Spt, Subway_RbMiller_CS, Subway_Roof_Spt, Mall_HW_Spt, Mall_Roof_Spt, Factory_Arena_Spt, Factory_Pursu_Spt, Factory_Roof-Lbay_Spt, Factory_Roof_Spt, Convoy_Roof_Spt, Scraper_Heli_Spt, Scraper_Lobby_Spt, Scraper_Mill_Spt, Scraper_Out_Spt |
| `CH_TKY_Crim_Fixer_1P.SK_LowerBody` | 5378 | Faith 1P. Best legs. Upgrade upper sections | CH_TKY_Crim_Fixer.MI_Faith_Lowres_Upper, MI_SHtest | Asia_Fixer_Upper_N 512, Asia_Fixer_Upper_C_shaded 512, Asia_Fixer_Upper_S 512, Faith_Cine_Lower_N 2048, Faith_Cine_Lower_C 2048, Faith_Cine_Lower_S 2048, Faith_Cine_Lower_Fresnel 512 | TdGame |
| `CH_TKY_Crim_Fixer_1P.SK_UpperBody` | 6876 | Faith 1P. Best rigged arms and glove | MI_Female_Arm_Skinn, MI_Female_Arm_Glove | Female_1p_N 2048, Female_1p_C 2048, Female_1p_S 1024, Female_1p_Trans 256, Faith_Glove_N 1024, Faith_Glove_C 1024, Faith_Glove_S 512 | TdGame |
| `CH_TKY_Crim_Heavy.SK_TKY_Crim_Heavy` | 10853 | No placed rig found | MI_Crim_Heavy | T_CriminalHeavy_01_N 2048, T_CriminalHeavy_01_D 2048, T_CriminalHeavy_01_S 1024 | — |
| `CH_TKY_Crim_Heavy_1P.SK_LowerBody` | 3461 | No placed rig found | CH_TKY_Crim_Heavy.MI_Crim_Heavy | T_CriminalHeavy_01_N 2048, T_CriminalHeavy_01_D 2048, T_CriminalHeavy_01_S 1024 | — |
| `CH_TKY_Crim_Heavy_1P.SK_UpperBody` | 7848 | No placed rig found | MI_Crim_Heavy_1P_Skin, M_Crim_Heavy_ArmPad | Heavy_1P_N 2048, FingerMask_1 256, FingerMask_2 256, FingerMask_3 256, Heavy_1P_C 2048, Heavy_1p_S 2048, heavy_1p_wrap_N 1024, heavy_1p_wrap_C 1024, heavy_1p_wrap_S 1024 | — |
| `CH_TKY_Crim_Jacknife.SK_TKY_Crim_Jacknife` | 14021 | Jacknife, HeliSniper. Best | MI_Jackknife_Teeth, MI_Jackknife_Cloth, MI_TKY_Crim_Prowler_Eyes, M_Jackknife_Eyeshade, MI_Jackknife_jSkin, MI_JackKnife_Hair | T_TKY_CriminalProwler_01_N 2048, T_TKY_CriminalProwler_01_D 2048, T_TKY_CriminalProwler_01_S 1024, T_TKY_CriminalProwler_01_TM 256, hair01 1024 | Stormdrain_boss_Slc_spt, Stormdrain_boss_Spt, Stormdrain_Roof_spt, Stormdrain_StdE_Spt, Scraper_Heli_Spt |
| `CH_TKY_Crim_RB.SK_TKY_Crim_RB` | 11808 | Best rig for this role | MI_Crim_RB_Cloth, MI_Crim_Rb_Face, MI_TKY_Crim_RB_Eyes, MI_Crim_RB_Teeth | T_TKY_CriminalRB_01_N 2048, T_TKY_CriminalRB_01_D 2048, T_TKY_CriminalRB_01_TM 256, T_TKY_CriminalRB_01_S 2048, T_TKY_CriminalRB_Teeth_M 64, T_TKY_CriminalRB_Teeth_D 512 | Cranes_Off_Ropeburn_CS, Subway_RbMiller_CS, Subway_Roof, Subway_Roof_Spt |

## All 63 static meshes in the same packages

| Package and export | Triangles, finest first | Role and choice | Materials | Character textures and widths | Cooked into |
|---|---:|---|---|---|---|
| `CH_Celeste.celeste_bindpose8` | 15050 | Static only | alphablend, MI_HairWTF, MI_Celeste_Teeth, MI_Celeste_Merged_Cloth, MI_Celeste_Merged_Skin, MI_Celeste_Eyes | eyeShader 256, Celeste_Merged_N 2048, Celeste_Merged_D 2048, Celeste_Merged_TM 512, Celeste_Merged_S_2k 2048, Celeste_Merged_S 1024 | — |
| `CH_Celeste_1P.celesteArmsStatic` | 8034 | Static only | M_Celeste_1P_Arm, MI_Celeste_1P_Gloves, MI_Celeste_1P_Armpad | Celeste_1P_Arm_AO 512, Celeste_1P_Glove_N 2048, Celeste_1P_Glove_C 2048, Celeste_1P_Glove_S 2048, Celeste_1P_Pad_N 2048, Celeste_1P_Pad_C 2048, Celeste_1P_Pad_S 2048 | — |
| `CH_Faith_Cinematic.dualHair01` | 19997 | Static only | MI_FaithCine_Teeth, M_FaithCine_Unlit, MI_FaithCine_Face_Skin, MI_FaithCine_Arms_Skin, MI_FaithCine_Lower_Cloth, MI_FaithCine_Upper_Cloth, CH_TKY_Crim_Fixer_1P.MI_Faith_1P_Gloves, MI_FaithCine_Eyes, M_FaithCine_Hair_AlphaBlend, MI_FaithCine_Hair | lashes3 128, Faith_Cine_Head_N 2048, Faith_Cine_Head_C 2048, Faith_Cine_Head_TM 256, Faith_Cine_Head_S 2048, Faith_Cine_Upper_N 2048, Faith_Cine_Upper_C 2048, Faith_Cine_Upper_Fresnel 256, Faith_Cine_Upper_S 2048, Faith_Cine_Lower_N 2048, Faith_Cine_Lower_C 2048, Faith_Cine_Lower_S 2048, Faith_Glove_N 1024, Faith_Glove_C 1024, Faith_Glove_S 512, Faith_Cine_Hair_C 1024, hair_3_S 512, Faith_Cine_Hair_N 1024, Faith_Cine_Hair_Fresnel 256, Faith_Cine_Hair_S 1024 | — |
| `CH_Faith_Cinematic.posedAgain` | 19997 | Static only | MI_FaithCine_Teeth, M_FaithCine_Unlit, MI_FaithCine_Face_Skin, MI_FaithCine_Arms_Skin, MI_FaithCine_Lower_Cloth, MI_FaithCine_Upper_Cloth, CH_TKY_Crim_Fixer_1P.MI_Faith_1P_Gloves, MI_FaithCine_Eyes, MI_FaithCine_Hair | lashes3 128, Faith_Cine_Head_N 2048, Faith_Cine_Head_C 2048, Faith_Cine_Head_TM 256, Faith_Cine_Head_S 2048, Faith_Cine_Upper_N 2048, Faith_Cine_Upper_C 2048, Faith_Cine_Upper_Fresnel 256, Faith_Cine_Upper_S 2048, Faith_Cine_Lower_N 2048, Faith_Cine_Lower_C 2048, Faith_Cine_Lower_S 2048, Faith_Glove_N 1024, Faith_Glove_C 1024, Faith_Glove_S 512, Faith_Cine_Hair_N 1024, Faith_Cine_Hair_Fresnel 256, Faith_Cine_Hair_S 1024, Faith_Cine_Hair_C 1024 | — |
| `CH_Faith_Cinematic.posedAgain_Shaded` | 19997 | Static only | MI_FaithCine_Teeth_shaded, M_FaithCine_Unlit_shaded, MI_Faith_Shaded_Head, MI_Faith_Shaded_Upper, MI_Faith_Shaded_Lower, CH_TKY_Crim_Fixer_1P.MI_Faith_1P_Gloves, MI_FaithCine_Eyes_shaded, MI_FaithCine_Hair | Faith_Cine_Lashes 256, Faith_Cine_Head_C_shaded 1024, Faith_Cine_Upper_C_shaded 1024, Faith_Cine_Lower_C_shaded 1024, Faith_Glove_N 1024, Faith_Glove_C 1024, Faith_Glove_S 512, Faith_Cine_Hair_N 1024, Faith_Cine_Hair_Fresnel 256, Faith_Cine_Hair_S 1024, Faith_Cine_Hair_C 1024 | — |
| `CH_Kreeg.Kreeg01` | 11994 | Static only | MI_Kreeg_Cloth, MI_Kreeg_Skin, MI_Kreeg_Eyes, M_Kreeg_Unlit | Kreeg_Merged_N 2048, Kreeg_Merged_D 2048, Kreeg_Merged_S 2048 | — |
| `CH_Kreeg.Kreeg01_posed` | 11994 | Static only | MI_Kreeg_Eyes, M_Kreeg_Unlit, MI_Kreeg_Teeth, MI_Kreeg_Skin, MI_Kreeg_Cloth | Kreeg_Merged_N 2048, Kreeg_Merged_D 2048, Kreeg_Merged_S 2048 | — |
| `CH_Male_1P.male1Pstatic` | 2988 | Static only | MI_Male_1P_Skin | male_1p_N 2048, FingerMask_1 256, FingerMask_2 256, FingerMask_3 256, male_1p_C 2048, Female_1p_S 1024, Female_1p_SpecPower 256 | — |
| `CH_Miller.MHairt` | 6039 | Static only | MI_Miller_Merged_Skin, None, MI_MillerKlurre | Miller_Merged_N 2048, Miller_Merged_D 2048, Miller_Merged_TM 512, Miller_Merged_S 2048 | — |
| `CH_Miller.Miller_Body04` | 20255 | Static only | MI_Miller_Eyes, MI_Teeth, MI_Miller_Merged_Cloth, MI_Miller_Merged_Skin, Unlit, MI_MillerKlurre | Miller_Merged_N 2048, Miller_Merged_D 2048, Miller_Merged_S 2048, Miller_Merged_TM 512, Miller_Lashes 256 | — |
| `CH_Pigeon.S_Pigeon_01` | 972 | Static only | M_Pigeon_01 | T_Pigeon_01_DA 1024 | — |
| `CH_Pope.Pope_Posed01` | 12883 | Fixed pose or prop | M_Pope_Merged | Pope_Merged_N 2048, Pope_Merged_D 2048, Pope_Merged_S 1024 | Escape_Off |
| `CH_Pope.Pope_Posed01_blood` | 8 | Fixed pose or prop | Pope_BloodPool | Pope_Blood_N 512, Pope_Blood 512 | Escape_Off |
| `CH_Pope.Pope_Static02_objects` | 1955 | Static only | M_Dummy, Pope_BloodPool | Pope_Blood_N 512, Pope_Blood 512 | — |
| `CH_Rat.ratStatic01` | 1160 | Static only | M_AdvancedRat | Rat_N 256, Rat_C 256, Rat_S 256 | — |
| `CH_Rat.ratStatic01_b` | 1160 | Static only | M_AdvancedRat | Rat_N 256, Rat_C 256, Rat_S 256 | — |
| `CH_Rat.ratStatic01_c` | 1160 | Static only | MI_Rat | Rat_N 256, Rat_C 256, Rat_S 256 | — |
| `CH_Rat.ratStatic01_d` | 1248 | Static only | M_AdvancedRat | Rat_N 256, Rat_C 256, Rat_S 256 | — |
| `CH_Rat.ratStatic02` | 1251 | Static only | M_AdvancedRat | Rat_N 256, Rat_C 256, Rat_S 256 | — |
| `CH_TKY_Cop_Patrol_Female.dynShadowPlane` | 12 | Fixed pose or prop | None | — | Escape_Off_CS |
| `CH_TKY_Cop_Patrol_Female.KateBody_posed01` | 17096 | Static only | MI_Kate_Teeth, MI_Kate_Eyes, MI_Unlit, MI_Kate_Skin, MI_Kate_Cloth, MI_Kate_Hair | lashes3 128, T_CopPatrolFemale_01_N 2048, T_CopPatrolFemale_01_D 2048, T_CopPatrolFemale_01_TM 256, T_CopPatrolFemale_01_S 2048 | — |
| `CH_TKY_Cop_Patrol_Female.KateBody_Static03` | 17096 | Static only | MI_Kate_Teeth, MI_Kate_Eyes, MI_Unlit, MI_Kate_Skin, MI_Kate_Hair, MI_Kate_Cloth | lashes3 128, T_CopPatrolFemale_01_N 2048, T_CopPatrolFemale_01_D 2048, T_CopPatrolFemale_01_TM 256, T_CopPatrolFemale_01_S 2048 | — |
| `CH_TKY_Cop_Pursuit.TKY_Cop_Pursuit_bindpose` | 10540 | Static only | MI_TKY_Cop_Pursuit | T_CopPursuit01_N 2048, T_CopPursuit01_D 2048, T_CopPursuit01_S 1024 | — |
| `CH_TKY_Cop_Pursuit_1P.Pursuit1p` | 4304 | Static only | MI_Pursuit_1P_blue | 1p_Pursuit_N 2048, 1p_Pursuit_cloth 512, 1p_Pursuit_mask2 256, 1p_Pursuit_mask1 256, 1p_Pursuit_C 2048, 1p_Pursuit_S 2048 | — |
| `CH_TKY_Cop_Pursuit_1P.Pursuit1p_white` | 4304 | Static only | MI_Pursuit_1P | 1p_Pursuit_N 2048, 1p_Pursuit_cloth 512, 1p_Pursuit_mask2 256, 1p_Pursuit_mask1 256, 1p_Pursuit_C_white 2048, 1p_Pursuit_S 2048 | — |
| `CH_TKY_Cop_Pursuit_Female.head_01` | 8528 | Static only | MI_CopPursuitFemale, CH_Celeste.alphablend, CH_Celeste.MI_Celeste_Teeth, CH_Celeste.MI_Celeste_Eyes, MI_pursuitFemale_undermask, CH_Celeste.MI_CelesteFace_jocTestSkin | TKY_CopPursuitFemale_01_N 2048, TKY_CopPursuitFemale_01_D 2048, TKY_CopPursuitFemale_01_S 2048, eyeShader 256, TKY_CopPursuitFemale_Mask_N 512, TKY_CopPursuitFemale_Mask_C 512, Celeste_Face_N 1024, Celeste_Face_C 2048, Celeste_Face_TM 256, Celeste_Face_S 512 | — |
| `CH_TKY_Cop_Pursuit_Female.head_02` | 5692 | Static only | MI_CopPursuitFemale, CH_Celeste.alphablend, CH_Celeste.MI_Celeste_Teeth, CH_Celeste.MI_Celeste_Eyes, MI_pursuitFemale_undermask, CH_Celeste.MI_CelesteFace_jocTestSkin | TKY_CopPursuitFemale_01_N 2048, TKY_CopPursuitFemale_01_D 2048, TKY_CopPursuitFemale_01_S 2048, eyeShader 256, TKY_CopPursuitFemale_Mask_N 512, TKY_CopPursuitFemale_Mask_C 512, Celeste_Face_N 1024, Celeste_Face_C 2048, Celeste_Face_TM 256, Celeste_Face_S 512 | — |
| `CH_TKY_Cop_Pursuit_Female.TKY_CopPursuitFemale_Static2` | 15886 | Static only | MI_CopPursuitFemale, CH_Celeste.alphablend, CH_Celeste.MI_Celeste_Teeth, CH_Celeste.MI_Celeste_Eyes, CH_Celeste.MI_CelesteFace_jocTestSkin, MI_pursuitFemale_undermask | TKY_CopPursuitFemale_01_N 2048, TKY_CopPursuitFemale_01_D 2048, TKY_CopPursuitFemale_01_S 2048, eyeShader 256, Celeste_Face_N 1024, Celeste_Face_C 2048, Celeste_Face_TM 256, Celeste_Face_S 512, TKY_CopPursuitFemale_Mask_N 512, TKY_CopPursuitFemale_Mask_C 512 | — |
| `CH_TKY_Cop_Pursuit_Female_1P.Pursuit1p` | 4304 | Static only | MI_Pursuit_1P_blue | 1p_Pursuit_N 2048, 1p_Pursuit_cloth 512, 1p_Pursuit_mask2 256, 1p_Pursuit_mask1 256, 1p_Pursuit_C 2048, 1p_Pursuit_S 2048 | — |
| `CH_TKY_Cop_Pursuit_Female_1P.Pursuit1p_white` | 4304 | Static only | MI_Pursuit_1P | 1p_Pursuit_N 2048, 1p_Pursuit_cloth 512, 1p_Pursuit_mask2 256, 1p_Pursuit_mask1 256, 1p_Pursuit_C_white 2048, 1p_Pursuit_S 2048 | — |
| `CH_TKY_Cop_Pursuit_V2.pursuitV2_static2` | 10406 | Static only | MI_TKY_Cop_Pursuit_V2 | T_CopPursuit01_V2_N 2048, T_CopPursuit01_V2_D3 2048, T_CopPursuit01_V2_S 2048 | — |
| `CH_TKY_Cop_Pursuit_V2_1P.Pursuit1p_V2_static` | 8258 | Static only | MI_TKY_Cop_Pursuit_V2_1P_arm, CH_TKY_Cop_Pursuit_1P_V2_1P_pad, MI_TKY_Cop_Pursuit_V2_1P_skin | Pursuit_V2_1P_arm_N 2048, 1p_Pursuit_cloth 512, 1p_Pursuit_mask2 256, 1p_Pursuit_mask1 256, Pursuit_V2_1P_arm_C 2048, Pursuit_V2_1P_arm_S 2048, Pursuit_V2_1P_N 2048, Pursuit_V2_1P_C 2048, FingerMask_1 256, FingerMask_2 256, FingerMask_3 256, male_1p_S 2048, Female_1p_SpecPower 256 | — |
| `CH_TKY_Cop_Riot.riotStatic02` | 11738 | Static only | MI_TKY_Cop_Riot, M_TKY_Cop_Riot_Visor | T_TKY_CopRiot_01_N 2048, T_TKY_CopRiot_01_D 2048, T_TKY_CopRiot_01_S 1024, T_TKY_CopRiot_01_FMask 256 | — |
| `CH_TKY_Cop_Riot.riotStatic03` | 14934 | Static only | MI_Cop_NewRiot, CH_TKY_Cop_Patrol.MI_TKY_Cop_Patrol_Eyes | T_TKY_CopRiot_02_N 2048, T_TKY_CopRiot_03_D 2048, T_TKY_CopPatrol_01_Fresnel 256, T_TKY_CopRiot_04_D 2048, T_TKY_CopRiot_02_S 2048 | — |
| `CH_TKY_Cop_Riot.riotStatic04` | 12988 | Static only | MI_COP_Riot_bala, CH_TKY_Cop_Patrol.MI_TKY_Cop_Patrol_Eyes | T_TKY_CopRiot_03_N 2048, T_TKY_CopRiot_05_D 2048, T_TKY_CopPatrol_01_Fresnel 256, T_TKY_CopRiot_03_S 2048 | — |
| `CH_TKY_Cop_Support.SupportStatic` | 11747 | Static only | MI_TKY_Cop_Support_eye, MI_Cop_Support | T_TKY_CopSupport_01_N 2048, T_TKY_CopSupport_01_D 2048, T_TKY_CopSupport_01_S 1024, T_TKY_CopSupport_01_Fmask 256 | — |
| `CH_TKY_Cop_SWAT.staticModel02` | 12361 | Static only | MI_TKY_Cop_SWAT, MI_TKY_Cop_SWAT_eye | T_TKY_Cop_SWAT_N 2048, T_TKY_Cop_SWAT_D 2048, T_TKY_Cop_SWAT_FMask 256, T_TKY_Cop_SWAT_S 2048 | — |
| `CH_TKY_Cop_SWAT.theSniper` | 12383 | Static only | MI_TKY_Cop_SWAT_Sniper, MI_TKY_Cop_SWAT_eye | T_TKY_Cop_SWAT_Sniper_N 2048, T_TKY_Cop_SWAT_Sniper_D 2048, T_TKY_Cop_SWAT_Sniper_S 2048, T_TKY_Cop_SWAT_FMask 256 | — |
| `CH_TKY_Crim_Fixer_1P.FemaleArmsStatic1_pose1` | 3316 | Static only | Female_1p_adds_Mat, MI_Female_Arm_Glove | Female_1p_adds_N 512, Female_1p_adds 1024, Faith_Glove_N 1024, Faith_Glove_C 1024, Faith_Glove_S 512 | — |
| `CH_TKY_Crim_Fixer_1P.glove` | 6892 | Static only | MI_Faith_1P_Gloves, MI_Female_Arm_Glove | Faith_Glove_N 1024, Faith_Glove_C 1024, Faith_Glove_S 512 | — |
| `CH_TKY_Crim_Heavy.face_static_hair2` | 6792 | Static only | MI_Crim_Heavy_SP_Head, MI_Scalp_LayeredHair01, MI_Scalp_LayeredHair02, MI_Scalp_LayeredHair03, MI_Scalp_LayeredHair04, MI_Crim_Heavy_SP_Eyes, unlitAlpha, MI_Crim_Heavy_SP_Teeth | T_CriminalHeavy_01_Head_N 2048, T_CriminalHeavy_01_Head_D 2048, T_CriminalHeavy_01_Head_S 2048, T_CriminalHeavy_01_Head_TM 256, _T_CrimHeavy_SP_Scalp_Diffuse_02 1024, _T_CrimHeavy_SP_Scalp_Diffuse_01 1024, _T_CrimHeavy_SP_Scalp_Diffuse_03 1024, _T_CrimHeavy_SP_Scalp_Diffuse_04 1024, lashes3 256 | — |
| `CH_TKY_Crim_Heavy.face_static_head` | 4352 | Static only | MI_Crim_Heavy_SP_Head, MI_Crim_Heavy_SP_Eyes, unlitAlpha, MI_Crim_Heavy_SP_Teeth | T_CriminalHeavy_01_Head_N 2048, T_CriminalHeavy_01_Head_D 2048, T_CriminalHeavy_01_Head_S 2048, T_CriminalHeavy_01_Head_TM 256, lashes3 256 | — |
| `CH_TKY_Crim_Heavy.face_static_head_hair` | 2496 | Static only | MI_Scalp_LayeredHair01, MI_Scalp_LayeredHair02, MI_Scalp_LayeredHair03, MI_Scalp_LayeredHair04 | _T_CrimHeavy_SP_Scalp_Diffuse_02 1024, _T_CrimHeavy_SP_Scalp_Diffuse_01 1024, _T_CrimHeavy_SP_Scalp_Diffuse_03 1024, _T_CrimHeavy_SP_Scalp_Diffuse_04 1024 | — |
| `CH_TKY_Crim_Heavy.face_static_SP_Body` | 7525 | Static only | MI_CrimHeavy_SP_Cloth_Lower, MI_CrimHeavy_SP_Cloth_Upper, MI_CrimHeavy_SP_Skin_Upper | T_CriminalHeavy_01_Lowerbody_N 2048, T_CriminalHeavy_01_Lowerbody_D 2048, T_CriminalHeavy_01_Lowerbody_S 2048, T_CriminalHeavy_01_UpperBody_N 2048, T_CriminalHeavy_01_UpperBody_D 2048, T_CriminalHeavy_01_UpperBody_S 2048 | — |
| `CH_TKY_Crim_Heavy.face_static_SP_Body_posed` | 7525 | Static only | MI_CrimHeavy_SP_Cloth_Lower, MI_CrimHeavy_SP_Cloth_Upper, MI_CrimHeavy_SP_Skin_Upper | T_CriminalHeavy_01_Lowerbody_N 2048, T_CriminalHeavy_01_Lowerbody_D 2048, T_CriminalHeavy_01_Lowerbody_S 2048, T_CriminalHeavy_01_UpperBody_N 2048, T_CriminalHeavy_01_UpperBody_D 2048, T_CriminalHeavy_01_UpperBody_S 2048 | — |
| `CH_TKY_Crim_Heavy.Static_Heavy_Bindpose2` | 10853 | Static only | MI_Crim_Heavy | T_CriminalHeavy_01_N 2048, T_CriminalHeavy_01_D 2048, T_CriminalHeavy_01_S 1024 | — |
| `CH_TKY_Crim_Heavy.Static_Heavy_Bindpose3` | 14373 | Static only | MI_CrimHeavy_SP_Cloth_Lower, MI_CrimHeavy_SP_Cloth_Upper, MI_CrimHeavy_SP_Skin_Upper, MI_Scalp_LayeredHair01, MI_Scalp_LayeredHair02, MI_Scalp_LayeredHair03, MI_Scalp_LayeredHair04, MI_Crim_Heavy_jSkin, MI_Crim_Heavy_SP_Eyes, unlitAlpha, MI_Crim_Heavy_SP_Teeth | T_CriminalHeavy_01_Lowerbody_N 2048, T_CriminalHeavy_01_Lowerbody_D 2048, T_CriminalHeavy_01_Lowerbody_S 2048, T_CriminalHeavy_01_UpperBody_N 2048, T_CriminalHeavy_01_UpperBody_D 2048, T_CriminalHeavy_01_UpperBody_S 2048, _T_CrimHeavy_SP_Scalp_Diffuse_02 1024, _T_CrimHeavy_SP_Scalp_Diffuse_01 1024, _T_CrimHeavy_SP_Scalp_Diffuse_03 1024, _T_CrimHeavy_SP_Scalp_Diffuse_04 1024, T_CriminalHeavy_01_Head_N 2048, T_CriminalHeavy_01_Head_D 2048, T_CriminalHeavy_01_Head_TM 256, T_CriminalHeavy_01_Head_S 2048, lashes3 256 | — |
| `CH_TKY_Crim_Jacknife.JK_Static05` | 14019 | Static only | MI_Jackknife_Teeth, MI_Jackknife_Body, MI_TKY_Crim_Prowler_Eyes, M_Jackknife_Eyeshade, MI_Jackknife_jSkin, MI_JackKnife_Hair | T_TKY_CriminalProwler_01_N 2048, T_TKY_CriminalProwler_01_D 2048, T_TKY_CriminalProwler_01_TM 256, T_TKY_CriminalProwler_01_S 1024, hair01 1024 | — |
| `CH_TKY_Crim_Jacknife_1P.CH_TKY_Crim_Prowler_s` | 1152 | Static only | M_JK | Jackknife_1P_N 2048, Jackknife_1P_C 2048, Jackknife_1P_S 2048 | — |
| `CH_TKY_Crim_Jacknife_1P.jackknife1p_hand` | 3652 | Static only | M_JK, MI_Skin_Prowler1P | Jackknife_1P_N 2048, Jackknife_1P_C 2048, Jackknife_1P_S 2048, male_1p_N 2048, FingerMask_1 256, FingerMask_2 256, FingerMask_3 256, male_1p_C 2048, male_1p_S 2048, Female_1p_SpecPower 256 | — |
| `CH_TKY_Crim_Jacknife_1P.jackknife1p_hand2` | 7080 | Static only | M_JK, MI_Skin_Prowler1P | Jackknife_1P_N 2048, Jackknife_1P_C 2048, Jackknife_1P_S 2048, male_1p_N 2048, FingerMask_1 256, FingerMask_2 256, FingerMask_3 256, male_1p_C 2048, male_1p_S 2048, Female_1p_SpecPower 256 | — |
| `CH_TKY_Crim_RB.crimRB1` | 10285 | Static only | MI_TKY_Crim_RB, MI_TKY_Crim_RB_Eyes | T_TKY_CriminalRB_01_N 2048, T_TKY_CriminalRB_01_D 2048, T_TKY_CriminalRB_01_S 2048 | — |
| `CH_TKY_Crim_RB.crimRB_body` | 6693 | Static only | MI_Crim_RB_Cloth | T_TKY_CriminalRB_01_N 2048, T_TKY_CriminalRB_01_D 2048, T_TKY_CriminalRB_01_TM 256, T_TKY_CriminalRB_01_S 2048 | — |
| `CH_TKY_Crim_RB.crimRB_body2` | 11853 | Static only | MI_Crim_RB_Cloth, MI_TKY_Crim_RB_Eyes, jocSkinner, MI_Crim_RB_Teeth, M_RB_Eyeshade | T_TKY_CriminalRB_01_N 2048, T_TKY_CriminalRB_01_D 2048, T_TKY_CriminalRB_01_TM 256, T_TKY_CriminalRB_01_S 2048, T_TKY_CriminalRB_Teeth_M 64, T_TKY_CriminalRB_Teeth_D 512 | — |
| `CH_TKY_Crim_RB.crimRB_head_default` | 4364 | Static only | MI_TKY_Crim_RB_Eyes, MI_Crim_Rb_Face, MI_Crim_RB_Teeth | T_TKY_CriminalRB_01_N 2048, T_TKY_CriminalRB_01_D 2048, T_TKY_CriminalRB_01_TM 256, T_TKY_CriminalRB_01_S 2048, T_TKY_CriminalRB_Teeth_M 64, T_TKY_CriminalRB_Teeth_D 512 | — |
| `CH_TKY_Crim_RB.crimRB_head_smile` | 4364 | Static only | jocSkinner, MI_TKY_Crim_RB_Eyes, MI_Crim_RB_Teeth | T_TKY_CriminalRB_01_N 2048, T_TKY_CriminalRB_01_D 2048, T_TKY_CriminalRB_01_TM 256, T_TKY_CriminalRB_01_S 2048, T_TKY_CriminalRB_Teeth_M 64, T_TKY_CriminalRB_Teeth_D 512 | — |
| `CH_Whiteroom.ball` | 760 | Static only | MI_Ambient | T_TKY_Cop_SWAT_N 2048, T_TKY_Cop_SWAT_S 2048 | — |
| `CH_Whiteroom.ball_white` | 760 | Static only | MI_Ball_White | — | — |
| `CH_Whiteroom.Black` | 760 | Static only | MI_Ball_Black | — | — |
| `CH_Whiteroom.groundPlane` | 96 | Static only | MI_GRND | — | — |
| `CH_Whiteroom.house01` | 44 | Static only | None | — | — |
| `CH_Whiteroom.Sky_Dome` | 420 | Static only | M_Sky | — | — |
| `CH_Whiteroom.wall01` | 12 | Static only | None | — | — |
