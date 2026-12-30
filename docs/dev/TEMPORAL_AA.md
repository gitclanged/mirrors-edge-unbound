# Temporal AA inputs

[FSR 3.1](FSR31.md) consumes one lit main view. The producer installs its hooks only when selected or explicitly enabled for development. Off and SMAA use the ordinary scene path.

## Contract

[Version 1](../../src/render/temporal_inputs.h) is a local x86 ABI. The consumer registers `ub::temporalResolve` and `ub::temporalOutputSize` once during startup. At `CE7614` the render thread lends the textures for this call. Record the result before group 5 reads this picture. Retain underlying images until retirement. Never wait for the GPU or queue another picture.

* All textures are single-sample level zero, top left origin, full extent. Input size is `renderWidth × renderHeight`. `sceneColor` is linear HDR D3DFMT_A16B16G16R16F in both output modes. Alpha carries scene information needed by DOF. Preserve it in the output.
* `depth` is D3DFMT_R32F, forward infinite device depth **already normalized** to `1 - nearPlane / viewZ` (near 0, infinity and sky 1). The producer removes the engine's 0.999 asymptote. Do not divide again. Near distance is in game units. Use the SDK's forward infinite-depth flag.
* `motion` is D3DFMT_G16R16F, previous minus current **unjittered render pixels**, positive right and down. Use scale (1,1), no jitter cancellation. `jitterX,Y` are current raster displacement in those same axes and pixels. The NDC shift is (2X/width, −2Y/height). `verticalFov` is radians. `elapsedMs` is elapsed picture time in milliseconds. Nonzero `reset` discards prior history.
* `reactive` and `composition` are D3DFMT_L8 (VK_FORMAT_R8_UNORM, read R). Zero permits history. One marks highly reactive or unreliable coverage. A null mask during camera-only bring-up means all zeros. These inputs may alias each other and are read-only.
* The consumer writes a distinct linear RGBA16F output. At equal sizes the producer copies the result back to SceneColor. At unequal sizes the consumer restores the native scene targets and copies the output before returning. Success marks this present so the downstream spatial pass can skip it. Failed setup leaves SMAA available.
* Query dimensions and `temporalPhases` before applying jitter. The SDK supplies the cycle length. Use Halton bases 2 and 3 starting at index 1, with the origin shifted by half a pixel. First picture, camera cuts, different view state, pawn or scene, invalid transforms, skipped presents and device reset invalidate history.

## Frame order on 1.0.1.0

1. Tag the main submission at `CE8221` on the game thread. Check the local controller, world, streamed parts and scene identity. Permit paused time, photo cameras and locked in-engine cinematics. Reject loading, dead pawns and unsupported views. An eight-slot ticket list transfers identity to the render thread. A rejected submission advances the generation.
2. The renderer runs captures, then `CE32F0` builds visibility and previous-view state. Apply subpixel displacement after that to the copied world-to-clip transform used by the depth pass (`CE5629`) and base pass. Keep CPU frusta, projection parameters used for caching, shadow views and the source player view unchanged. Depth-tested occlusion boxes must track their depth buffer. The actor list update at `CE763F` is later and CPU-only.
3. Use the world pre-fog callback at `CE743A` after opaque lighting, before translucency and the foreground depth groups. Read the actual single-sample INTZ surface (scene targets +0x88). Save depth here because a later group can clear it. D3D depth increases into the scene. For row-vector projection P, device depth d = P22 + P32 / viewZ, near = -P32 / P22, far = P32 / (1 - P22) when P22 > 1, infinite for this game's P22 = 0.999. Values at or above that asymptote are directions. For SDKs expecting the infinite far plane at one, divide by P22 and saturate. The measured near distance was 10 game units. The FP16 scene alpha is a lower precision alternative. Do not resolve MSAA depth for temporal AA.
4. At `CE7614`, after the group loop and scene resolve, read linear FP16 SceneColor (`1FFCC58`) before group 5 post-processing. Keep haze, DOF/bloom, tone mapping and Td motion blur downstream when assigned to group 5. Earlier proxy groups have already run. HDR and SDR share this input. The tone mapper can write directly to the viewport or use DefaultColorUI FP16 ping-pong. HDR carries extended sRGB until the DXVK present conversion. RenderFinish and then SMAA run before Canvas and HUD. Leave UI, subtitles and presentation alone.

## Object motion

The dynamic base-pass call at `CE0E61` supplies a primitive, a material, a vertex factory and an indexed section. Record a successful submission only in the selected view. Read the active vertex shader's CTAB once and get the actual constants from D3D9. The shader, declaration, group, viewport, topology and stream checks restrict replay to ordinary position, CPU skin and GPU skin layouts. The key includes primitive, material, vertex factory, depth group, index buffer and index range. A change of static vertex stream or offset also breaks correspondence. Keep D3D references through the next picture. A missing or ambiguous match on a supported mesh writes zero motion and full rejection. Unchanged rigid world sections keep the camera field.

* For a paired CPU stream use POSITION0 and POSITION1 from the current and previous drawn buffers. Track completed uploads at `1091251` for skin and `108AD90` for the alternate cloth copy. A missing or superseded generation loses correspondence. This covers both stock and smoothed uploads without sampling a simulation pose.
* For a GPU stream save 75 three-row joint matrices from the draw. Feed current and previous palettes in one vertex texture, one row per section. Blend four byte-indexed joints using the original normalized weights. Use each draw's own LocalToWorld and ViewProjectionMatrix on both paths.
* Replay group 1 against world INTZ before fog. At `CE7598` finish later groups against their own depth, including Faith's group 2 and 3 draws. Clip fragments that disagree with that group's depth. Interpolate previous clip XYZW through the current raster before division. Remove the phase displacement from the resulting backward pixel motion. Update normalized depth at covered samples. Reject history across depth discontinuities using a separate previous normalized depth texture.
* At `CE7614` compare the final scene with reprojected colour from the previous raw raster, including the phase delta. Save one byte per pixel after the same bounded square-root mapping used by the diagnostic. Weight RGB by 0.42, 0.41 and 0.17 to retain sensitivity to red. Change ramps from zero response at 0.025 to full at 0.14, falling to 0.085 at 24 pixels of motion. Reject off-screen history. Combine by maximum with the depth and correspondence rejection and supply the same R8 image for both masks. This heuristic can reject aliased edges, and it can miss small changes or a change of hue with the same weighted brightness.

The render thread keeps two lists of 128 sections. It inspects at most 512 candidate draws per view, counting duplicates and unsupported layouts. Once either limit would be exceeded, the remaining draws bypass collection and replay. The pass rejects history for that picture and discards partial poses. Masks and history are fixed by image size, independent of fragment count. The overflow test feeds 6,800 draws through both limits. Draws outside the supported layouts have only the scene-colour fallback. In particular, debris simulation slots can move during removal. The batched glass and particle draw has no verified association between a specific shard on screen and the final interpolated transform in `debris.cpp`. Never use a physics step or a reused slot as the previous picture. Device reset drops the lists, palette, retained shaders and all default-pool targets. Reset history on the first valid picture after any discontinuity.

At native 2560×1440, motion and both normalized depth surfaces use 42.19 MiB. The two mask surfaces and two one-byte colour surfaces use 14.06 MiB together. The palette starts at 64 KiB and grows to at most 1 MiB. A registered consumer needs a further 28.13 MiB for full-size output. Private accumulation and capture targets are separate diagnostic costs.

## Engine velocity

The ordinary route at `CE6E1C` tests group 1 and `1FFA8AC`. The alternative split route calls the same `107F900` at `CE70AB`. Even with a velocity target (+0xD8), each view needs a requesting proxy (+0x668, set during view construction). The pass walks filtered static lists (`107F430`) and visible dynamic entries (+0x2E8) with velocity and group relevance. It binds a previous view projection (+0x680), PreviousLocalToWorld and blur-specific scales. This does not supply previous deformed vertex positions or the other depth groups. TdMotionBlur is a separate screen effect. Do not force the engine pass on or infer motion in pixels from its output.

## Diagnostics

Use a development build with `EdgeSmoothing=1`, MSAA off, a fixed scene size and readable depth. The player-facing FSR setting takes precedence over diagnostic modes. `UNBOUND_Harness_Temporal=1` runs the producer, 2 adds diagnostic accumulation, 3 uses a 4×4 reference grid and 4 omits displacement. The diagnostic cycle remains 16 samples. Set `UNBOUND_Harness_TemporalTrace=1` for history and view logs. Keep readback disabled for timings.

For modes 2–4, set `UNBOUND_Harness_TemporalDump` to a writable binary file and `UNBOUND_Harness_TemporalAt` to a level time in seconds. This explicitly enables blocking readback once, after the pair is complete. Never time a dump. Use `python tests/temporal_pairs.py pair.bin` with NumPy to render previous, warped, current, 4× error and accumulated PNGs. Depth is logarithmic from white near to black at infinity. Motion uses gray for zero with red for right and green for down, logarithmically compressed. For the still test pass `--reference grid.bin --single unshifted.bin` from modes 3 and 4. It checks that the view and projection match. The reference averages 16 independently rasterized subpixels at native resolution. It preserves LOD but cannot freeze animation across samples.

Mode 2 with `UNBOUND_Harness_TemporalExact=1` takes the first continuous pair crossing the requested time, at any phase. Without it, capture ends at phase 15. `UNBOUND_Harness_TemporalTrace=1` logs entry, exit, camera cuts, changes of projection and release of device resources. Use `--region LEFT TOP RIGHT BOTTOM` in pixels, excluding right and bottom. New files append the byte mask and the original camera-only RG16F field after the private history. The parser also reads the older 32-byte-per-pixel captures. In `region.png`, the top row is previous and current, the middle row is camera-only and object-corrected reprojection, and the bottom row is their respective absolute errors amplified four times. The comparison includes all common in-bounds pixels before any rejection. Accepted-only figures exclude every nonzero mask value. They measure a subset, and the consumer may weight those pixels differently.

## Object replay reference

These measurements predate player FSR. They use the 16-phase diagnostic and the earlier mask thresholds. See [the comparison script](../../tests/temporal_pairs.py).

The last build cached declaration checks, batched transform updates, skipped redundant render state changes and avoided sampling joints with zero weight. It used centred jitter and the one-byte colour history. The same boxes and harness requests gave the following results. Each row compares the two fields captured together. Separate runs can differ in simulation time. The still pair measured 2.13871 raw, giving a full-box goal of 3.20806.

| Region | Raw | Camera | Object | Nonzero mask | Zero-mask error |
|---|---:|---:|---:|---:|---:|
| Punch | 16.5667 | 14.3486 | 6.9966 | 10.39% | 0.8677 |
| Jump | 12.9414 | 24.2083 | 3.2075 | 9.13% | 0.7849 |
| Running legs | 8.0192 | 7.9492 | 2.4740 | 6.53% | 0.5340 |
| Soldiers | 2.7448 | 2.5160 | 1.2065 | 3.42% | 0.4484 |
| Shards | 4.3618 | 4.6989 | 4.6989 | 9.89% | 1.4679 |
| Moving lift | 0.3586 | 2.2855 | 0.0811 | 0.00% | 0.0811 |
| Opening lift door | 4.0011 | 3.6137 | 2.6229 | 4.28% | 1.2233 |
| Train outside | 15.7617 | 15.6812 | 8.7915 | 40.16% | 5.4943 |

The door pair used the lift box at 7.247–7.253 s, HDR, 144 FPS and Original 62. The moving edge changed motion on 15% of the box, with error there falling from 7.18 to 0.58. The remaining pairs used the previous 62 FPS capture settings. Jump is within 0.001 of the threshold in this one sample. Punch, train and shards miss. The zero-mask subset is diagnostic only.

On the 41.4% of the punch box where replay changed motion, error fell from 19.99 to 2.15. The uncovered roof still contributes to the full-box score. The punch mask responded to 96.0% of samples with error above 8. In the shard box no vectors changed. The mask responded to 84.3% of samples above 8, leaving some visible glass unmarked. For train samples above 8, 69.0% got a nonzero mask but mean response across those samples was only 0.069 on a 0–1 scale. The train still misses even on the zero-mask subset. Held items in first person, cranes, loose paper, banners, steam, screens and the red fade need separate evidence. No end-to-end reconstruction was tested.

## Future providers

FSR 4, DLSS and XeSS have reserved method IDs and no player implementation. A helper would need explicit adapter and format checks, generation-scoped lifetimes and a same-picture deadline. Never queue a late result.

`tests/temporal_roundtrip.cpp` builds twice against Vulkan-Headers. The x86 parent exports one 2560×1440 RGBA16F image (30,146,560 bytes) and one timeline semaphore to an x64 child on the same RX 7900 XTX. Both poll completion before queueing a wait. Wall time includes release, helper acquire/release, parent reacquire and local fence. No image copies, pixel access, vendor dispatch or extra frame. Polling belongs only in this benchmark.

Three 512-trip runs after 32 warm-ups between lab launches took **163 / 162 / 156 µs median**, 247 / 578 / 371 µs mean and 1,677 / 8,113 / 4,011 µs p99. Processes ran below normal priority on shared test cores with game startup nearby. Blocking host waits in an earlier version timed out the benchmark. These measurements include scheduling delays. End-to-end game latency remains untested. Even the median consumes about 10% of a 1.68 ms picture. Measure missed deadlines in game before considering a helper default.
