# Graphics settings and costs

Open **Options → UNBOUND**. Move left or right on **Group** to find the group shown for each setting. **Live** changes preview right away. For **Restart** changes, choose **Save Settings** and restart the game.

All measurements below were taken on Steam `MirrorsEdge.exe` 1.0.1.0 at `2560×1440` on Windows 11 with a Ryzen 9 7950X3D and Radeon RX 7900 XTX using Vulkan (`Backend=dxvk`) unless noted. Full `unbound.ini` keys are in [SETTINGS.md](SETTINGS.md); engine internals and shaders are in [dev/GRAPHICS.md](dev/GRAPHICS.md).

## Colour, HDR and edge smoothing

- **HDR, Paper white, Peak brightness** (**UNBOUND → Graphics**, `[Graphics] HDR=auto`, `PaperWhite=0`, `Peak=0`, restart).
  - When Windows HDR is active on the game's monitor under `Backend=dxvk`, preserves bright highlights (sun disc, sky, glass glints, bloom and beacons) above paper white with a smooth shoulder while keeping SDR midtones, shadows, menus, HUD and cutscenes at exact paper-white brightness. Toggling Windows HDR (`Win+Alt+B`) switches live.
  - Replaces the existing tone-map shader and runs inside DXVK's present blit with no extra render pass (`< 0.04 ms` estimated GPU time at `2560×1440`; Escape flyby seconds 11–19 input-delay runs averaged `613–650` FPS vs `616–647` FPS with HDR and 16-bit off). See [dev/HDR.md](dev/HDR.md).
  - **Auto + true black** (`HDR=auto-black`) follows Windows. **Off + true black** (`HDR=off-black`) keeps the game in SDR. Both fade the faint glow in the darkest parts of the scene down to black. Menus and movies keep their own colours. Choose **Auto** or **Off** for the original shadows.
- **High precision and Dithering** (**UNBOUND → Graphics**, `[Graphics] HighPrecision=1`, `Dither=1`, restart). Both presets set High precision. You choose Dithering separately.
  - Upgrades bloom/blur buffers (`FilterColor`) and the DXVK backbuffer from 8-bit to 16-bit float (or 10-bit in SDR) and adds spatial triangular dithering so pale skies and shaded white walls show no colour stripes.
  - Zero extra passes; shares the `< 0.04 ms` tone-map / present path ([dev/HDR.md](dev/HDR.md)).
- **Smoothing method** (**UNBOUND → Graphics → Smoothing method**, `[Graphics] EdgeSmoothing`, restart): Off (`0`), SMAA (`1`) [FSR 3.1](FSR.md) (`3`) or **FSR 4** (`4`) on supported Vulkan cards. Setup installs the helper with Graphics. Give it a few seconds to check for FSR 4. [Compare the frame rate and delay](FSR.md#escape-flyby-at-67-scene-size). The lines below describe SMAA.
  - Post-process SMAA 1x anti-aliasing before HUD and menus are drawn. Smooths long diagonal stair steps while keeping 1-pixel crane wires and UI text sharp. Best combined with `4x` Anti-Aliasing on the Video page (floor blinking pixels at 14.5 s of the flyby dropped from `96` with no AA to `34` with `4x` AA + Edge smoothing).
  - `0.080–0.083 ms` median GPU time at `2560×1440` (`tests/effects_gpu.cpp`); in Escape flyby seconds 11–20, `1x` MSAA averaged `650, 665` FPS without smoothing and `668, 674` FPS with smoothing (`618, 613` FPS together with `4x` MSAA; [dev/FINDINGS.md](dev/FINDINGS.md), [dev/EFFECTS.md](dev/EFFECTS.md)).

## Shading and shadows

- **Corner shading and Contact shadows** (**UNBOUND → World**, `[Graphics] AmbientOcclusion=1` live, `ContactShadows=1` after restart). Adjust **Shade strength** in the same group (restart).
  - Soft horizon ambient occlusion in corners, wall-floor joints and around pipes/props within 60 m (attenuated on bright sunlit white surfaces), plus 25 cm directional sun contact shadows outdoors (`ContactShadows=1`, automatically off indoors). Under native Direct3D 9 with in-game Anti-Aliasing (`2x`–`8x`), depth resolve requires a Radeon card.
  - `0.121–0.125 ms` median GPU time together at `2560×1440` (`0.150–0.151 ms` if `ReadableDepth=0`; [dev/EFFECTS.md](dev/EFFECTS.md)).
- **Fine shadows and texture detail** (**UNBOUND → Graphics → Fine shadows**, `[Graphics] ShadowQuality=1`, restart).
  - Lifts the dynamic shadow atlas from `2048²` to `4096²` (+48 MB VRAM), raises per-character shadow maps from `1024²` to `2048²` (minimum `128²` instead of `32²`) and enables rotated Branching PCF soft edges.
  - With either preset, Unbound requests the highest allowed detail for textures seen in the last five minutes, even with **Fine shadows** off. The PC game ignores [`PoolSize`](dev/GRAPHICS.md#texture-pool-on-pc) in `TdEngine.ini`. Raising it cannot prevent texture pop-in.
  - Zero extra CPU draw calls (`~0.04–0.09 ms` estimated GPU cost; Escape flyby seconds 11–20 measured `715` FPS / `309` 1% low on vs `700` FPS / `300` 1% low off; [dev/GRAPHICS.md](dev/GRAPHICS.md), [dev/FINDINGS.md](dev/FINDINGS.md)).
- **Character shadow** (**UNBOUND → Graphics → Character shadow**, `[Graphics] CharacterShadows=0`, live).
  - Replaces the faint, short stock character shadow in outdoor sunlight with a dark directional shadow along the sun (sharp near the feet, softer farther away, masked against walls and baked shade). Indoors and in shade, the game's original shadow stays untouched.
  - On the Edge roof with 7 characters at `2560×1440`, total GPU frame time went from `1.000` to `1.024 ms` (`+0.024 ms`), with `0.6 µs` on the game thread and `0.8 µs` on the render thread. Known limit: corpses lose the ray mask and can double-darken in baked shade; HDR and device resets with final strength remain open ([dev/CHARACTER_SHADOWS.md](dev/CHARACTER_SHADOWS.md)).

## Reflections, glass and scenery

- **Reflections** (**UNBOUND → World → Reflections**, `[Graphics] Reflections=1`, live on next capture).
  - Raises resolution and removes the 1,000 Hz float-clock skip on the game's three live planar mirrors (Prologue `Edge` glass facade, Chapter 6 `Factory` training monitor, main menu skyline). At `2560×1440`, **Sharp** (`1`, default) renders the Prologue facade and menu skyline at full `2560×1440` and the training monitor at `1280×720`; **Full** (`2`) also renders the monitor at `2560×1440`.
  - At `Edge` `SWAT_Response` (`2560×1440` HDR): **Original** `736.9` FPS (`621.3` 1% low, `1.357 ms`), **Sharp** `751.2` FPS (`574.3` 1% low, `1.331 ms`, cropped to on-screen bounds), **Full** `710.6` FPS (`551.3` 1% low, `1.407 ms`). At the `Factory` monitor: **Original** `820.7` FPS (`1.218 ms`), **Sharp** `824.5` FPS (`1.213 ms`), **Full** `670.9` FPS (`1.491 ms`, `+0.246 ms` GPU). See [dev/REFLECTIONS.md](dev/REFLECTIONS.md).
- **Window glass** (**UNBOUND → World → Window glass**, `[Graphics] GlassReflections=1`, live).
  - **Reflection choices**
    - **Original** (`0`): generic chapter cubemap.
    - **Sharp** (`1`, default): local parallax-projected `1024²` cubemap still captured during load on three flat glass facades (`Edge`, `Cranes`, `Mall`).
    - **Mirror** (`2`): live oblique planar reflection on the largest visible supported window (falling back to **Sharp**).
    - **All buildings** (`3`) traces the static city in building glass. More windows now reflect the sky and nearby rooftops, even on some distant towers. The tool uses the window layouts of your own game files. Dirt and shadows no longer cut holes in the glass. Reflections soften from about 60 metres, sooner at shallow angles. Requires Unbound's Vulkan renderer and `Binaries\city.exe`. It prepares maps in `%LOCALAPPDATA%\Unbound\city` and updates older maps in the background. You see **Mirror** until the map is ready. If `city.exe` and the mod are from different versions, the mod keeps the map it has. Run Repair to update both files.
  - **Sharp**, **Mirror** and **All buildings** bend reflected lines slightly from pane to pane. Window frames stay straight. Floors, water, metal and lift walls keep their original shape.
  - The 34 maps take about 4.5 GB compressed or 11 GB uncompressed, and 330–900 MiB of video memory for the current one.
  - Painted windows and glass bend in the benchmark flight (Escape, `2560×1440`, two flights each): **Unbound Ultra** `590` FPS before and `588` after (`446` and `440` 1% low), **Unbound Frames** `1126` before and after (eight flights each). Standing in front of large glass costs up to `0.25 ms`. The measurements below are older. At the `Edge` corner (`2560×1440` HDR): **Original** `736.0` FPS (`546.6` 1% low, `1.359 ms`), **Sharp** `731.0` FPS (`560.1` 1% low, `1.368 ms`, `+0.012 ms` GPU), **Mirror** `630.1` FPS (`484.5` 1% low, `1.587 ms`, `+0.219 ms` GPU over Sharp). Across the full Escape flyby (seconds 1–59, `2560×1440`, 720 ray lines): **Sharp** (`1`) `958.4` FPS (`609` 1% low) vs **All buildings** (`3`) `703.3` FPS (`446` 1% low). See [dev/GLASS.md](dev/GLASS.md).
- **Floor reflections** (**UNBOUND → World → Floor reflections**, `[Graphics] FloorReflections=0`, live, experimental).
  - Soft screen-space reflections of on-screen geometry and guards across 16 polished indoor floor materials (Scraper lobby, Escape office, Mall landing and atrium). Off-screen objects cannot be reflected.
  - At `2560×1440` (`4x` MSAA, HDR), costs `3%–5%` of average FPS where qualifying floors are in view (`603.8 → 573.5` FPS in Scraper lobby, `708.5 → 671.4` FPS in Escape office, `677.3 → 656.7` FPS on Mall landing; `+0.053–0.097 ms` GPU, `+0.19–0.33 ms` mouse-to-GPU delay). Off by default because of the frame-time and latency cost ([dev/FLOORS.md](dev/FLOORS.md)).
- **Scenery distance** (**UNBOUND → World → Scenery distance**, `[Graphics] SceneryDistance=0`, live).
  - Multiplies per-object cull distances in the main view (`0` = map defaults, `1` = twice as far, `2` = unlimited `524,288` units) so distant rooftop structures stay visible without changing level streaming, fog or LODs.
  - Escape flyby seconds 8–59 (`2560×1440` HDR, three runs): `782` / `769` / `751` average FPS and `510` / `469` / `457` 1% low for `0` / `1` / `2`.
- **Office windows** (`[Modules] OfficeWindows=1` by default, `unbound.ini` only, restart).
  - Fixes translucent depth-sorting order on the panes in Pope's office (Chapter 1) so turning the camera no longer flashes the green blinds pale or washes out the building outside.
  - Zero extra draw calls.

## Characters and first-person arms

- **Character detail** (**UNBOUND → Graphics → Character detail**, `[Graphics] CharacterDetail=1`, live).
  - Holds the finest skeletal mesh (`LOD 0`, ~9,000–12,413 triangles on SWAT/Patrol/Pursuit) `2.5×` farther away on **Extended** (`1`, default) or at any distance on **Maximum** (`2`), keeping attached Patrol heads, shadows and reflections consistent.
  - Zero per-frame object scans; extra triangles only on mid-to-far multi-LOD enemies and pedestrians ([dev/GRAPHICS.md](dev/GRAPHICS.md)).
- **Character models** (**UNBOUND → Graphics → Character models**, `[Graphics] CharacterModels=1`, live).
  - Binds higher-resolution textures already shipped in the game's cinematic packages (`1024`/`2048` maps instead of `512` on Faith's 3P body and 1P trunk, blends away the blue dotted seam on Faith's neck, adds soft specular highlights to Faith's black hair, and upgrades Celeste's cloth and standard Pursuit's specular maps to `2048`).
  - Uses `24.67 MiB` of VRAM (`D3DPOOL_DEFAULT`). First-person start on `Edge` averaged `934.9` FPS (`774.2` 1% low) off vs `934.0` FPS (`757.3` 1% low) on; third-person face close-up with hair draws cost `0.021 ms` (`1238.6 → 1207.3` FPS; [dev/CHARACTER_MODELS.md](dev/CHARACTER_MODELS.md)).
- **Character lighting** (**UNBOUND → Graphics → Character lighting**, `[Graphics] CharacterLight=1`, live, **Light strength** `CharacterLightStrength=1.0` after restart).
  - Adds directional wrap light, rim highlights and fabric sheen from each character's local spherical-harmonic environment onto uniforms, skin, Faith's glove and first-person arms, bringing out dark SWAT/Patrol gear without extra render targets.
  - Adds one additive draw per qualifying skeletal section (`+0.020 ms` render thread and `+0.028 ms` GPU in Escape flyby 12.8–13.3 s; full flyby seconds 1–59 averaged `942.1` FPS / `566.2` 1% low off vs `938.1` FPS / `532.6` 1% low on; [dev/GRAPHICS.md](dev/GRAPHICS.md)).
- **Smooth arms** (**UNBOUND → Camera → Smooth arms**, `[Graphics] SmoothArms=1`, live).
  - Subdivides Faith's first-person hands, glove and arms from `6,876` to `27,504` triangles with curved PN-triangle midpoints for rounder fingers and cuffs. Legs and shoes stay original so knee joints never fold.
  - On `TT_EdgeA01_p` (`2560×1440`), adds `0.038 ms` on the render thread, `0.004 ms` on the game thread and `0.015 ms` on the GPU; Escape flyby seconds 1–59 averaged `945.1` FPS (`578.8` 1% low) off vs `944.1` FPS (`585.1` 1% low) on ([dev/SMOOTH_ARMS.md](dev/SMOOTH_ARMS.md)).

## Camera, screen effects, scene scaling and glass filtering

- **Field of view, Cutscene view, Fill the screen** (**UNBOUND → Camera**, `[Graphics] FieldOfView=90`, `CutsceneView=0`, `FillScreen=0`, live).
  - Widens or narrows horizontal gameplay FOV (`75` to `120°` in the menu, `60`–`140°` in the file at 16:9) without altering mouse sensitivity, sniper zoom or crowd spawning at screen edges; optionally applies the same FOV to locked first-person scenes (`CutsceneView=1`) and removes 16:9 black bars on ultrawide or 16:10/4:3 displays (`FillScreen=1`). Filmed cutscenes keep their authored framing.
  - Changes only projection math; wider views draw whatever additional geometry enters the wider frustum.
- **Motion blur, Depth of field, Speed lines** (**UNBOUND → Camera**, `[Graphics] MotionBlur=1`, `DepthOfField=1`, `SpeedLines=1`, live).
  - Individual toggles for three stock screen effects (disabling `DepthOfField` keeps bloom intact, unlike the game's own `TdEngine.ini` switch). Additionally, `[Graphics] MotionBlurRateFix=1` and `HudSmoothingRateFix=1` make radial blur, Reaction Time aim focus, saturation fades and sniper autofocus behave identically at 62 and 500+ FPS.
  - Leaving them on matches stock cost; turning `MotionBlur` or `SpeedLines` off skips those draws.
- **Bloom** and **Camera motion** are live in **Options → UNBOUND → Camera**. Bloom sets the glow around bright areas from 0 to 200%. Camera motion reduces bob, tilt and shake. Rolls, uncontrolled falls and Original 62 retain full motion. Both default to 100%.
- **Scene size**, **Minimum frame rate**, **Smallest scene** and **Supersampling** are in **Options → UNBOUND → Presets and frame rate**. Restart after changing them. All four controls leave text, menus and the HUD at screen resolution.
  - **Scene size** below 100% sets a fixed smaller scene and overrides the other three settings.
  - **Supersampling** draws the world at 100% (original), 125%, 150%, 175% or 200% of screen width and height. At 200% the graphics card shades four times the pixels. Try 125% with Anti-Aliasing off. See [costs and memory use](dev/SUPERSAMPLING.md).
  - **Minimum frame rate** can lower the scene resolution as far as **Smallest scene** when the graphics card is busy. It can also reduce supersampling. The defaults (`KeepFps=0`, `SceneScale=100`, `Supersampling=100`) install no scaling hooks.
- **Sharp HUD** in **Options → UNBOUND → Interface** sharpens sights, icons and menu text. This live setting starts off. [PlayStation prompts](dev/SHARP_HUD.md) also work when Sharp HUD is off.
- **Glass filtering and Glass shine** (**UNBOUND → Glass and debris**, `[Graphics] GlassSoftness=1.5`, `GlassShineSoftness=40`) and **Texture bias** (**UNBOUND → Graphics**, `MipBias=0`, all three after restart).
  - `GlassSoftness=1.5` softens mip filtering on `FX_GlassEffects` textures (cutting sparkling floor pixels at 14.5 s of the flyby from `260` to `100` per frame). `GlassShineSoftness=40` softens the sharp 3° edge in the shard glint cubemap once on load (`~9 ms`) so white highlights on lying glass fade smoothly instead of blinking (`>30/255` brightness jumps dropped from `5.17` to `0.02` per 1,000 patches; [dev/DEBRIS.md](dev/DEBRIS.md)). `MipBias` (`-2.0` to `0.0`, default `0`) sharpens mipped sRGB colour textures when negative (such as `-0.5`) at the cost of more texture shimmer in motion.
  - `< 1 µs` per frame on the CPU and no measurable FPS loss.
