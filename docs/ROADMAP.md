# Roadmap

These plans have no release dates.

## Before 1.0

0.9 was the first version other people could play, 0.95 is the second. We have tested both on one PC. 1.0 follows when the reported crashes and wrong behaviour are solved. The most useful reports come from:

- NVIDIA and Intel graphics cards, slower processors, laptops and Windows 10
- a whole playthrough of the story, and speedrunners on **Original (62 Hz)**
- real controllers: DualSense by cable and wireless, Xbox, two at once
- spatial sound, headphones and speaker sets

Being looked into: single frames of about half a second. Since 0.95 the log records where long frames spent their time, so please attach it to a report.

Tested with a simulated pad, not with real ones yet: looking around with the [DualSense touchpad and gyro](CONTROLLER.md#looking-around), the extra buttons of the DualSense Edge, and gyro and back buttons of the [GameSir G7 Pro](CONTROLLER.md#gamesir-g7-pro).

[How to report a problem](TROUBLESHOOTING.md#how-to-report-a-problem)

## Available in 0.95

Open **Options → UNBOUND** from the main menu or while paused. Use **Group** on the first row to find the [settings](SETTINGS.md) for your installed parts. Empty groups disappear.

Choose **Presets and frame rate → Preset** for **Unbound Frames** or **Unbound Ultra**. These [presets](PRESETS.md) also appear after **Highest** on **Video → Graphics Quality**. They set four existing Video controls where available. These are **Texture Detail**, **Graphics Quality**, **Anti-Aliasing** and **PhysX**. Game Settings stays unchanged. The page runs in memory and leaves your game packages alone.

Under **Camera** you can already adjust **Field of view**, **Cutscene view**, **Fill the screen**, **Motion blur**, **Depth of field** and **Speed lines**.

- [Graphics](GRAPHICS.md) offers supersampling, [FSR 3.1](FSR.md), bloom intensity and camera motion controls.
- [Sharp HUD](dev/SHARP_HUD.md) sharpens existing details. [Subtitles and centre dot](SUBTITLES.md) add sizing and an optional subtitle box.
- [Input](SETTINGS.md#input) adds PlayStation prompts and finer mouse control, including uniform turns. Adjust [controller sticks](STICKS.md) and assign [quick keys](QUICK_KEYS.md) and extra mouse buttons.
- [Photo mode](PHOTO.md) freezes offline story play and saves a picture without overlays.
- [Practice](PRACTICE.md) adds eight spots and slow motion for offline story play, plus a speedometer, pressed keys and move timing.
- [Race connection](OFFLINE_TRIALS.md) skips the sign-in question. You can [open all races offline](UNLOCK_TRIALS.md) or shorten the [time trial countdown](COUNTDOWN.md). The [chapter clock](SPEEDRUN.md) corrects rounding in Every frame mode.
- [Save backups](SAVES.md) keep recent copies of changed files. You can also [load a companion DLL](OTHER_MODS.md).
- [DualSense](CONTROLLER.md) works directly, by cable or wireless: haptics, triggers, touchpad, light and radio voices from the speaker.
- [Sound](SOUND.md) plays in 3D through Windows spatial sound, headphones or your speakers.
- [Splits](SPLITS.md) time trials, chapters and the full game, also with LiveSplit.

## Planned features

| Feature | What it does | Notes |
|---|---|---|
| DLSS and XeSS | More smoothing and upscaling methods | Same helper as FSR 4. DLSS needs somebody with an NVIDIA card to test it |
| Compatibility with other mods | Test major community mods and recognize more third-party DLLs in Setup | Check for other mods that change the same game code |
| High-resolution HUD icons | Redrawn HUD icons and reticles above 1080p | Original Unbound artwork only |
| Practice course selection | Start from a chosen course or checkpoint | Keep practice separate from saved results |

## New in 0.95

[True black](SETTINGS.md), [FSR 4](FSR.md#fsr-4), a [startup check in Setup](INSTALL.md), a [list of custom maps](OTHER_MODS.md#custom-maps), a [developer console key](QUICK_KEYS.md#developer-console), touchpad and gyro look, **Splits** during a run. See the [changelog](../CHANGELOG.md).

## Looked into and left out

- **Voices in another language than the text.** The voice packages also hold fonts and menu pictures, and their contents differ between languages.
- **A bigger texture memory pool.** The PC version never reads that setting.
- **Deeper corner shading.** We built a stronger version with two sizes and compared it in eight places, also next to guards. The game's own light already carries this shading, so the two pictures look the same.
- **Rounder objects.** More edges on pipes, tanks and wheels move the outline by 0.24 pixels at 1440p (the middle of 27,492 measured views).

## Later ideas

- Reduced distant wall flicker
- Try [Steam Deck and Linux](LINUX.md) on a real device
- Verification of other store executables (such as the GOG release, currently unsupported)
