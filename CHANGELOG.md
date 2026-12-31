# Changelog

## 0.95

Second test version. Run the new Setup over 0.9.0 to update, your settings stay.

* **All buildings** shows the sky and neighbouring buildings in more windows, including distant towers. Reflections soften with distance. **Sharp**, **Mirror** and **All buildings** bend reflections slightly from pane to pane. Existing city files rebuild in the background (about five minutes for all maps). Frame rates stay the same in the benchmark flight.
* Added [Steam Deck and Linux instructions](docs/LINUX.md) for Proton. Fixed a crash when calling a missing DirectInput export and waits that could get stuck after a system call failed. Proton is still untested.
* Swipe the DualSense touchpad to turn the camera, or turn on **Gyro look** to aim by turning the pad. Both work beside the right stick, and the touchpad clicks stay as they were. Tested with a simulated pad so far.
* Choose **Auto + true black** or **Off + true black** on the **HDR** row to remove the faint glow in black areas.
* Choose an installed [custom map](docs/OTHER_MODS.md#custom-maps) under **Interface** at the offline main menu.
* Setup can start the game through Steam and check which parts of Unbound loaded or were skipped.
* Show or hide **Splits** during a run. The panel keeps the original start time and earlier checkpoints.
* Choose **FSR 4** beside FSR 3.1 under **Smoothing method** on supported cards. Setup installs it with Graphics. It costs far more than FSR 3.1: 274 against 654 FPS at 67% scene size in the Escape flight on a Radeon RX 7900 XTX. [Details](docs/FSR.md#fsr-4)
* Use the paddles and Fn buttons of a DualSense Edge. Not tried on a real pad yet.
* Experimental, off by default: gyro, back buttons and Share of the [GameSir G7 Pro](docs/CONTROLLER.md#gamesir-g7-pro). Not tried on a real pad yet.
* With **Controller feel → Full** every gun fires where the trigger of the DualSense clicks, and the sniper rifle has the heaviest pull.
* Ground fog drifts as long as at 62 frames per second.
* In **Every frame** mode, side jumps with an early strafe keep their full speed at high frame rates, and the jump window after a weapon switch is as long as at 62 Hz.
* The log records where long frames spent time, including waits for work on the renderer's threads.
* Assign a [developer console key](docs/QUICK_KEYS.md#developer-console) for offline story play. It starts unassigned.

## 0.9.0

First public release, for testing. 1.0 follows when the reported problems are solved.

* Run one game step per rendered frame without a built-in frame rate limit. Movement uses the original 62 steps per second as its reference.
* Choose **Speedrun → Game engine → Original (62 Hz)** for the original movement timing with an independent frame rate.
* Use the modified DXVK Vulkan renderer, spread particle collisions across cores and skip the wait after death when textures are ready.
* Adjust window and floor reflections, corner shading, shadows, character detail, HDR and field of view.
* Set how long broken pieces stay on the floor and smooth their motion between physics steps.
* Scale the interface, follow your last device for button prompts and use raw mouse input. Analog keyboards can share the game with a controller.
* Open **Options → UNBOUND** from the main menu or while paused. Switch groups on the first row to find the available settings.
* Choose **Unbound Frames** or **Unbound Ultra** under **Presets and frame rate → Preset**. Both [presets](docs/PRESETS.md) also follow **Highest** on **Video → Graphics Quality**. Game Settings is unchanged.
* Use `unbound.ini` in any game folder with UTF-8, UTF-16 or Windows ANSI text and a decimal point or comma.
* Choose from [six parts](docs/PARTS.md) in Setup. Setup backs up replaced files and lets you update, repair or uninstall.
* Find [113 settings](docs/SETTINGS.md) across 13 groups with all parts installed.
* DualSense without Steam Input or other programs, wireless as well as by cable: real haptics, triggers, touchpad, light and radio voices from the speaker. Radio voices have their own volume and can play on the pad only (**Radio on controller → Controller only**), muted in the main sound only while the pad really plays them. Connect as many controllers as you like, the one you touched last plays.
* Save spots and slow down play in offline story chapters. [Practice](docs/PRACTICE.md) can also show speed, pressed keys and move timing.
* Freeze offline story play and save a picture without overlays in [Photo mode](docs/PHOTO.md).
* Choose PlayStation prompts, adjust stick response, fine-tune mouse speed and assign [quick keys](docs/QUICK_KEYS.md).
* Hear the game in [3D](docs/SOUND.md) through Windows spatial sound such as Dolby Atmos, headphones or your speaker layout, with twice as many voices.
* Walk and run by key depth on Wooting keyboards without a gamepad profile.
* Compare every checkpoint with your best run in trials, chapters and the full game. [Splits](docs/SPLITS.md) count without loading times and can drive LiveSplit.
* Turn and aim without a late response once a minute. The [search for unused objects](docs/CLEANUP.md) waits for a pause, a restart or the next level while memory allows.
* Resize subtitles and the centre dot, add a subtitle background or sharpen HUD details.
* Smooth edges and gain frame rate with [FSR 3.1](docs/FSR.md), or use supersampling to draw the scene at higher resolution. Adjust bloom and camera movement.
* Go straight to offline races, open all courses offline or shorten the trial countdown. The chapter race clock corrects rounding in Every frame mode.
* Keep [save backups](docs/SAVES.md) and optionally load a [companion DLL](docs/OTHER_MODS.md).

