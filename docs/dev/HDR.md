# HDR Output, High-Precision Pipeline, and Banding Removal

This document describes the precision, dithering, and HDR output implementation in
`src/render/precision.cpp`, `src/render/hdr.cpp`, `src/render/shaders/*.hlsl`, and
`third_party/dxvk/0002-output.patch` for Mirror's Edge (2008, `MirrorsEdge.exe` 1.0.1.0).

## 1. Verified Engine Pipeline (vs. Initial Report)

Disassembly of `MirrorsEdge.exe` (1.0.1.0) and `RefShaderCache-PC-D3D-SM3.upk` showed where precision is actually lost:

1. **`SceneColor` (pre-tonemap)**: `PF_FloatRGBA` (`D3DFMT_A16B16G16R16F`), linear HDR, MSAA 1x–8x (`MaxMultisamples`).
2. **`SceneColorLDR` during `SDPG_PostProcess` (DPG 5)**:
   - Contrary to the earlier assumption that `TdToneMapping` writes into 8-bit `LightAttenuation`, `FSceneRenderer::Render` sets `DAT_01FFCBD0 = 1` at `0xCE75EF` before `RenderPostProcessEffects(5, 0)` and clears it at `0xCE7653`.
   - When `DAT_01FFCBD0 == 1`, `BeginRenderingSceneColorLDR` (`0xCE90D0`), `FinishRenderingSceneColorLDR` (`0xCE9110`), `GetSceneColorLDRTexture` (`0xCE8410`), and `FSceneTextureShaderParameters::Set` (`0xCEBE90`) all route to `DefaultColorUI` (`0x1FFCD84`/`0x1FFCD88`, created at `0xCEABFD` as non-MSAA `D3DFMT_A16B16G16R16F` with dual-texture ping-pong resolve).
   - `TdMotionBlur` (`0x12D42A0`) performs an unclamped 8-tap weighted average (`RefShaderCache @ 0x6A04B8A`), so FP16 values `> 1.0` survive `TdMotionBlur` untouched.
   - `hdr.cpp` logs the actual `RT0` `D3DFORMAT` at runtime once per device to confirm FP16.
3. **`FilterColor` (bloom / DOF / UI blur target, `0xCEA8EA` and `0xCEA93C`)**:
   - Stock creates `FilterColor` as 16-bit UNORM (`PF_A16B16G16R16 = 0x14`), which clamps bloom/DOF highlights at `1.0` (`MAX_SCENE_COLOR = 4.0` scaled).
   - `precision.cpp` upgrades `FilterColor` texture + surface to `PF_FloatRGBA` (`0x0A` = `D3DFMT_A16B16G16R16F`) when `HighPrecision=1` and the device supports FP16 filtering (`DAT_01FFA774 && DAT_01F67604`).
   - **NaN guard**: stock `TdUIBlurGatherPixelShader` (`0x12D6036`, `RefShaderCache @ 0x6A04278`) divides by `AvgAlpha` without guarding `AvgAlpha == 0`. On UNORM targets this clamped to `0`; on FP16 it emits `NaN` over transparent UI regions. `precision.cpp` swaps `0x12D6036` to `uiblur_gather_safe.hlsl` whenever `FilterColor` is FP16.
   - `DownSampleBuffer512..2` (`0x14` UNORM) are intentionally left unchanged: `0x12CFFA0` downsamples `SceneColor` into `DownSampleBuffer512` relying on UNORM `[0, 1]` clamping to compute stock auto-exposure; converting them to float would alter exposure brightness.
4. **Viewport BackBuffer (`0x18AF0D5`)**:
   - Stock creates `D3DFMT_A8R8G8B8` and writes the final post-process pass (`TdMotionBlur` or `TdToneMapping`) straight to 8-bit without dithering, producing visible sky and concrete banding.
   - **DXVK path**: `precision.cpp` hooks `FD3D9DynamicRHI::UpdateD3DDeviceFromViewports` (`0x18AEF20`), calls `ID3D9VkExtInterface::UnlockAdditionalFormats()`, and upgrades `CreateDevice` / `Reset` to `D3DFMT_A16B16G16R16F` (falling back to `D3DFMT_A2R10G10B10` in SDR-only mode, then to the original format). DXVK's existing `DxvkSwapchainBlitter` pass applies spatial triangular IGN dithering at the real Vulkan swapchain bit depth (`±1/255` for 8-bit, `±1/1023` for 10-bit, `0` for FP16 scRGB).
   - **Native D3D9 path**: keeps `D3DFMT_A8R8G8B8` and applies spatial triangular IGN dithering (`±1/255`) inside `TdToneMapping` (`0x12D7EC0`, `tonemap_hdr.hlsl`) or `TdMotionBlur` (`0x12D5161`, `motionblur_dither.hlsl`).

## 2. HDR Architecture: Extended sRGB + DXVK Present Pass

### Why Extended sRGB in the FP16 BackBuffer?
- When HDR is active, the D3D9 BackBuffer is `D3DFMT_A16B16G16R16F` carrying **Extended sRGB**:
  - `[0.0, 1.0]` is identical to standard SDR sRGB, with `1.0` mapped to `PaperWhite` nits.
  - Values `> 1.0` encode HDR highlights using the analytic IEC 61966-2-1 extension `LinearToSrgbExt(L) = 1.055 * L^(1/2.4) - 0.055`.
- **Automatic Paper White for UI & Movies**: HUD, menus (`TdUIBlur`/`TdUICompositing`), subtitles (`UCanvas`), Bink movies (`BinkShaders.usf`), post-tonemap screen effects (`HealthEffect`, `TdCalibration`), and the framerate overlay (`counter.cpp`) all render in standard D3D9 sRGB `[0, 1]` with stock alpha blending and land at exact `PaperWhite` with **zero extra render passes** and **zero UI hooks**.
- **DXVK final pass (`third_party/dxvk/0002-output.patch`)**:
  - Runs inside DXVK's already-existing `DxvkSwapchainBlitter` fullscreen triangle pass (`dxvk_present_common.glsl`).
  - When `encodeMode == 1` and the swapchain is HDR (`VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT` or `VK_COLOR_SPACE_HDR10_ST2084_EXT`), `input_to_sc_rgb` decodes `srgb_to_linear_ext(color.rgb) * (paperWhiteNits / 80.0)`.
  - For **scRGB** (`VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT`, `R16G16B16A16_SFLOAT`): outputs linear scRGB directly (`0` -> `0.0`, `PaperWhite` -> `PaperWhite/80`, `Peak` -> `Peak/80`).
  - For **HDR10** (`VK_COLOR_SPACE_HDR10_ST2084_EXT`, `A2B10G10R10_UNORM_PACK32`): converts Rec.709 -> Rec.2020 -> ST.2084 PQ and applies `±1/1023` triangular IGN dithering before 10-bit quantization.
  - Because `input_to_sc_rgb` runs before MSAA resolve (`dxvk_present_frag_ms`) and bilinear blit (`dxvk_present_frag_blit`), MSAA and non-native scaling work in linear light.

### Tone-Mapping Curve (`src/render/shaders/tonemap_hdr.hlsl`)
- Replaces the draw calls inside `FTdToneMappingPostProcessSceneProxy::Render` (`0x12D7EC0` BackBuffer, `0x12D7F95` `DefaultColorUI`) rather than intercepting `CreatePixelShader`, guaranteeing zero overhead and 100% stock execution when off.
- Below white: evaluates the exact stock `TdToneMappingPixelShader` (`SceneShadows`, `SceneHighLights`, `SceneMidTones`, `SceneDesaturation`, `GammaOverlayColor`, `GammaColorScale`, `DisplayGamma` brightness slider, and 16-segment `ColorCurvesK`/`ColorCurvesM` LUTs). Any channel with zero highlight excess returns `sdrClamped` directly (measured offline diff: `0.000e+00`, well below `1/1023`).
- Above white: computes linear excess `ex = exCurve + exScene` from the unclamped grading pipeline and compresses it with the C¹-smooth rational shoulder:
  $$\text{hdrLin} = \text{baseLin} + \frac{(\text{peakRatio} - \text{baseLin}) \cdot \text{ex}}{(\text{peakRatio} - \text{baseLin}) + \text{ex}}$$
  where $\text{peakRatio} = \text{PeakNits} / \text{PaperWhiteNits}$. This satisfies $S(0)=0$, $S'(0)=1$, strict monotonicity for all $\text{ex} \ge 0$, and asymptotic bound $\text{hdrLin} \to \text{peakRatio}$ without hard clipping.

### Optional true black

The shadow colour and gamma step can both lift a black scene. The `TdToneMappingPostProcess`
defaults include a blue shadow of −0.003 and highlights of 0.8. The stock calculation in
`EvalStockSdr` floors both power inputs at 0.0001. Even zero entering the gamma step gives
`0.0001^(1/2.2) ≈ 0.0152`. The game builds the curve textures at `0x12D64E0` using an offset
of brightness minus one. The final black level depends on those curves and the scene grade.
With identity curves and the default grade, the CPU model gives RGB (0.01520, 0.01520, 0.03024)
for zero input in both SDR and extended sRGB. This is about (4, 4, 8) on an 8-bit scale.
The HDR highlight extension leaves those values alone.

`auto-black` and `off-black` select the same outputs as `auto` and `off` respectively.
They enable the replacement shader even in SDR without native dithering. After the curves and
HDR shoulder, before dither, `c16.w` enables a short fade based on exposed light before grading.
Include the coloured overlay and fade scale so a deliberate wash of colour survives and a
complete fade reaches zero. Divide the strongest channel by 0.0001 and clamp to get `t`.
Multiply RGB together by `t(2 − t)`. The gain starts at zero and joins the original output
at one with zero slope. This needs no new pass, texture sample or time history.
It cannot remove light already present in the scene from fog or bloom. Later blur can still
mix a bright neighbour into a dark pixel.

### Activation & Monitor Detection
- HDR activates **only** when all conditions hold:
  1. `[Graphics] HDR` is `auto` or `auto-black` (`ub::g_hdrEnabled == true`).
  2. Renderer is DXVK with `DxvkOutputSetConfig` present and BackBuffer is `D3DFMT_A16B16G16R16F`.
  3. Windows HDR is currently ON for the monitor hosting the game window (`IDXGIOutput6::GetDesc1().ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020`).
  4. `ID3D9VkExtSwapchain::CheckColorSpaceSupport` confirms scRGB or HDR10 support.
- Otherwise DXVK uses `VK_COLOR_SPACE_SRGB_NONLINEAR_KHR` and `encodeMode = 0`. The SDR path uses the original shader unless true black or native 8-bit dithering is enabled.
- All `[Graphics]` keys here are read at startup and need a restart. Windows is asked for HDR, peak and white level at the start, and again only when it reports a display change (Win+Alt+B, another monitor) or the game comes back to the front; display changes apply at the next picture. Nothing is polled.

## 3. Input Latency, Flip Model, Tearing, and Performance Budget

- **No extra latency**: `0002-output.patch` makes zero changes to `Presenter::pickImageCount`, `Presenter::pickPresentMode`, `Presenter::m_fullscreenMode`, `D3D9SwapChainEx::SyncFrameLatency`, `GetActualFrameLatency`, or `DxvkAntiLag`.
  - Swapchain stays on the flip-model path (`VK_FULL_SCREEN_EXCLUSIVE_DISALLOWED_EXT`, `Borderless=1`).
  - Tearing remains enabled when VSync is off (`VK_PRESENT_MODE_IMMEDIATE_KHR`).
  - Anti-Lag 2 markers and 1-frame latency cap remain intact.
  - `DxvkOutputGetStatus()` reports the real swapchain bit depth, color space, present mode, image count, and flip-model state to `unbound.log` on startup and mode transitions.
- **CPU / GPU budget**:
  - Zero per-frame allocations; pixel shaders are compiled at build time (`fxc /T ps_3_0 /O3`) and created once per device, released on `Reset`.
  - Only `PixelShader` and `PSConstantF[16]` are saved and restored manually (no state blocks).
  - CPU overhead per frame: `< 2 µs` when HDR is active (shader bind + 1 constant upload + restore); `< 0.1 µs` when off.
  - GPU overhead: `tonemap_hdr.hlsl` replaces the existing tonemap draw (no extra pass; ~30 extra ALU ops, 0 extra texture fetches); DXVK decode + dither runs inside the existing swapchain blit (~12 ALU ops, 0 extra texture fetches). Estimated total `< 0.04 ms` at 2560x1440 on RX 7900 XTX (budget `<= 0.15 ms`).
- **Frame-rate independence**: all math is purely spatial (`VPOS` / `gl_FragCoord.xy`) with zero `dt` or frame-counter state, producing identical pixels at 30, 62, 144, 500, 1000+ FPS.

## 4. Configuration (`unbound.ini` under `[Graphics]`)

All seven keys are read at startup and need a restart. Both menu presets set `HighPrecision` and leave the HDR row alone.

```ini
[Graphics]
HighPrecision = 1       ; FP16 FilterColor bloom + FP16/10-bit DXVK backbuffer
Dither = 1              ; Triangular IGN dithering at real output bit depth
DitherStrength = 1.0    ; Dither amplitude in LSB steps, 0.0..2.0
HDR = auto              ; auto | off | auto-black | off-black
PaperWhite = 0          ; Paper white luminance in nits, 80..500, 0 = "SDR content brightness" set in Windows
Peak = 0                ; Peak luminance in nits, 0 = query display
HDROutput = auto        ; auto (prefer scRGB, fallback HDR10) | scrgb | hdr10
```

## 5. Building DXVK with `0002-output.patch`

Apply `third_party/dxvk/0001-antilag2.patch`, `0002-output.patch`, `0003-queries.patch`, `0004-memory.patch`, `0005-no-stalls.patch` (see [SLOW_FRAMES.md](SLOW_FRAMES.md)), `0006-cubes.patch`, `0007-city.patch`, `0008-city-clear.patch` (see [GLASS.md](GLASS.md) for these three) and `0009-pace.patch` (counts where the time of a picture goes, see [SLOW_FRAMES.md](SLOW_FRAMES.md)) in this order to DXVK 3.2.1, then build 32-bit `d3d9.dll` with MSVC x86, Meson, Ninja, and glslang:

```bat
meson setup build-x86 --buildtype=release -Db_vscrt=static_from_buildtype ^
  -Denable_dxgi=false -Denable_d3d8=false -Denable_d3d9=true ^
  -Denable_d3d10=false -Denable_d3d11=false -Dbuild_id=false ^
  -Ddxbc-spirv:enable_tests=false -Ddxbc-spirv:enable_tools=false ^
  -Dlibdisplay-info:tools=disabled
ninja -C build-x86 -j 8
```

Copy `build-x86\src\d3d9\d3d9.dll` to `<game>\Binaries\unbound\d3d9.dll`.

## 6. What to Inspect In-Game (Verification Checklist)

1. **Sky banding & subtle gradients (SDR + HDR)** — *Prologue (Edge) rooftop start* and *Chapter 1 (Flight) sunny rooftops*:
   - Look slowly across the pale cyan-to-white sky dome and shaded white concrete walls.
   - Verify no concentric 8-bit colour bands on DXVK (SDR and HDR) and on native D3D9 (with `Dither=1` vs `Dither=0`).
   - Verify pure black shadows and solid white UI stay clean without dither sparkle.
2. **HDR highlight preservation & exact below-white match** — *Prologue (Edge) looking toward the sun & glass reflections*, *Chapter 2 (Jacknife) storm drain exit into daylight*:
   - Compare SDR (`HDR=off`) vs HDR (`HDR=auto` with Windows HDR ON): midtones, shadows, concrete, red runner-vision pipes, and the in-game Brightness slider must match SDR identically, while the sun disc, specular glass glints, and bright bloom halos extend cleanly above paper white without clipping or hue shift.
3. **Scenes without a sun (interiors)** — *Chapter 2 (Jacknife) storm drain tunnels* / *Chapter 4 (Ropeburn) subway / vents*:
   - Verify fluorescent ceiling lights and red/amber beacons glow above paper white while dark tunnels retain stock black levels and contrast.
   - Restart between `off` and `off-black`, then between `auto` and `auto-black` with HDR active. Sample a black scene pixel at the tone-map output and a complete fade. Check that zero input reaches zero without losing dim steps. Compare coloured fades, lit surfaces, HUD and highlights. Test native SDR, Vulkan SDR, scRGB and HDR10.
   - Done on 30 December with Vulkan at 2560×1440, Windows HDR on, storm drain at `Canals`, in the picture the game rendered (linear, 1 = SDR white): the darkest pixel went from 0.0085 to 0 with `off-black` and with `auto-black`, the brightness above the darkest 5 % differed by at most 0.4 % in two repeats of `auto` and `auto-black` (in the very first pair by 4 %, the eye adaptation was still moving), highlights still reached 1.29 with `auto` and 1.30 with `auto-black`. Native Direct3D 9, coloured fades and HDR10 are still open.
4. **Paper-white UI, menus, subtitles, movies, and screen effects**:
   - *Main menu & Pause menu*: blurred background (`TdUIBlurGather`) must show zero black/colored NaN blocks over transparent areas; menu text and white cards must sit at comfortable paper white (`PaperWhite=200`), not blinding peak luminance.
   - *Intro / chapter Bink cutscenes*: animated 2D cutscenes must play at paper white with normal contrast and no blown-out whites.
   - *Subtitles, reticle, red damage vignette (`HealthEffect`), loading screens*: all at paper white, clean alpha blending.
5. **Mode switching, device reset, MSAA, and Windows HDR toggle**:
   - Press `Win+Alt+B` while running (or move window to an SDR monitor): confirm `unbound.log` logs clean transition `hdr: ON` <-> `hdr: OFF` within ~1 s and SDR picture matches stock.
   - Change resolution, toggle fullscreen/windowed, and test `MaxMultisamples` = 2, 4, 8: confirm no crash, leak, or stuck color space.
6. **Input latency & performance**:
   - Verify `unbound.log` shows `present IMMEDIATE`, `flip on`, same swapchain image count as baseline DXVK, and `Anti-Lag 2 status: 7`.
   - Measure average FPS, 1% low, frame time, and click-to-photon input delay on the same rooftop scene before and after (`HDR=off` vs `HDR=auto`).
