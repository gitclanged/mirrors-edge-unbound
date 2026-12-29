# Direct3D 9 Graphics Effects: Ambient Occlusion, Contact Shadows, and Edge Smoothing

Later changes: strength 0.35 is shipped. The shading reads its own 32-bit depth copy, skips the sky by depth test and open areas by a real branch, and
edge smoothing only writes edge pixels: 660/390 FPS instead of 616/374 (average, 1% low), input delay 4.46 instead of 4.74 ms, same picture.
After that both were made about 40 % cheaper with the same picture, see [What it costs](#what-it-costs-2560x1440-rx-7900-xtx).

All three effects are drawn directly by `dinput8.dll` using plain Direct3D 9 (Pixel Shader 3.0 / Vertex Shader 3.0 full-screen triangle passes) on the engine's own render thread inside `FSceneRenderer::Render`, under both **native D3D9** and **DXVK**. Without multisampling, ambient occlusion and contact shadows read the `INTZ` scene depth directly on any card; with Anti-Aliasing (or `ReadableDepth=0`), resolving depth needs `RESZ`, which DXVK offers on any card and native Direct3D 9 only on a Radeon.

## Architecture & Hook Points (`MirrorsEdge.exe` 1.0.1.0)

Shared infrastructure lives in [effects.h](../../src/render/effects.h) and [effects.cpp](../../src/render/effects.cpp) (`UB_MODULE` `"GraphicsEffects"`):

| Hook Site | Target | Type | Purpose |
|---|---|---|---|
| `0x00CE743A` | `0x00CD9DD0` (`FSceneRenderer::RenderPostProcessEffects`) | `PatchCall` (`E8`) | Runs pre-fog effects for `DPG == 1` (`SDPG_World`) right after `RenderBasePass`, `RenderLights`, and `RenderModulatedShadows`, and strictly before `RenderFog`, `RenderTranslucency` (glass/particles), and `SDPG_Foreground` (Faith's 1P body). Returns `ret \| 1` when `SceneColor` is modified so the engine resolves it cleanly. |
| `0x00CE763F` | `0x00CE67A0` (`FSceneRenderer::RenderOcclusionQueries`) | `PatchCall` (`E8`) | Runs post-scene effects right after `RenderPostProcessEffects(5, 0)` (Haze, Bloom, ToneMapping, MotionBlur) and the `RenderFinish` loop, strictly before HUD, Canvas, subtitles, and UI overlays. Skips `FX_PostProcessUI` passes (`SHOW_Lighting` + perspective check). |
| `0x00CEA330` | `FSceneRenderTargets::ReleaseDynamicRHI` | `HookFn` (7 bytes) | Releases all D3D9 render targets, shaders, vertex buffer, and vertex declaration before device reset or teardown. |
| Device vtable `+0x74` | `IDirect3DDevice9::CreateDepthStencilSurface` (slot 29) | `HookSlot` (new device) | Gives the game the surface of an INTZ texture as the scene's depth (D24S8, size of `GSceneRenderTargets`, no multisampling): the same 24 bits with stencil, but shaders can read it. No copy per picture. `[Graphics] ReadableDepth=1` (default `1`, `unbound.ini` only, restart required; `0` turns it off). |
| Device vtable `+0x40` | `IDirect3DDevice9::Reset` (slot 16) | `HookSlot` (lazy) | Belt-and-suspenders release of `D3DPOOL_DEFAULT` targets before any `Reset()` call. |

### State Management & Survival Guarantees
- **Manual state guard** (`ub::DeviceStateGuard`): saves and restores only the exact states touched (`RT0`, `DepthStencil`, `Viewport`, `VS`, `PS`, `VDecl`, `StreamSource 0`, `VS/PS` constants `c0..cN`, 12 render states, and samplers `0..1`). No `IDirect3DStateBlock9`.
- **Zero per-frame allocation**: render targets are sized once per `(device, bufW, bufH)` and reused across views and frames until resolution/device change.
- **D3D9 half-texel accuracy**: [fullscreen_vs.hlsl](../../src/render/shaders/fullscreen_vs.hlsl) shifts clip-space XY by `(-1/dstW, +1/dstH)` so integer D3D9 pixel centers interpolate exact texel-center UVs `(i + 0.5)/dstW` and exact pixel-center NDC with zero half-pixel drift.
- **MSAA compatibility (`MaxMultisamples` 2–8)**:
  - UE3 always allocates `DefaultColor` (`0x1FFCC5C`) and `SceneColorTexture` (`0x1FFCC58`) as distinct surfaces (`CreateTargetableSurface` `0x18B85C0`, `TargetSurfCreate_Dedicated`).
  - Ambient occlusion / contact shadows sample resolved `SceneColorTexture` and blend multiplicatively (`SRCBLEND = ZERO`, `DESTBLEND = SRCCOLOR`, `COLORWRITEENABLE = R|G|B`) onto live MSAA `DefaultColor`, preserving all MSAA subsamples and leaving `DefaultColor.a` (linear depth) untouched.
  - SMAA 1x resolves/copies the finished Viewport BackBuffer (or `DefaultColorUI` when `bResolveScene == 0` under a menu overlay) and leaves MSAA independently configurable.
- **Frame-rate independence**: purely spatial (no history buffer, no `dt`-dependent accumulation); output is bit-identical across 31–3968+ Hz.

## Build-Time Shader Pipeline (`build.bat`)

`build.bat` automatically compiles every `src/render/shaders/*.hlsl` using Windows SDK `fxc.exe` (`/O3`, entry `main`) into `build/shaders/<name>.h` (`g_sh_<name>`):
- Files ending in `_vs.hlsl` compile as `vs_3_0`.
- All other `*.hlsl` files compile as `ps_3_0`.

Compiled shader sizes (all well under D3D9's 512 PS 3.0 instruction slot guarantee):

| Shader | Profile | Instruction Slots | Purpose |
|---|---|---|---|
| `fullscreen_vs.hlsl` | `vs_3_0` | 6 | Half-pixel-exact full-screen triangle |
| `ao_downsample.hlsl` | `ps_3_0` | 37 (4 tex, 33 ALU) | Half-res linear depth, and a small picture of every 4th pixel of it |
| `ao_gtao.hlsl` | `ps_3_0` | 407 (36 tex, 371 ALU) | Half-res horizon AO (3 dirs × 4 steps per side) + 25 cm sun contact shadows, four taps at a time |
| `ao_blur.hlsl` | `ps_3_0` | 203 (26 tex, 177 ALU) | Separable 9-tap depth-aware blur (H + V): 4 filtered reads where the surface goes on evenly, else all 8 |
| `ao_apply.hlsl` | `ps_3_0` | 109 (12 tex, 97 ALU) | Full-res upsample: one filtered read, four judged by depth at outlines |
| `smaa_edge.hlsl` | `ps_3_0` | 69 (14 tex, 55 ALU) | Local-contrast-adapted luma edge detection, marks the pixels the other passes need |
| `smaa_weights.hlsl` | `ps_3_0` | 314 (20 tex, 294 ALU) | Crossing-edge span search, four pixels per read, + analytical trapezoidal area |
| `smaa_blend.hlsl` | `ps_3_0` | 81 (14 tex, 67 ALU) | Neighborhood blend that leaves non-edge pixels alone |

## 1. Ambient Occlusion (`src/render/ambient.cpp`)

- **Depth source**: linear clip-space `w` in `SceneColor.a` (Unreal Units, ~1 cm, positive into screen). Sky and geometry beyond 60 m (`6000` UU) are faded out smoothly from 45 m and left completely untouched.
- **Half-resolution normal reconstruction**: 4 cardinal taps with nearest-neighbour depth selection (`abs(zR - zC) < abs(zL - zC)` and `abs(zD - zC) < abs(zU - zC)`), eliminating dark outlines along depth silhouettes.
- **Horizon AO**: 3 slices × 4 quadratic-spaced steps per side (24 taps), spatial Interleaved Gradient Noise rotation and R2 step jitter, snapped to exact texel centers so reconstructed view rays match point-sampled depth. Horizon elevation `sin(h) = saturate(dot(D, N) / dist) * (1 - falloff^2)` with 60 UU radius and falloff starting at `0.55 * radius` reaches strictly `0` at `dist == radius` (zero halo beyond radius, zero flat-floor error at any viewing angle/distance). Taps 16 or more half-res pixels away go to the nearest of every 4th pixel, whose depths lie side by side below the half-res depth: neighbouring pixels scatter such taps over an area no cache holds. It is still the exact depth of an exact place, and `ambient_test` checks that the shade beside a corner stays the same at every distance (a line would wipe across walls otherwise).
- **Filtering & compositing**: separable H+V 9-tap depth-bilateral blur, then full-res 4-tap depth-guided bilateral upsample. The two depth bytes are a plain sum, so one filtered read returns the true mean shade and mean depth of the pixels it lies between. That replaces reading them one by one wherever these depths show an even surface. Strength (default `0.35`) is attenuated by up to 65% on brightly lit surfaces (`luma` 0.35–1.60) to preserve Mirror's Edge's bright white architectural surfaces while grounding pipes, vents, railings, props, and characters.

## 2. Optional Short Sun Contact Shadows (`src/render/ambient.cpp`)

Runs inside the same `ao_gtao.hlsl` pass to reuse half-res depth and reconstructed normals:
- **Sun direction**: reads `FTdDirectionalHazePostProcessSceneProxy` (`vtable 0x01D2CCA4`, `0x12D3CF0`) from `View.PostProcessProxies` (`SunPosition - ViewOrigin`, transformed into UE3 view space via `ViewMatrix`). Because Mirror's Edge enables directional haze only in outdoor sunlit zones, this automatically disables contact shadows indoors and in scenes without a sun. If the user disabled `TdSunHaze` in engine INI (`0x01FFA75C == 0`), falls back to the brightest upward-pointing `FDirectionalLightSceneInfo` (`vtable 0x01C9CC88`, `LightType == 2`) in `FScene::Lights`.
- **Raymarch**: 4 jittered steps over 25 cm (`25` UU) toward the sun, gated by `NdotL > 0.03` and sunlit `baseLuma > 0.08` so shadowed areas, tunnels, and vents receive zero spurious darkening.

## 3. SMAA 1x Edge Smoothing (`src/render/smooth_edges.cpp`)

Original 3-pass Pixel Shader 3.0 implementation (no third-party code or lookup textures required):
1. **Edge detection** (`smaa_edge.hlsl`): perceptual luma (`0.2126, 0.7152, 0.0722`) with threshold (`0.08`) and Local Contrast Adaptation (`2.0x`), early-outing >85% of pixels in flat areas. It writes nothing where no neighbour differs, and what it writes also goes into a small depth mask of our own, so the card skips the rest of the picture in the next two passes before any shader runs.
2. **Blending weights** (`smaa_weights.hlsl`): searches up to 32 pixels per side along detected edges for crossing edges (one read placed between 2 × 2 pixels weighs them 8, 4, 2, 1, which tells which of them have an edge), evaluates exact analytical trapezoidal pixel coverage for L/Z patterns, protects sharp corners, and suppresses 1-pixel-thick parallel double-edges (`above || below` on horizontal edges, `left || right` on vertical edges) so thin crane wires, bitmap text, and fine noise stay sharp.
3. **Neighborhood blend** (`smaa_blend.hlsl`): point-sampled exact weighted blend along the dominant axis; zero-weight pixels pass through bit-identically (sharpening-free, zero blurriness added in flat texture areas).

## Settings (`unbound.ini` `[Graphics]`)

All switches and strengths are read at startup (defaults shown below). `AmbientOcclusion` and `EdgeSmoothing` switch live in the menu; `ContactShadows` (set by presets or `unbound.ini`) and the strength, radius, distance, length and threshold keys (`unbound.ini` only) apply after a restart. When disabled (or strength `<= 0.001`), the hooks return immediately with zero GPU passes and the exact original picture:

```ini
[Graphics]
AmbientOcclusion=1
AmbientOcclusionStrength=0.35
AmbientOcclusionRadius=60.0
AmbientOcclusionMaxDistance=6000.0
ContactShadows=1
ContactShadowsStrength=0.35
ContactShadowsLength=25.0
EdgeSmoothing=1
EdgeSmoothingStrength=1.0
EdgeSmoothingThreshold=0.08
```

Globals in `namespace ub`: `g_aoEnabled`, `g_aoStrength`, `g_aoRadius`, `g_aoMaxDistance`, `g_contactShadowsEnabled`, `g_contactShadowsStrength`, `g_contactShadowsLength`, `g_smaaEnabled`, `g_smaaStrength`, `g_smaaThreshold`.

## What it costs (2560x1440, RX 7900 XTX)

Microseconds on the graphics card, median of 150 pictures per version, old and new taking turns, measured outside the game with
[tests/effects_gpu.cpp](../../tests/effects_gpu.cpp): real pass code of both versions, DXVK, two built scenes for the shading (with people, thin poles,
rubble, a sun) and two screenshots of the flyby for the smoothing. The old numbers match what the game's own run showed (196 and 164).

| | depth copy | half-res depth | shading | blur | onto the picture | all |
|---|---|---|---|---|---|---|
| shading, room, before | 28 | 10 | 95 | 17 + 17 | 35 | 202 |
| now | 0 | 9 + 4 | 59 | 13 + 13 | 24 | **121** |
| shading, city, before | 26 | 10 | 95 | 16 + 16 | 28 | 193 |
| now | 0 | 9 + 4 | 73 | 11 + 12 | 18 | **125** |

| | picture copy | edges | weights | blend | all |
|---|---|---|---|---|---|
| smoothing, 14.5 s, before | 18 | 20 | 100 | 15 | 153 |
| now | 18 | 28 | 25 | 8 | **80** |
| smoothing, 20 s, before | 19 | 20 | 89 | 16 | 144 |
| now | 18 | 29 | 28 | 9 | **83** |

Without the readable depth (`BENCH_COPY=1`, `ReadableDepth=0`) the shading takes 151 and 150.

The picture, in steps of 1/255: smoothing is identical in every pixel, also on random blocks. Only where the view is smaller than its target do
pixels near the border of the view differ, because the search ends there now. Not tried: a finished picture that itself is multisampled. Shading
differs by 0.05 (room) and 0.02 (city) on average, by more than 1 in 0.1 to 0.25 % of the pixels, by more than 2 in 0.01 to 0.03 %, by 5.5 at most
(5.9 with MSAA 4x), and that in the outermost row or column of the screen. (There the normal is rebuilt from pixels that do not exist, before and now.
Not looked into.) In a view smaller than its target the most is 7.1. With the camera walking 1.5 cm per picture, a pixel's shade jumps by 0.294 on
average instead of 0.286 (room) and 0.095 instead of 0.093 (city), and jumps above 8 are as frequent as before (0.35 % and 0.17 %).

Not yet seen in the game: all of the above, the readable depth when the resolution changes, and the input delay.

## Offline Verification (`tests/ambient_test.cpp`)

Run via `test.bat` (checks covering exact C++ mirrors of `ao_gtao.hlsl`, `ao_blur.hlsl`, `ao_apply.hlsl`, and all 3 SMAA passes):
- Flat floors (0°–70° pitch + roll, 120–3200 UU): `0.000015` max AO error, `0.000000` CS error, `1.000000` normal accuracy.
- 90° concave corner: symmetric darkening (`left=0.8268, right=0.8266, asym=0.0002`, `far=1.0000`).
- Thin pole (floating and wall-touching): `0.000000` halo beyond 60 UU radius.
- Resolution independence (`160×90`, `320×180`, `640×360`): `0.0030` max spread.
- Sky & >60 m: strictly `1.0000` untouched.
- Contact shadow: darkens within 25 cm outdoors in sunlight (`0.7047`), `1.0000` beyond 35 cm, on lit side, and indoors.
- Bilateral blur: `> 0.9999` (no bleed across depth step); half the reads give the same on walls at any slant and beside outlines (mean `0.0004`).
- Far taps: beside a corner the same shade as with every pixel at all distances from 0.7 to 26 m (largest difference `0.0025`, `0.0012` from one distance to the next).
- Four pixels per read find the same edge ends as a search pixel by pixel (200000 random edges).
- SMAA 1x: `0.000000` change on flat gradients & concrete grain; `90.8%` variance kept on full-range random noise; `21%–91%` RMSE drop vs 16× supersampled reference on 15°–75° sloped edges; `0.000000` blur on horizontal/vertical 1-px wires; `97.8%` contrast preserved on 1-px bitmap text; `>90%` contrast preserved on diagonal 1-px wire.

Comparing two versions on the graphics card: `tests\effects_gpu.bat exe`, then `tests\effects_gpu.bat dll old <folder with the old src>` and
`tests\effects_gpu.bat dll new .`, then `build\fx\effects_gpu.exe <d3d9.dll or -> 150 <folder for pictures or -> <screenshots or -> build\fx\old\fx.dll build\fx\new\fx.dll`.

## In-Game Verification Checklist

Check the following scenes in-game (both native D3D9 and DXVK, with `MaxMultisamples=1` and `MaxMultisamples=4`/`8`):
1. **Prologue / Chapter 1 Rooftops (`Edge_p`, outdoor sunlit white roofs)**:
   - Check rooftop AC units, pipes, vents, railings, and Faith's shadow/feet: subtle contact darkening & crisp 25 cm sun contact shadows; sunlit open white concrete remains bright and clean without blotches or halos around railings/antennas.
   - Look at Faith's 1P hands/arms (`SDPG_Foreground`), rooftop glass/skylights (`RenderTranslucency`), and distant city haze/fog (`RenderFog`, sky > 60 m): none should be darkened or show outlines.
   - Check diagonal rooftop edges, crane cables, and distant skyline antennas with `EdgeSmoothing=1` vs `0`: staircase edges smooth out while 1-px crane wires and flat concrete textures stay sharp.
2. **Indoor Vents / Stairwells / Stormdrains (`Stormdrain_p` or Prologue interior)**:
   - Verify contact shadows cleanly shut off indoors (no phantom directional shadows inside vents/rooms without sun).
   - Check wall-floor and pipe-wall joints for subtle crevice AO without dark halos around foreground pillars.
3. **Menus, Pause Overlay, Loading Screens, Resolution Change, Alt-Tab (Device Reset)**:
   - Verify HUD reticle, subtitles, pause menu text, and main menu buttons remain 100% sharp (SMAA runs strictly before HUD/UI).
   - Change resolution and MSAA in Options and Alt-Tab in/out: confirm zero D3D9 errors, zero crash, and effects resume cleanly.
4. **Performance & Runtime Toggle**:
   - Measure same rooftop scene at 2560×1440 (average FPS, 1% low, frame time) with all effects off vs AO+CS on vs SMAA on vs both on; confirm off matches stock frame time and bit-for-bit image.
