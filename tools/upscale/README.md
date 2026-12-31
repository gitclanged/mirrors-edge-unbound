# Optional 64-bit upscalers

The game and Unbound's D3D9 renderer run in a 32-bit process. The Vulkan
upscaling libraries run in a separate 64-bit process on the same adapter.
[Patch 0013](../../third_party/dxvk/0013-upscale64.patch) adds a private
device query for the [bridge](upscale_api.h). Patch 0012 still handles FSR 3.1.
See [player settings](../../docs/FSR.md). The first working build passed the Escape flyby and helper kill check.
The revised handover uses protocol 4. Rebuild both ends together. It still
needs a live timing run.

## Build

Use the [renderer build](../../docs/BUILDING.md) on a fresh recursive DXVK
checkout. `tools/build_dxvk.py` applies 0001 through 0014 and stages
`protocol.h` and `upscale_api.h`. No 64-bit vendor libraries enter that build.

Setup builds the FSR 4 helper for Graphics. For standalone tests, build it with Visual Studio 2022, x64 Windows tools,
Vulkan headers, glslang and AMD's FidelityFX SDK 2.4.0. Point `UPSCALE_KITS`
at an external folder containing `fsr4-2.4.0/Kits/FidelityFX`. Set
`VULKAN_INCLUDE` to the folder containing `vulkan/vulkan.h` and `GLSLANG`
to the full path of `glslang.exe`. From the repository root run

```bat
tools\upscale\helper\build.bat build\helper release
```

For a private test build omit `release`. Only that build writes
`upscale64.log` and `upscale64_probe.log` beside the helper. It also accepts
`UB_UPSCALE_TEST_DIR` pointing at the external `signedbin` directory.

In a separate test or distribution folder place these files together.
Keep the kits and their files outside the repository.

* The x86 `d3d9.dll` from the renderer build
* The x64 `upscale64.exe`
* AMD's `amd_fidelityfx_loader_vk.dll` and `amd_fidelityfx_upscaler_vk.dll`

The standard helper includes FSR 4 only. For experiments, the third argument
`extras` enables `UB_UPSCALE_EXPERIMENTAL`. That build also needs the external
`xess-3.0.2` and `dlss-310.9.16` SDK directories. Provide `libxess.dll` or
`nvngx_dlss.dll` beside the helper when testing the corresponding method.
DLSS and XeSS have no verified in-game result. There are no new INI keys.

## Selection and lifetime

* The Graphics page requests a check when FSR 3.1 and the temporal inputs
  are available. The renderer starts one short probe per method and caches
  the results per adapter. It accepts only a tagged positive reply for
  that exact method. The helper checks Win32 image sharing, timeline
  semaphores and the requested provider. It creates a context and submits
  a scratch picture before reporting success. The AMD loader must report
  version 4. A probe cannot establish visual quality or all resolutions.
* `EdgeSmoothing` values 4, 5 and 6 identify FSR 4, DLSS and XeSS. Only a
  selected helper method requests a render pass. The loader sends
  `SceneScale` in hundredths of a percent. The render dimensions drive
  FSR 4. The experimental providers also receive the nearest quality tier.
  The game supplies linear HDR, forward infinite depth, unjittered backward
  motion in render pixels, a shared reactive and composition mask, jitter,
  near plane, vertical FOV and elapsed milliseconds.
* The renderer exports dedicated Win32 images, a timeline semaphore and an
  anonymous mapping. Only the listed handles reach the windowless child.
  One watcher starts it and monitors progress. A kill-on-close job and a
  host process handle cover shutdown. A device reset releases the old pass.
  Recorded work retains its own images until retirement. The next size
  starts with new images, metadata, timeline, latch and temporal history.

## Completion and fallback

For index `k` the renderer writes a nonzero PENDING token and the inputs,
releases the shared images and signals `2k+1`. The helper waits on the GPU,
renders, releases the output and changes the matching token to FINISHED.
The helper thread sleeps on an auto-reset event for new input and waits
on the fence for GPU completion. During normal operation that thread signals `2k+2`. This keeps a
killed helper from leaving a pending GPU timeline signal behind. The
renderer waits on the GPU only. DXVK records the copies and dispatches
through command-list methods so even an otherwise empty execution buffer
is submitted.

A helper still starting gets local smoothing. After 20 seconds without a
ready reply, process death, explicit failure or a stalled odd timeline,
the watcher stops accepting new pictures. The stall limit is 2 seconds
for the first picture and 100 ms thereafter. A paused game at an even
value is safe. The watcher advances only odd values to the next even
value, up to the last reserved picture. That signal by itself never
authorizes output. The renderer atomically closes each pending token and
uses helper RGB only for that picture's FINISHED value. The resolve shader
reads alpha and fallback color directly from the game's original image,
which is never exported. If a sampled view or retired descriptor is
unavailable it uses a private copy. Later rejected views
take the loader's normal SMAA fallback.

## Checks

Run `test.bat upscale_test menu_test fsr3_test` for the CPU simulation,
filtered choices and existing FSR contract. The simulation includes a
control that bypasses the completion token. It cannot validate a driver,
cross-process memory visibility, image quality or latency.

For an isolated development run, `DXVK_UNBOUND_UPSCALE_TRACE=1` reports
the first GPU latch decision when that command list retires. With the test
helper and a calibrated device clock, DXVK logs one row of median GPU
times in microseconds per 256 pictures. The row covers the input copies
and release, gap to the helper queue, acquisition and layout setup, provider
dispatch, commit and release, gap back to the game, final resolve and output
copy. Gaps include scheduling and synchronization. They do not isolate CPU
time or prove the GPU was idle. The direct count records pictures that
skipped the extra color copy. Samples use the same adapter clock with
matching picture numbers and valid timestamp bits. Reads skip missing data.

Confirm a
finished latch, advancing helper completions, a fully loaded level and a
visible scene. Compare the same scene and scale with FSR 3.1. Stop the
specific helper during play, then check for current pictures and SMAA.
Also test a late or stalled child and change resolution while it starts
and while it renders.

`bridge_test.cpp`, the top-level `build.bat` here and `shaders/` are the
earlier standalone experiment. They do not implement the production
protocol and do not ship with the game.
