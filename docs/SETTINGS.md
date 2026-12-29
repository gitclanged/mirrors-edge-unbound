# UNBOUND settings

Open **Options → UNBOUND** from the main menu or while paused. Move left or right on **Group**, the first row, to switch groups. You only see settings available with your [installed parts](PARTS.md) and hardware. Empty groups disappear.

To start with a [preset](PRESETS.md), choose **Presets and frame rate → Preset**. With Graphics installed, you can choose **Unbound Frames** or **Unbound Ultra**. A fresh install starts at **Custom**. The same presets appear after **Highest** on **Video → Graphics Quality** in the main menu. Game Settings stays unchanged.

- **Live** changes preview as you select them. For **Restart** changes, save and restart the game.
- **Save Settings** saves all groups once the game accepts your profile. If you confirm a PhysX change that closes the game, Unbound saves before exit. Choose **Cancel** and confirm to discard unsaved changes.
- **Defaults** asks for confirmation, then resets the available UNBOUND rows across all groups. Save to keep the changes. Use Video's own Defaults to reset the game's video settings.

The tables follow all 82 settings in menu order. Each key shows its file section in brackets. Values in parentheses are what you type in the file when the label differs. The costs below come from tests or estimates at 2560×1440 on one Ryzen 9 7950X3D and Radeon RX 7900 XTX. See [graphics tests](GRAPHICS.md), [preset tests](PRESETS.md), [input delay](dev/INPUT_DELAY.md) and [speedruns](SPEEDRUN.md) for the conditions.

## Presets and frame rate

| Setting | Key in `unbound.ini` | Default | Menu choices | Applies | What it does |
|---|---|---|---|---|---|
| Frame rate limit | `[Rate] Limit` | None (`0`) | None (`0`), 60, 120, 144, 165, 240, 360, 480, 500, your refresh rate if detected | Live | Set a maximum FPS or choose None to leave the frame rate uncapped. |
| Minimum frame rate | `[Graphics] KeepFps` | Off (`0`) | Off (`0`), 60, 120, 144, 240, 360, 500, 700, 1000 | Restart | Aim for a frame rate by lowering scene resolution when your graphics card is busy. |
| Smallest scene | `[Graphics] SmallestScene` | 67% (`67`) | 50% (`50`), 60% (`60`), 67% (`67`), 75% (`75`), 85% (`85`), 100% (`100`) | Restart | Set how far the game can lower the scene resolution while keeping text and menus full size. |
| Scene size | `[Graphics] SceneScale` | 100% (`100`) | 50% (`50`), 60% (`60`), 67% (`67`), 75% (`75`), 85% (`85`), 100% (`100`) | Restart | Choose a fixed resolution below 100% to reduce GPU work and override Minimum frame rate. |
| Renderer | `[Render] Backend` | Vulkan (`dxvk`) | Vulkan (`dxvk`), Direct3D 9 (`native`) | Restart | Switch to Direct3D 9 if Vulkan gives you trouble, at the cost of HDR, Anti-Lag 2 and All buildings. |
| AMD Anti-Lag 2 | `[Render] AntiLag` | On (`1`) | Off (`0`), On (`1`) | Live | Reduce input delay on Radeon with Vulkan (about 1.2 ms less in a GPU-limited Ultra test). |
| Borderless | `[Render] Borderless` | On (`1`) | Off (`0`), On (`1`) | Restart | Keep Vulkan full screen open when you switch to another window. |

## Graphics

| Setting | Key in `unbound.ini` | Default | Menu choices | Applies | What it does |
|---|---|---|---|---|---|
| Edge smoothing | `[Graphics] EdgeSmoothing` | On (`1`) | Off (`0`), On (`1`) | Live | Smooth jagged edges before the game draws text and menus for about 0.08 ms per frame. |
| High precision | `[Graphics] HighPrecision` | On (`1`) | Off (`0`), On (`1`) | Restart | Reduce colour bands in skies and on walls with finer colour steps and no extra drawing pass. |
| Dithering | `[Graphics] Dither` | On (`1`) | Off (`0`), On (`1`) | Restart | Add fine noise to hide colour bands without an extra drawing pass. |
| HDR | `[Graphics] HDR` | Auto (`auto`) | Auto (`auto`), Off (`off`) | Restart | Use HDR with Vulkan when Windows HDR is on (under 0.04 ms estimated for the shared colour processing). |
| Paper white | `[Graphics] PaperWhite` | Auto (`0`) | Auto (`0`), 80 nits (`80`), 120 nits (`120`), 160 nits (`160`), 200 nits (`200`), 240 nits (`240`), 300 nits (`300`), 400 nits (`400`) | Restart | Set the brightness of white text and menus in HDR or let Windows choose. |
| Peak brightness | `[Graphics] Peak` | Auto (`0`) | Auto (`0`), 400 nits (`400`), 600 nits (`600`), 800 nits (`800`), 1000 nits (`1000`), 1200 nits (`1200`), 1600 nits (`1600`), 2000 nits (`2000`) | Restart | Set the brightest HDR highlights or use the peak brightness your screen reports. |
| Fine shadows | `[Graphics] ShadowQuality` | On (`1`) | Off (`0`), On (`1`) | Restart | Soften shadow edges with larger shadow maps at a cost of 48 MB of graphics memory and an estimated 0.04 to 0.09 ms per frame. |
| Character detail | `[Graphics] CharacterDetail` | Extended (`1`) | Original (`0`), Extended (`1`), Maximum (`2`) | Live | Keep the most detailed models 2.5 times farther away or at any distance, drawing more triangles in the distance. |
| Character models | `[Graphics] CharacterModels` | Best (`1`) | Original (`0`), Best (`1`) | Live | Use finer textures for Faith, Celeste and Pursuit officers at a cost of 24.67 MiB of graphics memory. |
| Character shadow | `[Graphics] CharacterShadows` | Off (`0`) | Off (`0`), On (`1`) | Live | Give people darker shadows in sunlight (about 0.024 ms per frame with seven characters). |
| Character lighting | `[Graphics] CharacterLight` | On (`1`) | Off (`0`), On (`1`) | Live | Light faces, uniforms and arms from their surroundings for about 0.028 ms per frame on the GPU. |
| Light strength | `[Graphics] CharacterLightStrength` | 100% (`1.0`) | 0% (`0`) to 200% (`2.0`) in steps of 10% (`0.1`) | Restart | Adjust reflected light on characters, with 0% skipping the extra drawing work. |
| Texture bias | `[Graphics] MipBias` | Original (`0`) | Original (`0`), -0.25, -0.5, -0.75, -1, -1.5, -2 | Restart | Lower values sharpen distant textures but can cause flicker in motion. |

## World

| Setting | Key in `unbound.ini` | Default | Menu choices | Applies | What it does |
|---|---|---|---|---|---|
| Scenery distance | `[Graphics] SceneryDistance` | Original (`0`) | Original (`0`), Twice as far (`1`), No limit (`2`) | Live | See more distant objects at a cost in FPS (782, 769 and 751 in menu order). |
| Corner shading | `[Graphics] AmbientOcclusion` | On (`1`) | Off (`0`), On (`1`) | Live | Darken corners and joints for about 0.12 ms per frame with contact shadows. |
| Shade strength | `[Graphics] AmbientOcclusionStrength` | 35% (`0.35`) | 0% (`0`) to 100% (`1.0`) in steps of 5% (`0.05`) | Restart | Choose how dark corners look when Corner shading is on. |
| Contact shadows | `[Graphics] ContactShadows` | On (`1`) | Off (`0`), On (`1`) | Restart | Add short sun shadows where objects meet as part of Corner shading. |
| Reflections | `[Graphics] Reflections` | Sharp (`1`) | Original (`0`), Sharp (`1`), Full (`2`) | Live | Increase the resolution of live mirrors and screens (Full added 0.246 ms of GPU time at the Factory monitor). |
| Window glass | `[Graphics] GlassReflections` | Sharp (`1`) | Original (`0`), Sharp (`1`), Mirror (`2`), All buildings (`3`) | Live | Choose a still image or live reflections, with All buildings using 514 to 848 MiB of graphics memory and about 4.4 GB of compressed map files. |
| Floor reflections | `[Graphics] FloorReflections` | Off (`0`) | Off (`0`), On (`1`) | Live | Reflect objects you can see on polished floors at a cost of 3% to 5% in frame rate where those floors are visible. |

## Camera

| Setting | Key in `unbound.ini` | Default | Menu choices | Applies | What it does |
|---|---|---|---|---|---|
| Field of view | `[Graphics] FieldOfView` | 90 (original) (`90`) | 75 to 120 in steps of 5, 90 (original) | Live | Change how much you see to the sides, with wider views drawing more objects. |
| Cutscene view | `[Graphics] CutsceneView` | Original (`0`) | Original (`0`), Same as game (`1`) | Live | Choose whether scenes through Faith's eyes use your field of view or the original angle. |
| Fill the screen | `[Graphics] FillScreen` | Off (`0`) | Off (`0`), On (`1`) | Live | Remove black bars during play on screens other than 16:9 while keeping filmed scenes unchanged. |
| Motion blur | `[Graphics] MotionBlur` | On (`1`) | Off (`0`), On (`1`) | Live | Show blur at the edges when you run or fall fast. |
| Depth of field | `[Graphics] DepthOfField` | On (`1`) | Off (`0`), On (`1`) | Live | Blur the background in close-ups while keeping bloom either way. |
| Speed lines | `[Graphics] SpeedLines` | On (`1`) | Off (`0`), On (`1`) | Live | Show thin streaks as you sprint. |
| Smooth arms | `[Graphics] SmoothArms` | On (`1`) | Off (`0`), On (`1`) | Live | Round the outlines of your hands and arms for about 0.015 ms per frame on the GPU. |
| Smooth animation | `[Rate] SmoothAnimation` | On (`1`) | Off (`0`), On (`1`) | Live | Smooth camera and joint motion between animation keys without changing your movement. |

## Glass and debris

| Setting | Key in `unbound.ini` | Default | Menu choices | Applies | What it does |
|---|---|---|---|---|---|
| Broken glass stays | `[Physics] DebrisLies` | 1 minute (`60`) | A few seconds (`0`), 15 seconds (`15`), 1 minute (`60`), 5 minutes (`300`) | Live | Set how long newly settled pieces stay on the floor, where they cost little to draw. |
| Pieces on the floor | `[Physics] DebrisMax` | `4000` | 1000, 2000, 4000, 8000 | Live | Limit resting and flying pieces separately to reduce work in busy scenes, with higher flying limits taking full effect next level. |
| Fade time | `[Physics] DebrisFade` | 3 seconds (`3`) | Instant (`0`), 1 second (`1`), 3 seconds (`3`), 5 seconds (`5`), 10 seconds (`10`) | Restart | Choose how long resting pieces take to shrink away. |
| Flying time | `[Physics] DebrisLifetime` | 4x (`4`) | Original (`1`), 2x (`2`), 4x (`4`), 8x (`8`) | Restart | Extend the time pieces can fly and slide, which can leave more pieces moving at once. |
| Glass filtering | `[Graphics] GlassSoftness` | `1.5` | 0 to 3 in steps of 0.25 | Restart | Soften the crackle pattern on broken glass to reduce flicker with no measurable FPS loss. |
| Glass shine | `[Graphics] GlassShineSoftness` | 40 degrees (`40`) | Original (`0`), 10 degrees (`10`), 20 degrees (`20`), 40 degrees (`40`), 60 degrees (`60`), 90 degrees (`90`) | Restart | Fade highlights as shards turn to reduce blinking for about 9 ms of work at load time. |
| Effects physics | `[Physics] EffectsRate` | 62 a second (`62`) | 62 a second (`62`), 125 a second (`125`), 250 a second (`250`), Every frame (`0`) | Live | Set how often glass, cloth and smoke update, with higher rates taking more processing time. |
| Smooth debris | `[Physics] SmoothDebris` | On (`1`) | Off (`0`), On (`1`) | Restart | Show small pieces in motion between effects steps. |
| Smooth chunks | `[Physics] SmoothChunks` | On (`1`) | Off (`0`), On (`1`) | Restart | Show large pieces and loose crates moving between physics steps. |

## Input

| Setting | Key in `unbound.ini` | Default | Menu choices | Applies | What it does |
|---|---|---|---|---|---|
| Button prompts | `[Input] ButtonPrompts` | Follow device (`follow`) | Follow device (`follow`), Keyboard (`keyboard`), Controller (`controller`) | Live | Follow the last device you used or keep one set of button hints. |
| Raw mouse | `[Input] RawMouse` | On (`1`) | Off (`0`), On (`1`) | Restart | Read mouse movement directly to avoid losing counts at high polling rates. |
| Mouse smoothing | `[Input] MouseSmoothing` | Off (`0`) | Off (`0`), On (`1`) | Live | Restore the game's smoothing, which changes your sensitivity with frame rate. |
| Late input | `[Rate] LateInput` | Off (`0`) | Off (`0`), On (`1`) | Live | Read input later to save about 0.24 ms of delay for about 5% fewer frames when uncapped. |
| Analog keyboard | `[Input] AnalogKeyboards` | Wooting (`31E3`) | Wooting (`31E3`), None (empty) | Restart | Treat a keyboard's built-in controller as a keyboard so you can still use your gamepad. |

## Interface

| Setting | Key in `unbound.ini` | Default | Menu choices | Applies | What it does |
|---|---|---|---|---|---|
| Scale interface | `[UI] ScaleHUD` | On (`1`) | Off (`0`), On (`1`) | Restart | Keep the shape and size of menus and the HUD on wide displays. |
| Frame counter | `[Overlay] FrameRate` | Off (`0`) | Off (`0`), On (`1`) | Live | Show FPS and the 1% low. |
| Detailed counter | `[Overlay] Detail` | Off (`0`) | Off (`0`), On (`1`) | Restart | Add a graph, frame times, game steps and debris to the counter. |
| Counter position | `[Overlay] Position` | Right (`right`) | Right (`right`), Center (`center`) | Restart | Place the counter on the right or in the middle of the top edge. |
| Counter title | `[Overlay] Title` | None (empty) | None (empty), Unbound, Performance | Restart | Choose a heading for the detailed counter or type your own in the file. |
| Skip intro videos | `[Startup] SkipIntro` | On (`1`) | Off (`0`), On (`1`) | Restart | Skip the splash screen and intro videos to go straight to the menu. |

## Speedrun

| Setting | Key in `unbound.ini` | Default | Menu choices | Applies | What it does |
|---|---|---|---|---|---|
| Game engine | `[Rate] EngineRate` | Every frame (`0`) | Every frame (`0`), Original (62 Hz) (`62`) | Live | Use one game step per frame or the original 62 steps per second, which can delay movement by up to 16.13 ms while free look still updates every frame. |
| Trick timing | `[Rate] StockWindows` | On (`1`) | Off (`0`), On (`1`) | Restart | Keep the original timing windows for wall boosts and other tricks at high frame rates in Every frame mode. |
| Quick restart | `[Core] QuickRestart` | On (`1`) | Off (`0`), On (`1`) | Restart | Skip the one-second pause after a death as soon as textures finish loading. |

## Advanced: system

| Setting | Key in `unbound.ini` | Default | Menu choices | Applies | What it does |
|---|---|---|---|---|---|
| Recover pacing | `[Render] FreeStuckPace` | On (`1`) | Off (`0`), On (`1`) | Restart | Recover the frame rate if it drops after switching windows. |
| Frame priority | `[Smooth] FrameThreadPriority` | Highest (`2`) | Normal (`0`), High (`1`), Highest (`2`) | Restart | Give the game and renderer higher priority while you play in the foreground on six or more logical cores. |
| Busy cores | `[Smooth] AvoidInterruptedCore` | Prefer idle (`1`) | Off (`0`), Prefer idle (`1`), Idle only (`2`) | Restart | Keep drawing away from cores busy with devices such as your mouse. |
| Effects threads | `[Physics] EffectsCores` | Auto (`0`) | Auto (`0`), 1, 2, 4, 6, 8, 12, 16, 24, 32 | Restart | Set how many threads test glass and particles against the level, unless UnhobbleX already handles them. |
| Reserve cores | `[Physics] ReserveFrameCores` | On (`1`) | Off (`0`), On (`1`) | Restart | Leave up to four logical processors for drawing and the graphics driver when Effects threads is on Auto. |
| Fast memory | `[Core] FastHeap` | On (`1`) | Off (`0`), On (`1`) | Restart | Give each thread its own memory pool to reduce waiting. |
| Device checks | `[Render] CheckDeviceOncePerFrame` | On (`1`) | Off (`0`), On (`1`) | Restart | Check the graphics device once per frame instead of for each object. |
| Skip overlay wait | `[Render] NeverWaitForOverlay` | On (`1`) | Off (`0`), On (`1`) | Restart | Avoid waiting up to 10 ms per frame for the Steam overlay when it is closed. |
| Held keys | `[SpareTime] HeldKeysOnly` | On (`1`) | Off (`0`), On (`1`) | Restart | Ask Windows only about keys you are holding. |
| Find controllers | `[FastLoad] ControllerQuery` | On (`1`) | Off (`0`), On (`1`) | Restart | Find controllers by name to save about a second at startup with controllers connected. |
| Read ahead | `[FastLoad] ReadAhead` | On (`1`) | Off (`0`), On (`1`) | Restart | Read larger blocks of data during startup. |
| Shader checks | `[FastLoad] ShaderCRC` | On (`1`) | Off (`0`), On (`1`) | Restart | Check shaders faster when loading the game. |
| Sound updates | `[SpareTime] SoundRate` | Off (`0`) | Off (`0`), On (`1`) | Restart | Update sound 62 times a second while starting new sounds immediately (experimental). |

## Advanced: engine

| Setting | Key in `unbound.ini` | Default | Menu choices | Applies | What it does |
|---|---|---|---|---|---|
| Fast math | `[FastTick] MatrixMath` | On (`1`) | Off (`0`), On (`1`) | Restart | Speed up matrix calculations with small possible rounding differences. |
| Fast scripts | `[FastTick] ScriptVM` | On (`1`) | Off (`0`), On (`1`) | Restart | Reduce the work needed to run each game script. |
| Fast visibility | `[Render] FastVisibility` | On (`1`) | Off (`0`), On (`1`) | Restart | Check which objects are in view in batches. |
| Reuse visibility | `[Render] NeverWaitForVisibility` | On (`1`) | Off (`0`), On (`1`) | Restart | Reuse the last visibility result for a frame if the graphics card is late. |
| Light captures | `[Render] FastSmallPictures` | On (`1`) | Off (`0`), On (`1`) | Restart | Skip objects outside the small views used for character lighting. |
| Texture updates | `[FastTick] TextureStreamingRate` | On (`1`) | Off (`0`), On (`1`) | Restart | Check which textures to load 62 times a second during play and every frame while loading. |
| Hidden poses | `[FastTick] OffscreenSkelRate` | On (`1`) | Off (`0`), On (`1`) | Restart | Update characters outside your view 62 times a second. |
| Parallel effects | `[Physics] EffectsOffGameThread` | On (`1`) | Off (`0`), On (`1`) | Restart | Compute glass, cloth and particles alongside the game. |
| Parallel cloth | `[Physics] ClothOffGameThread` | On (`1`) | Off (`0`), On (`1`) | Restart | Run curtain and tarp physics alongside the game on any graphics card. |
| Fast cloth | `[Render] FastCloth` | On (`1`) | Off (`0`), On (`1`) | Restart | Move four points of a curtain or flag at a time. |
| Bundled PhysX | `[Physics] OwnPhysX` | On (`1`) | Off (`0`), On (`1`) | Restart | Use the physics library supplied with the game even if you have another version installed. |

## Editing the file

Close the game and open `Binaries\unbound.ini` beside `dinput8.dll`, wherever you installed the game. Folder names can contain non-English characters. You can use UTF-8, UTF-16 or Windows ANSI. For decimals, `0,35` and `0.35` both work. Delete a setting's line to restore its default. [Setup](INSTALL.md) keeps your edits when you update.

For example, to hide UNBOUND and the two Video presets, change the line under `[Menu]` and restart. Set it back to `1` to show them again.

```ini
[Menu]
Page=0
```

The menu shows values outside its lists as **Custom** and keeps them when you edit other rows. Here are some choices you can make in the file.

- Under `[Rate]`, set `Limit` to any rate of 10 FPS or more. Lower values remove the limit.
- Under `[Graphics]`, you can set `FieldOfView` from 60 to 140 degrees at 16:9. **Fill the screen** appears for other screen shapes or when already on. With Direct3D 9, **Corner shading** together with Anti-Aliasing needs a Radeon.
- **Renderer** appears when the Vulkan DLL is present. For Windows D3D9On12, set `Backend=on12` under `[Render]`. **All buildings** needs Unbound's Vulkan renderer and `city.exe`. You see **Mirror** until your map is ready or if the renderer cannot offer All buildings. See [map preparation](TROUBLESHOOTING.md).
- Under `[Physics]`, set `DebrisMax=0` to remove the piece limit or set `DebrisLies` to a number of seconds. More moving pieces can lower your frame rate.
- Under `[Input]`, set `ButtonPrompts=stock` for **Game default** or list up to 16 USB vendor IDs in `AnalogKeyboards`. Under `[Overlay]`, type your own heading after `Title=`.
- Use [Setup](PARTS.md) to change `[Parts]` and the files each part needs. To turn off a single module, see [Troubleshooting](TROUBLESHOOTING.md). Only development builds use `UNBOUND_<Section>_<Key>` overrides that lock a menu row.

## Other file settings

These keys are optional. Restart after editing them unless the table says otherwise. The game writes the preset records for you.

| Section | Key | Default | Values | What it does |
|---|---|---|---|---|
| `Rate` | `SmoothTurning` | `1` | `0`, `1` | Rate-independent AI turning, leg direction, weapon sway and crowd height smoothing. |
| `Render` | `DxvkPath` | `unbound\d3d9.dll` (beside `dinput8.dll`) | path | Path to the DXVK `d3d9.dll` loaded when `Backend=dxvk`. |
| `Render` | `VisibleRequeryRate` | `1` | `0`, `1` | Scales random visible-object occlusion requeries to 62 Hz in the main view. |
| `Render` | `ReuseParticleDeclarations` | `1` | `0`, `1` | Reuses unchanged RHI vertex declarations for instanced mesh particles. |
| `Render` | `LazyActorVisibility` | `1` | `0`, `1` | Updates actor visibility timestamps through the compact visible-primitive bitmask. |
| `FastDraw` | `AllDrawLists` | `1` | `0`, `1` | Extends `FastDraw` bitmask walks to six additional static draw lists. |
| `Graphics` | `CityFolder` | `%LOCALAPPDATA%\Unbound\city` | folder path | Custom directory for `city.exe` prepared map packs (`GlassReflections=3`). |
| `Graphics` | `CityLines` | `0` | `0` (half screen height), positive integer | Vertical ray-trace resolution for `GlassReflections=3` (capped at screen height). |
| `Graphics` | `HDROutput` | `auto` | `auto`, `scrgb`, `hdr10` | Preferred Vulkan HDR swapchain format when HDR is active. |
| `Graphics` | `DitherStrength` | `1.0` | `0.0` to `2.0` | Amplitude of output dithering in least-significant-bit steps. |
| `Graphics` | `ReadableDepth` | `1` | `0`, `1` | Allocates non-MSAA scene depth as `INTZ` so shaders read depth without a copy. |
| `Graphics` | `AmbientOcclusionRadius` | `60.0` | positive units | World-space sampling radius in Unreal units (~1 cm) for `AmbientOcclusion`. |
| `Graphics` | `AmbientOcclusionMaxDistance` | `6000.0` | positive units | Distance in Unreal units beyond which `AmbientOcclusion` fades out. |
| `Graphics` | `ContactShadowsStrength` | `0.35` | `0.0` to `1.0` | Darkness of `ContactShadows`. |
| `Graphics` | `ContactShadowsLength` | `25.0` | positive units | Raymarch length in Unreal units (~25 cm) for `ContactShadows`. |
| `Graphics` | `EdgeSmoothingStrength` | `1.0` | `0.0` to `1.0` | Blend weight multiplier for `EdgeSmoothing` (`<= 0.001` disables SMAA). |
| `Graphics` | `EdgeSmoothingThreshold` | `0.08` | positive float | Perceptual luma contrast threshold for SMAA edge detection. |
| `Graphics` | `ShadowAtlasResolution` | `4096` | positive integer | Dynamic shadow depth atlas width and height cap when `ShadowQuality=1`. |
| `Graphics` | `MaxShadowResolution` | `2048` | positive integer | Maximum per-caster projected shadow resolution when `ShadowQuality=1`. |
| `Graphics` | `MinShadowResolution` | `128` | positive integer | Minimum distant projected shadow resolution when `ShadowQuality=1`. |
| `Graphics` | `ShadowTexelsPerPixel` | `3.5` | positive float | Projected shadow texel density multiplier when `ShadowQuality=1`. |
| `Graphics` | `ShadowBranchingPCF` | `1` | `0`, `1` | Enables 3rd-tier rotated Branching PCF shadow filtering when `ShadowQuality=1`. |
| `Graphics` | `ShadowDepthBias` | `0.012` | `0.001` to `0.1` | Projected shadow depth bias when `ShadowQuality=1`. |
| `Graphics` | `ShadowFilterRadius` | `2.0` | `0.5` to `8.0` | Branching PCF filter radius when `ShadowQuality=1`. |
| `Graphics` | `OnlyStreamInTextures` | `1` | `0`, `1` | Keeps textures rendered within the last 300 seconds at full mip resolution. |
| `Graphics` | `DisableLightMapStreaming` | `1` | `0`, `1` | Prevents distance-based mip dropping on baked directional lightmaps. |
| `Graphics` | `MipBiasEnabled` | `1` | `0`, `1` | Master switch for selective `MipBias` tagging on sRGB colour textures. |
| `Graphics` | `MotionBlurRateFix` | `1` | `0`, `1` | Makes radial motion blur direction and strength smoothing independent of frame rate. |
| `Graphics` | `HudSmoothingRateFix` | `1` | `0`, `1` | Makes Reaction Time aim focus, saturation fade-out and DOF autofocus rate-independent. |
| `Graphics` | `CharacterLodLog` | `0` | `0`, `1` | Logs per-second skeletal mesh draw counts per LOD (`lod0`..`lod3`) to `unbound.log`. |
| `Physics` | `AllClothOffGameThread` | `1` | `0`, `1` | Includes cloth actors marked without a compartment when `ClothOffGameThread=1`. |
| `Physics` | `SmoothCloth` | `1` | `0`, `1` | Interpolates cloth vertices and normals between effects physics steps. |
| `Physics` | `DebrisRests` | `1` | `0`, `1` | Removes stationary full-size debris pieces from PhysX into draw-only storage. |
| `Physics` | `DebrisWakes` | `1` | `0`, `1` | Returns resting debris pieces to PhysX when kicked by pawns or hit by moving rigid bodies. |
| `Physics` | `DebrisWind` | `1` | `0`, `1` | Returns resting debris pieces to PhysX inside active radial or cylindrical force fields. |
| `Physics` | `DebrisAtEffectsRate` | `0` | `0`, `1` | Steps the rigid debris compartment at `EffectsRate` when `EffectsRate > 0`. |
| `Physics` | `NeverWaitForEffects` | `1` | `0`, `1` | Skips starting a new physics step while the previous async effects step is still running (up to 0.1 s owed). |
| `Physics` | `KeepNewPieces` | `1` | `0`, `1` | Holds newly spawned shards and sparks across a skipped physics step instead of dropping them. |
| `Physics` | `BurstsOnce` | `1` | `0`, `1` | Prevents particle burst lists from firing a second time at `t = 0` on an emitter LOD change above 62 FPS. |
| `Physics` | `EffectsClock` | `1` | `0`, `1` | Replaces the stock integer-step particle clock so effects age accurately below 62 FPS. |
| `FastTick` | `LightBlend` | `1` | `0`, `1` | SSE2 blend of dynamic character spherical-harmonic lighting environments. |
| `FastTick` | `EmitterRegistration` | `1` | `0`, `1` | Index-hint fast check when re-registering active PhysX emitters each tick. |
| `FastTick` | `EmitterBoxMerge` | `1` | `0`, `1` | SSE2 bounding-box union for particle emitter components. |
| `FastTick` | `FastFindFunction` | `1` | `0`, `1` | Inlined class/state hash walk for UnrealScript `FindFunction` lookups. |
| `FastTick` | `CleanComponents` | `1` | `0`, `1` | Skips actor-to-world matrix rebuilds when all components on an actor are clean. |
| `FastTick` | `FastBoundsTransform` | `1` | `0`, `1` | SIMD box-extent transform for primitive visibility bounds. |
| `Smooth` | `PhysicsThreadPriority` | `0` | `-2` to `1` | Thread priority offset for PhysX worker threads. |
| `Smooth` | `PhysicsThreadCores` | `0` | `0` (all), `1` to `32` | Restricts PhysX worker threads to the last N logical processors of the process. |
| `Smooth` | `TextureDetailPerSecond` | `1` | `0`, `1` | Scales the 3 MB per-frame new texture-streaming budget to 3 MB per 1/62 s. |
| `Smooth` | `ShortCleanUpSteps` | `1` | `0`, `1` | Checks the incremental object purge time budget after every object instead of every 100. |
| `Smooth` | `SearchUnusedWhenStill` | `1` | `0`, `1` | Runs periodic garbage collection early during a 2 s still view and defers it during continuous motion while address space stays above 700 MB. |
| `Smooth` | `LogLongWork` | `1` | `0`, `1` | Logs garbage-collection searches and streamed sublevel removals over 1 ms. |
| `Smooth` | `ShadersAtLoad` | `0` | `0`, `1` | Initializes material shaders during level loads instead of on first draw (uses more 32-bit memory and load time). |
| `Smooth` | `LogInBackground` | `1` | `0`, `1` | Writes `unbound.log` on a background thread after `engine ready`, flushing `ERROR` lines synchronously. |
| `Smooth` | `SpreadEnemyWork` | `1` | `0`, `1` | Staggers 62 Hz crowd, riot, AI manager, pursuit and landing checks across separate frames. |
| `FastLoad` | `LogTimes` | `1` | `0`, `1` | Logs startup elapsed times from process creation to first tick, world and running level. |
| `Menu` | `Preset` | empty | empty, `frames`, `ultra` | Written by **Save Settings** to record the active Unbound graphics preset ([PRESETS.md](PRESETS.md)). |
| `Menu` | `PresetVersion` | `0` | integer (`1`) | Written automatically to track automatic preset upgrades across mod updates. |
| `Menu` | `BeforePreset1` | empty | `Key=Value, ...` | Written automatically before a preset version 1 upgrade to record your previous values. |
| `Menu` | `Dump` | `0` | `0`, `1` | Logs the layout of Options, UNBOUND or Video to `unbound.log` the next time you open the page. |
| `Overlay` | `Note` | empty | text | Optional caption line drawn below the graph on the detailed counter (`Detail=1`). |
| `Input` | `PromptsFollowDevice` | `1` | `0`, `1` | Legacy fallback when `ButtonPrompts` is unset (`0` defaults unset `ButtonPrompts` to `stock`). |
