# Roadmap

These plans have no release dates.

## Before 1.0

0.9 is the first version other people can play. Until now it ran on one PC. 1.0 follows when the crashes and wrong behaviour reported for 0.9 are solved. The most useful reports come from:

- NVIDIA and Intel graphics cards, slower processors, laptops and Windows 10
- a whole playthrough of the story, and speedrunners on **Original (62 Hz)**
- real controllers: DualSense by cable and wireless, Xbox, two at once
- spatial sound, headphones and speaker sets

Known and being worked on: in the storm drain chapter the fog on the ground moves only near Faith, and frame times can jump there.

[How to report a problem](TROUBLESHOOTING.md#how-to-report-a-problem)

## Available in 0.9.0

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
| FSR 4, DLSS and XeSS | More smoothing and upscaling methods | They exist only as 64-bit libraries, so a helper program has to run them |
| Compatibility with other mods | Test major community mods and recognize more third-party DLLs in Setup | Check for other mods that change the same game code |
| High-resolution HUD icons | Redrawn HUD icons and reticles above 1080p | Original Unbound artwork only |
| Practice course selection | Start from a chosen course or checkpoint | Keep practice separate from saved results |

## Later ideas

- Separate voice language and text language
- True black level option
- Reduced distant wall flicker
- First-launch verification check in the installer
- Higher texture-streaming memory pool
- Steam Deck and Linux verification
- Developer console access
- In-game list of installed custom maps
- Verification of other store executables (such as the GOG release, currently unsupported)
