# Supersampling

Set `Supersampling` in `[Graphics]` and restart. Use **100** for the original size, or **125**, **150**, **175** or **200** for that percentage of both dimensions. Other values select 100. At 200 the card shades four times as many pixels. Try it with the game's anti-aliasing off first. It leaves the game's MSAA choice intact. There is no frame history.

The setting belongs to the Speed part with SceneScale. Both modules must be on. A fixed `SceneScale` below 100 takes precedence. Otherwise `KeepFps` can lower the scene from the selected size right through native to `SmallestScene`, then recover. With both sizing features at their defaults no scaling hooks, shaders or targets are installed.

## How it works

* A scene that fills just one axis can use supersampling. The startup movie can be smaller on both axes. At a one-to-one scale the game draws the final picture directly. If a display reset makes the enlarged view too big for the available buffers, the fallback keeps the letterbox or pillarbox offset only in the viewport. The scene target starts at (0, 0).
* On scene target initialization the game first creates its ordinary set. Supersampling tries larger replacements in descending steps, retaining the original until every texture, write surface and depth surface is ready. The replacements are in `D3DPOOL_DEFAULT`. A failed candidate releases all its allocations. Check the requested and actual sizes in `unbound.log`. The game owns the new references and releases them on reset. The one-time overlap of native and enlarged targets raises peak video memory.
* The engine's percentage clamp at `0xB31C70`, the projection and the player's view are unchanged. The renderer constructor also clamps to the backbuffer. Immediately after construction, the copied view's integer rectangle tells a planar mirror how much of its own target to fill. After captures, before InitViews, only the main 3D copy gets the larger scene dimensions and UV scale and bias. The original bars or the FillScreen rectangle determine the destination. A paused menu, a partial load and a separate capture keep their original views.
* Scene depth, colour, light attenuation, velocity, half-size fog and occlusion and quarter-size bloom buffers follow the allocation. Shadow atlas, exposure pyramid, character probes, mirror captures and display depth keep their own sizes. RenderFinish uses the engine's scaling path. For a tone-mapped view the last quad averages texel coverage in linear light, decoding and encoding extended sRGB without clipping HDR. Edge smoothing then runs at output size, before Canvas, subtitles, menus and counter.
* Floor reflections trace at half the display dimensions while the apply pass uses the full scene viewport. AO and contact shadows use the scene depth with world-space radii. The city pass can trace more rays at higher settings.

## Cost at 2560 × 1440

Escape ChaseFlyby, level seconds 10–20, fully loaded, one uncapped run per cell, RX 7900 XTX, DXVK, HDR, Anti-Lag 2 active. The 1% low is the reciprocal of the average of the slowest 1% of intervals between render ends. GPU and render-thread times overlap. Delay measures a synthetic mouse count to GPU completion, excluding display latency. The measurements preceded the planar mirror fix below.

| Preset | % | FPS | 1% low | Frame ms | GPU ms | Render ms | Delay ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| Frames | 100 | 1105 | 627 | 0.905 | 0.714 | 0.723 | 2.81 |
| Frames | 125 | 867 | 639 | 1.154 | 0.994 | 0.772 | 3.91 |
| Frames | 150 | 645 | 477 | 1.549 | 1.389 | 0.799 | 4.64 |
| Frames | 175 | 429 | 325 | 2.333 | 2.178 | 0.779 | 5.56 |
| Frames | 200 | 315 | 258 | 3.176 | 3.020 | 0.778 | 6.87 |
| Ultra | 100 | 597 | 220 | 1.676 | 1.519 | 0.808 | 4.84 |
| Ultra | 125 | 413 | 319 | 2.419 | 2.271 | 0.816 | 5.68 |
| Ultra | 150 | 283 | 232 | 3.528 | 3.378 | 0.821 | 7.42 |
| Ultra | 175 | 204 | 171 | 4.892 | 4.741 | 0.824 | 9.57 |
| Ultra | 200 | 156 | 130 | 6.413 | 6.261 | 0.833 | 11.98 |

Keep 100 for latency. For more detail try Frames at 125 with MSAA off. Ultra combines 4× MSAA with all buildings and other effects. At 200 the city pass alone reported 1,099 MiB and 2560 × 1440 rays, up from 740 MiB and 1280 × 720 rays.

## Memory at 200%

MiB of target payload, counted from distinct textures and separate surfaces, including sample count. The measured flight sets correspond to 38 bytes per scene pixel for Frames or 90 for Ultra, plus two 8-byte filter targets at (width/4 + 2) × (height/4 + 2). The second row extrapolates the same layouts. Driver overhead, swapchain, shadow atlas, city, other mod passes and map assets are outside these totals.

| Scene | One FP16 | One 32-bit depth | Frames | Ultra | Peak with native set, Frames / Ultra |
|---|---:|---:|---:|---:|---:|
| 5120 × 2880 | 112.5 | 56.3 | 548.5 | 1279.7 | 685.6 / 1599.7 |
| 7680 × 4320 | 253.1 | 126.6 | 1234.1 | 2879.4 | 1542.6 / 3599.3 |

The module checks texture limits and requires 1 GiB of free virtual addresses before and after candidate allocation. After the flight windows the lowest observed free address space was 1,336 MiB. That check cannot reserve space for subsequent map loads. Offline tests inject failure at each allocation and surface lookup, including readable depth, shared wrappers and 4× MSAA. They also exercise device limits, aspect ratios and the KeepFps controller.

## Picture checks and limits

* Edge, 2560 × 1440 SDR. A diagnostic build captured the 5120 × 2880 FP16 resolve input and the matching finished frame. An independent linear box reduction agreed within one 8-bit code value outside the crosshair. The tent softened wires. The two-lobe windowed sinc produced overshoot from −0.049 to 1.087 in linear light on a bounded source. The coverage box kept the edge within range. A 780 × 650 pause text crop was pixel-identical at 100 and 200. Both HDR flight captures had finite RGB values reaching 1.306.
* The first implementation left most of the Edge facade green. Its reflected view was already drawn by the time the main rectangle grew. The regression test runs the game's constructors and planar probe. The original ordering filled 640 × 360 of 1280 × 720. Setting the copied rectangle earlier restored all 1280 × 720 at every step and 960 × 540 at 150 on a 200 allocation. At the same Edge rooftop viewpoint in game, both 100 and 150 showed the entire reflection at 2560 × 1440 SDR, with no green area. The earlier facade motion comparison is invalid. A separate synthetic 48-frame moving railing test against an 8× reference gave RMS temporal error of 18.1, 8.8 and 6.8 display levels at 100, 150 and 200.
* Two VSync resets restored the requested size and control returned after a focus switch. Stair rails looked smoother. The HDR flight showed the city and correctly sized scene depth, FP16 colour and display output. Individual previews showed corner shading, edge smoothing and a change of reflection source. Several other effects lacked an isolated visible example. In the integrated build, both VSync resets recreated 3840 × 2160 targets at 150%. Death and a checkpoint restart returned to a fully loaded Edge chapter. A resolution change, Alt+Tab, cross-map travel, the full rate matrix and dynamic scaling still need in-game coverage.

## Letterboxed views

At 1920×1200, a 16:9 view starts at (0, 60) and covers 1920×1080.
The engine constructor at `0xCE7AB0` subtracts the viewport origin when
setting the render target. In a forced fallback with 150% buffers, setting
the target origin to (0, 60) too shifted the image down and exposed a strip
at the top. The original (0, 0) target matched the native framing.

Starting directly in this window also exposed a separate issue. Unbound
skipped the first 1920×1080 target because its height was smaller than the
window. It now skips allocation only when both axes are smaller. The mock
device tests cover both orientations, the startup movie and release. The
new startup decision still needs a repeat in the game.
