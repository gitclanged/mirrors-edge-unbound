# Changelog

## 1.0.0

First public release.

* Run one game step per rendered frame without a built-in frame rate limit. Movement uses the original 62 steps per second as its reference.
* Choose **Speedrun → Game engine → Original (62 Hz)** for the original movement timing with an independent frame rate.
* Use the modified DXVK Vulkan renderer, spread particle collisions across cores and skip the wait after death when textures are ready.
* Adjust window and floor reflections, corner shading, shadows, character detail, HDR and field of view.
* Set how long broken pieces stay on the floor and smooth their motion between physics steps.
* Scale the interface, follow your last device for button prompts and use raw mouse input. Analog keyboards can share the game with a controller.
* Open **Options → UNBOUND** from the main menu or while paused. Switch groups on the first row to find [82 settings](docs/SETTINGS.md).
* Choose **Unbound Frames** or **Unbound Ultra** under **Presets and frame rate → Preset**. Both [presets](docs/PRESETS.md) also follow **Highest** on **Video → Graphics Quality**. Game Settings is unchanged.
* Use `unbound.ini` in any game folder with UTF-8, UTF-16 or Windows ANSI text and a decimal point or comma.
* Choose from [five parts](docs/PARTS.md) in Setup. Setup backs up replaced files and lets you update, repair or uninstall.
