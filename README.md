# Mirror's Edge Unbound

Unbound is a mod for Mirror's Edge (2008) on PC that aims to modernize and optimize the game. Updated controller support, unlocked framerates, improved physx detail and performance, and more.

Full feature list: 

Graphics and Engine

• Uncapped FPS
• Unlocked or 62 Hz engine toggle (for speedrunning accuracy)
• Custom Vulkan renderer
• Multithreaded PhysX
• Faster startup and respawns
• HDR
• FSR 3.1 and FSR 4 (DLSS and XeSS are planned)
• SMAA and supersampling
• Ambient occlusion, contact shadows
• Building, window and floor reflections
• Improved character models and lighting
• Longer draw distance
• FOV slider, ultrawide support
• Bloom, motion blur, DoF, speed line and camera shake controls

Input

• AMD Anti-Lag 2
• Raw mouse input
• Full DualSense support: haptics, adaptive triggers, touchpad, light bar, speaker
• Xbox trigger rumble
• Wooting analog movement
• Multiple controllers with auto-switching
• Automatic button prompts
• Stick tuning

Interface and sound

• Sharp, scaled HUD and text
• Photo mode
• Intro skip
• Save backups
• 3D sound with Dolby Atmos

Speedrunning

• Practice mode: saved spots, slow motion, speedometer, key display, trick timing
• Splits and LiveSplit
• Offline races, all courses unlocked
• Shorter countdown

> **0.95 is a test version.** We have tested it on one PC so far. Setup backs up what it replaces and can remove everything again. If something breaks, please [report it](docs/TROUBLESHOOTING.md#how-to-report-a-problem). What still has to happen before 1.0 is in the [roadmap](docs/ROADMAP.md#before-10).

![Original and Unbound side by side](docs/images/overview.jpg)

## First steps

You need the Steam release of Mirror's Edge (`MirrorsEdge.exe` 1.0.1.0) and 64-bit Windows 10 or 11. For the default Vulkan renderer, use a graphics card with Vulkan 1.3. Setup checks the game before changing files.

On [Steam Deck or Linux with Proton](docs/LINUX.md), use the manual ZIP and set a Steam launch option. We haven't tested this yet.

1. **Install.** Download `UnboundSetup.exe` and `SHA256SUMS.txt` from the project's GitHub Releases page. Setup is unsigned. [Check the download](docs/INSTALL.md), close the game, run Setup and check the folder. Choose **Install** for all six parts, or **What to install** to pick [individual parts](docs/PARTS.md).
2. **Open Options → UNBOUND.** Start the game through Steam. You can open the page from the main menu or while paused. Move left or right on **Group**, the first row.
3. **Choose a preset.** With Graphics installed, select **Presets and frame rate → Preset**. Choose **Unbound Frames** for higher frame rates or **Unbound Ultra** for more detail. Select **Save Settings** and restart if prompted. Leave **Custom** selected to keep the defaults on a new install.

![Group and settings on the UNBOUND page](docs/images/settings.jpg)

Both [presets](docs/PRESETS.md) also appear after **Highest** on **Video → Graphics Quality** in the main menu. Game Settings stays unchanged. You can edit all [119 settings](docs/SETTINGS.md) in `Binaries\unbound.ini`.

Use [Practice](docs/PRACTICE.md) to repeat a jump in offline story play or freeze the scene with [Photo mode](docs/PHOTO.md). You can also use a [DualSense controller](docs/CONTROLLER.md) directly, by cable or wireless, adjust [controller sticks](docs/STICKS.md) and [subtitles](docs/SUBTITLES.md), assign [quick keys](docs/QUICK_KEYS.md) or [open all races offline](docs/UNLOCK_TRIALS.md).

To set a cap, go to **Presets and frame rate → Frame rate limit**. You can choose your screen's refresh rate. The default is **None**.

Ultra selects **World → Window glass → All buildings** when available. The first time, Unbound prepares maps from your game files in the background. Allow about 4.5 GB with compression and up to 11 GB during preparation. Check the Window glass description for progress.

[3D sound](docs/SOUND.md) follows the output you chose in Windows: Dolby Atmos and other spatial sound, headphones or speakers. Wooting keyboards walk and run by key depth without a gamepad profile.

Setup backs up files before replacing them. Run it again to update, change parts, repair or uninstall. See [Installation and removal](docs/INSTALL.md) for backups and manual ZIP instructions.

## Speed

The same 58 second flight through the first chapter, at 2560×1440, highest quality, PhysX on. Median of three runs without recording. Ryzen 9 7950X3D, Radeon RX 7900 XTX, Windows 11.

| Version | Average FPS | 1% low | 0.1% low | Slowest frame |
| --- | ---: | ---: | ---: | ---: |
| Original game (limited to 62 FPS) | 50 | 19 | 15 | 79.1 ms |
| Unbound Frames | 1124 | 749 | 613 | 3.1 ms |
| Unbound Frames with the original 62 steps | 1158 | 715 | 527 | 5.7 ms |
| Unbound Ultra | 587 | 409 | 332 | 6.8 ms |

The Frames preset turns Anti-Aliasing off, the original and Ultra run with 4×. Other PCs will show other numbers. This is the only PC it has been measured on so far.

## What you can install

| Part | What changes |
|---|---|
| Frame rate | Movement, jumps, enemies and animation use the original 62 Hz timing as a reference. You can set a frame limit independently and adjust camera motion and the chapter race clock. |
| Performance | The game checks visibility in batches, shares particle collision work across cores and skips the one-second wait after death once textures finish loading. You can also use supersampling. |
| Graphics | You can adjust reflections, shading, shadows, character detail, bloom, HDR and field of view. See [graphics costs](docs/GRAPHICS.md). |
| Glass | You can keep glass, wood and paper on the ground longer. People and wind can move the pieces again. |
| Interface | You get scaled menus, HUD and subtitle controls, mouse input, button prompts, quick keys, practice tools, photo mode, offline race options and save backups. |
| Sound | You hear where sounds come from, through Windows spatial sound, headphones or your speakers. |

Several parts share a modified [DXVK](https://github.com/doitsujin/dxvk) renderer. You can switch to Direct3D 9 under **Presets and frame rate → Renderer**.

## Speedruns

[Splits](docs/SPLITS.md) show your times against your best run and can drive LiveSplit. Choose **Options → UNBOUND → Speedrun → Game engine → Original (62 Hz)** for the original movement steps. Movement keys can take up to one step longer to respond. In **Every frame** mode, some tricks have different timing or success rates. See [movement tests](docs/SPEEDRUN.md) and check the rules of your leaderboard before submitting a run.

## Known limits

* Setup accepts only the Steam executable above. GOG, EA App and disc releases are unsupported.
* Testing used one AMD PC. NVIDIA and Intel graphics cards, slower PCs and Windows 10 are untested.
* Floor reflections show only objects on screen. All buildings leaves out people, doors, trains and water.
* Filmed cutscenes keep their original frame rate and shape.

## Other mods and troubleshooting

* **Framerate Independence** also uses `dinput8.dll`. Setup backs it up and restores it on uninstall. Avoid running both frame rate mods together.
* **UnhobbleX** can stay installed. Unbound leaves its particle collision work alone.
* Compatibility with other mods, including texture, map and save mods, is unverified.

See [Troubleshooting](docs/TROUBLESHOOTING.md). If you report a problem, copy `Binaries\unbound.log` before you start the game again and attach it to your report.

## Project files

[What's new](CHANGELOG.md) · [Documentation](docs/README.md) · [Building](docs/BUILDING.md) · [Contributing](CONTRIBUTING.md) · [Roadmap](docs/ROADMAP.md)

## Licence and credits

Unbound uses the [MIT licence](LICENSE). See [Credits](CREDITS.md) and [third-party licences](LICENSES) for DXVK, MinHook and other contributions.

This fan project is independent of Electronic Arts and DICE. You need your own copy of the game. The mod contains no game files.
