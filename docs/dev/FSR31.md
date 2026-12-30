# FSR 3.1 in DXVK

See [player settings and measurements](../FSR.md) and [the input contract](TEMPORAL_AA.md). Selection uses `Graphics.EdgeSmoothing=3`. The renderer exposes an allocation-free `IUbFsrSupport` query even when no pass is active. The menu also checks the input and effects modules and readable depth. IDs 4, 5 and 6 remain reserved.

The game keeps its own MSAA preference. The two resource constructors at `18B8627` and `130E7E8` read one sample after both original instructions are verified. The early selection disables the ordinary scale and supersampling hooks before either can install. The native path leaves target dimensions alone. A smaller `SceneScale` uses a fixed-point percentage with two decimals and rounds both axes independently. The SDK computes the jitter length from the actual widths. At 2560×1440, 73.1% gives 1871×1053 and 14 phases.

## Renderer

[Patch 0012](../../third_party/dxvk/0012-fsr3.patch) builds the [MIT upscaler](../../third_party/fsr3) as a static library. The host is FidelityFX SDK 1.1.4, effect 3.1.4. The Vulkan backend implements just its resource, pipeline, staging and job callbacks on DXVK's device and command list. It needs no second queue, external process or frame generation. The [build](../BUILDING.md) uses glslang. Generated headers stay in the build directory.

* The private [IUbFsr ABI](../../src/render/fsr3_api.h) checks version and size. The 72-byte x86 frame contains D3D9 pointers. Vulkan handles stay in the renderer and retain their full width. The opaque SDK context lives on the heap, aligned to 16 bytes. The upscaler-only build caps SRV and UAV arrays at 12 each to reduce x86 stack and context use. Layout creation bounds-checks reflected counts.
* Setup and Reset create the context and the seven or eight required pipelines. The selected GPU must support the required compute subgroup operations and extended storage formats. FP16 arithmetic is optional. Use FP32 for both pyramids because the SDK's half-precision SPD stores are empty. RCAS uses FP32 and zero additional sharpness, the zero-initialized API value. The GLSL luma-history storage declaration matches AMD's RGBA16F allocation. The final store restores current FP16 scene alpha at the corresponding point sample.
* The consumer uses linear HDR color and SDK auto-exposure for both SDR and HDR output. Forward infinite depth, backward unjittered motion in render pixels, unit motion scale, milliseconds, near plane and vertical FOV come from the producer. The working conversion is 0.02 meters per game unit. Masks may alias. A missing mask selects the SDK's zero mask.
* Resolve copies frame metadata and passes strong image references through EmitCs. The command stream ends the active render pass, transitions the inputs and destination, records compute and transfer dependencies, then restores the DXVK layouts. Private storage images use GENERAL. The output copy goes to the distinct D3D9 target. A command-list ticket protects each slot's descriptors and mapped constants until retirement. No fence or query wait is used. Optional GPU timestamps use `DXVK_UNBOUND_FSR_TIMINGS=1`.
* For unequal sizes the world borrows smaller default-pool targets after captures. The view and original targets return before group 5. A resolve may have exchanged the read and write texture wrappers in the meantime. On both size changes, reattach each write surface to its current texture's level zero. The native output goes to the restored SceneColor. The HUD and menu stay downstream. A rejected view restores the original targets. A late renderer error copies the current picture and suspends the pass. A failed producer restores with a spatial copy. SMAA skips only pictures marked resolved.

The driver-facing setting `DXVK_UNBOUND_FSR31` is private. A value of 1 chooses Native and `s7310` means 73.10%. Values 2, 3 and 4 exercise the SDK Quality, Balanced and Performance presets in the harness. At 1440p the four SDK sizes give 8, 18, 23 and 32 phases, respectively. A user percentage such as 67% can give a different count from an exact two-thirds ratio.

## Verification

`tests/fsr3_test.cpp` checks the view and write-surface exchange, malformed requests, forwarding, fallback, reset and sample selection. The hidden-window renderer test uses the real x86 DLL. It also probes the disabled device and exercises a custom size.

In an x86 MSVC prompt at the repository root, after building the renderer, run the following in an isolated directory on a Vulkan machine.

```bat
mkdir build\fsr-test
cl /nologo /std:c++20 /O2 /EHsc /Fobuild\fsr-test\ /Febuild\fsr-test\fsr3_gpu.exe tests\fsr3_gpu.cpp d3d9.lib user32.lib
copy build\dxvk\build-x86\src\d3d9\d3d9.dll build\fsr-test\
pushd build\fsr-test
fsr3_gpu.exe
popd
```

The hidden-window test uses no game assets. Each scene runs 32 pictures with Halton jitter and known backward motion for the moving objects. It compares linear color over the final eight pictures with an independently sampled 4×4 grid at each output pixel. The point baseline uses the current low-resolution sample. The test also checks invalid calls, reset, resize, the input after resolve and exact scene alpha including non-integral ratios. The readbacks are confined to the test.

| Mode | Still MAE | Bar MAE | Box MAE | Point baseline, same order |
| --- | ---: | ---: | ---: | --- |
| Native | .004632 | .006481 | .007316 | .015408 / .016833 / .017207 |
| Quality | .011636 | .016027 | .015142 | .026687 / .029028 / .030894 |
| Balanced | .013737 | .016801 | .016981 | .026972 / .029616 / .031565 |
| Performance | .015599 | .018408 | .018681 | .028756 / .031664 / .033467 |
| 73.1% | .011014 | .012739 | .013939 | .022984 / .025014 / .026944 |

Output was 384×216, with 400×216 for Performance to exercise resize. The device selected FP16. These are image comparisons. They do not establish game performance.

## Delay and timing

The input harness pairs WorldInfo real time (+C38) with the scene's real time (+28). World time (+20) happened to match on the fixed camera but diverged on Escape. Use complete pairs only. See [the delay method](INPUT_DELAY.md) for what the GPU completion marker covers.

The original Edge native comparison went from 1.261 to 1.866 ms per picture and 3.92 to 6.38 ms from input to completion. At the original 3.112 picture intervals of latency, the extra frame time accounts for 1.88 ms. That leaves 0.57 ms overall. Within that total, Present return to completion went from 0.642 to 1.780 ms, or 0.509 to 0.954 picture intervals. The extra fraction represents about 0.83 ms at the new rate, partly offset elsewhere. This interval includes GPU execution. It cannot establish a count of queued pictures.

Patch 0009 reports pacing. With Anti-Lag 2 active, DXVK already limits frame latency to one. In a fixed Edge test with Frames plus native FSR, LateInput reduced delay from 6.65 to 5.41 ms (519 to 522 FPS). The GPU interval after Present held at 1.84 ms. Time from collecting input to beginning the scene fell from 2.38 to 1.19 ms. A separate native Ultra Escape pair measured 5.57 vs 5.65 ms. Leave pacing defaults alone.

The [player measurements](../FSR.md) use Edge SWAT_Response at `@view -28500 2220 7280 -2350 6350` (4.5 to 14.5 s) and Escape ChaseFlyby (12 to 22 s). End-of-run free virtual space averaged 1438 vs 1428 MiB on Edge and 1278 vs 1318 MiB on Escape, MSAA first. On fixed Edge with Frames unchanged, three pairs averaged 749 vs 761 FPS, 598 vs 620 for the slowest 1%, 1.335 vs 1.314 ms and 3.96 vs 3.91 ms input to completion before vs after.

For a game regression, hold W on Edge, Rooftop_Action from 0.25 to 2.0 seconds at a fixed 1/62 step. Check the fence, then look for incorrect colour at 2.20 and 2.90 seconds. Test an odd number of scene read/write swaps. On device reset, release producer targets, the reduced set, descriptor owners and history. Changing from 2560×1440 to 1920×1080 and back must recreate the correct pair of dimensions.
