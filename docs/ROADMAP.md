# Roadmap

These plans have no release dates.

## Available in 1.0.0

Open **Options → UNBOUND** from the main menu or while paused. Use **Group** on the first row to find the [settings](SETTINGS.md) for your installed parts. Empty groups disappear.

Choose **Presets and frame rate → Preset** for **Unbound Frames** or **Unbound Ultra**. These [presets](PRESETS.md) also appear after **Highest** on **Video → Graphics Quality**. They set four existing Video controls where available. These are **Texture Detail**, **Graphics Quality**, **Anti-Aliasing** and **PhysX**. Game Settings stays unchanged. The page runs in memory and leaves your game packages alone.

Under **Camera** you can already adjust **Field of view**, **Cutscene view**, **Fill the screen**, **Motion blur**, **Depth of field** and **Speed lines**.

## Planned features

| Feature | What it does | Notes |
|---|---|---|
| Bloom slider | Scales bloom intensity from `0` to `200%` (`100%` = original) where `picture_effects.cpp` handles depth of field | Must preserve every post-process volume's look at `100%` |
| Offline time trials | Opens Time Trials and Speedruns directly without the online sign-in prompt | Optional so players using replacement servers can keep online functionality |
| Save protection | Backs up changed save files automatically, keeping the last ten copies | Never writes into a save file without confirmation |
| Exact chapter clock | Keeps the speedrun timer exact across all frame rates | `EngineRate=62` keeps the original clock |
| Compatibility with other mods | Tested alongside major community mods; installer recognizes additional foreign DLLs | Needs runtime conflict checks where other mods patch `MirrorsEdge.exe` |
| Camera motion strength | Scales camera sway and head shake (`100%` = original) for comfort | Weapon aim follows the camera |
| Updated audio backend | Modern OpenAL library, higher voice count and optional headphone 3D audio | Ships any LGPL audio library as a separate replaceable DLL |
| Uniform mouse speed | Consistent mouse turn speed at every pitch angle with finer sensitivity steps | Off by default and off when `EngineRate=62` |
| Practice range | Save and reload a position instantly, with speedometer, key display and move timing | Automatically disabled in timed runs and online; never writes to the player profile |
| Supersampling | Renders the 3D scene at `1.25×`, `1.5×` or `2×` resolution and downscales | Up to 4× pixel load; all depth-reading passes must stay aligned |
| High-resolution HUD icons | Redrawn high-resolution HUD icons and reticles above 1080p | Original Unbound artwork only; no game assets shipped |
| PlayStation button prompts | High-resolution PlayStation button glyphs as a choice under **Input → Button prompts** | Includes manual selection because Steam Input often reports PlayStation pads as Xbox controllers |

## Later ideas

- Controller deadzone and response-curve settings
- Quick keys and extra mouse buttons
- Photo mode
- Separate voice language and text language
- True black level option
- Reduced distant wall flicker
- Subtitle size and optional centre dot
- First-launch verification check in the installer
- Higher texture-streaming memory pool
- Shorter start screen and time-trial countdown
- Steam Deck and Linux verification
- Unlock all time trials option
- Developer console access
- In-game list of installed custom maps
- Verification of other store executables (such as the GOG release, currently unsupported)
