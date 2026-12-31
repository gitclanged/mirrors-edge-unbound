# Graphics presets

Open **Options → UNBOUND** from the main menu or while paused. Set **Group** to **Presets and frame rate** and change **Preset**. Choose **Unbound Frames** for frame rate or **Unbound Ultra** for detail. A new install starts at **Custom** with the [default settings](SETTINGS.md) between the two.

You need the [Graphics part](PARTS.md) for presets. You can also move right past **Highest** on **Options → Video → Graphics Quality** in the main menu. While paused, use UNBOUND. Game Settings is unchanged.

## What each preset sets

Both presets set **Texture Detail** and **Graphics Quality** to **Highest** and turn **PhysX** on. They change Anti-Aliasing and the settings below. They skip settings you don't have. Restart if you change **Contact shadows**, **Fine shadows** or **High precision** in either direction.

| Setting | Key in `unbound.ini` | Unbound Frames | Unbound Ultra |
|---|---|---|---|
| Texture Detail (game) | Game profile | Highest | Highest |
| Graphics Quality (game) | Game profile | Highest | Highest |
| Anti-Aliasing (game) | Game profile | Off | `4x` if offered, otherwise keeps your current choice |
| PhysX (game) | Game profile | On | On |
| Smoothing method | `[Graphics] EdgeSmoothing` | Off (`0`) | SMAA (`1`) |
| Corner shading | `[Graphics] AmbientOcclusion` | Off (`0`) | On (`1`) |
| Contact shadows | `[Graphics] ContactShadows` | Off (`0`) | On (`1`) |
| Fine shadows | `[Graphics] ShadowQuality` | Off (`0`) | On (`1`) |
| Character detail | `[Graphics] CharacterDetail` | Maximum (`2`) | Maximum (`2`) |
| Character lighting | `[Graphics] CharacterLight` | Off (`0`) | On (`1`) |
| Smooth arms | `[Graphics] SmoothArms` | On (`1`) | On (`1`) |
| Character models | `[Graphics] CharacterModels` | Best (`1`) | Best (`1`) |
| Character shadow | `[Graphics] CharacterShadows` | Off (`0`) | On (`1`) |
| Scenery distance | `[Graphics] SceneryDistance` | Original (`0`) | Twice as far (`1`) |
| Reflections | `[Graphics] Reflections` | Original (`0`) | Full (`2`) |
| Window glass | `[Graphics] GlassReflections` | Original (`0`) | All buildings (`3`) if supported, otherwise Mirror (`2`) |
| Floor reflections | `[Graphics] FloorReflections` | Off (`0`) | On (`1`) |
| High precision | `[Graphics] HighPrecision` | On (`1`) | On (`1`) |
| Pieces on the floor | `[Physics] DebrisMax` | `1000` | `8000` |
| Broken glass stays | `[Physics] DebrisLies` | A few seconds (`0`) | 5 minutes (`300`) |
| Effects physics | `[Physics] EffectsRate` | 62 a second (`62`) | Every frame (`0`) |
| Smooth animation | `[Rate] SmoothAnimation` | On (`1`) | On (`1`) |

Neither preset selects FSR. After choosing a preset, you can select **FSR 3.1** or **FSR 4** under **Graphics → Smoothing method** and restart. Each appears only on supported Vulkan cards. [See what we measured](FSR.md#escape-flyby-at-67-scene-size). Your MSAA preference stays saved.

## What presets leave alone

You keep your resolution, Vertical Sync, brightness, contrast, field of view, cutscene view, screen shape, motion blur, depth of field and speed lines. Presets also leave the frame rate limit, minimum frame rate, scene size, smallest scene, counter, renderer, AMD Anti-Lag 2 and HDR settings alone. They keep your input settings, including button prompts, mouse options and Late input, as well as Game engine and Skip intro videos.

## Preview, save or go back

- Choosing a preset changes settings across several UNBOUND groups and the four game controls above. You see live changes immediately. If you start at **Custom**, cycling back to it on UNBOUND before saving restores your earlier choices.
- Select **Save Settings** to keep your changes. Unbound normally waits for the game to save your profile. If you confirm a PhysX change that closes the game, Unbound saves before exit. It writes your changes, `[Menu] Preset=frames` or `Preset=ultra` and `PresetVersion=1` to `unbound.ini`. Check the description for a restart notice.
- Choose **Cancel** and confirm to undo unsaved changes. **Defaults** on UNBOUND resets all available groups and discards pending preset changes to the game's controls. **Defaults** on Video uses the game's detected settings and discards pending mod changes. To reset both, use **Defaults** and **Save Settings** on each page.
- Change a linked UNBOUND setting to switch to **Custom** and keep the other values. Video then shows the game's own quality level. Both presets store **Highest** (index `4`) in your profile, so it stays valid after uninstalling. See [preset details](dev/PRESETS.md).
- **World → Window glass** uses **Mirror** until **All buildings** finishes preparing your map. If your renderer cannot offer All buildings, a saved `3` also appears as **Mirror**.
- When you update with an unchanged preset, Unbound upgrades newly linked settings on the first game step and records the old values in `[Menu] BeforePreset1`.
- Only development builds lock rows through `UNBOUND_<Section>_<Key>` environment variables. The arrows skip a preset if it conflicts with a locked value.

## Measured performance

Tested on Ryzen 9 7950X3D, Radeon RX 7900 XTX, Windows 11, `2560×1440`, Vulkan (`Backend=dxvk`), HDR on, uncapped, not recording, Escape `ChaseFlyby` (three alternating flights per row, level seconds 11–55; mouse-to-GPU input delay measured over seconds 56–62; see [dev/SLOW_FRAMES.md](dev/SLOW_FRAMES.md)):

| Preset | Average FPS | 1% low | 0.1% low | Mean frame time | Mouse to finished picture |
|---|---:|---:|---:|---:|---:|
| **Unbound Frames** | 1090 | 574 | 435 | 0.917 ms | 2.40 ms |
| **Unbound Ultra** (`Window glass = Mirror`) | 771 | 474 | 367 | 1.297 ms | 3.80 ms |
| **Unbound Ultra** (`Window glass = All buildings`, default) | 581 | 401 | 335 | 1.720 ms | 4.26 ms |

In the heaviest GPU-bound stretch of **Unbound Ultra** (Escape `ChaseFlyby` seconds 26–32, `2560×1440`, three alternating flights; see [dev/PRESETS.md](dev/PRESETS.md)):

- Keeping **Presets and frame rate → AMD Anti-Lag 2** on (`[Render] AntiLag=1`, default) averaged `519` FPS (`386` 1% low, `5.5 ms` mouse-to-GPU delay) versus `521` FPS (`411` 1% low, `6.7 ms` delay) with Anti-Lag 2 off, saving about `1.2 ms` of input delay when GPU-bound.
- Running **Glass and debris → Effects physics** every frame (`EffectsRate=0`, Ultra's setting) averaged `519` FPS (`392` 1% low) versus `518` FPS (`372` 1% low) at `62` per second.
