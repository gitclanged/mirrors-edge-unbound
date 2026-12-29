# Graphics presets

Choose **Options → UNBOUND → Presets and frame rate → Preset** from the main menu or while paused. You can also move right from **Highest** on **Video → Graphics Quality** in the main menu. Both pages read the same saved choice. While paused, the game's own quality control stays disabled.

**Unbound Frames** favours speed and **Unbound Ultra** favours detail. Both set texture quality and graphics quality to **Highest**, turn PhysX on, set Anti-Aliasing as shown below and override individual Unbound settings in several groups. New installations start at **Custom** with the normal defaults. The preset choice requires the Graphics part.

## Preview, save or cancel

* Live settings preview as you move through the choices. The description calls out pending restart changes. **Save Settings** commits the changes after the game accepts the profile. PhysX can trigger the game's own restart question. **Cancel** discards the edits.
* On UNBOUND, cycling from Custom through the presets and back to Custom restores the choices you had before the preview. Returning a saved preset to Custom clears the name and lets you adjust its values. Changing a linked row also clears the name. On Video, selecting a normal quality level changes that level and leaves other staged choices available to adjust.
* **Defaults** on UNBOUND resets the available mod rows in all groups and discards pending stock edits. **Defaults** on Video uses the game's detected settings and discards any pending mod preview. Each page asks before resetting. To restore both sets of defaults, use Defaults and Save on each page separately.
* Resolution, vertical sync, brightness, contrast, frame limit, scene size, frame counter, renderer, HDR and its luminance controls, input, prompts, LateInput, Anti-Lag and SkipIntro stay as the player set them. An environment override locks its setting. The arrows skip conflicting presets. If the game refuses a change, the menu restores its four controls before trying another choice.

## Upgrading a saved preset

The first launch updates new or changed links only while the saved preset still matches its other values. A new link receives the preset value where its key is missing or has its default. A changed link updates only from the old preset value. `[Menu] BeforePreset1` keeps the previous values. `PresetVersion` records the upgrade so later edits survive restarts. A protected `unbound.ini` stays as it is. Saving a preset on either page writes its version.

## Profile compatibility

The 1.0.1.0 game has five stock quality levels. The two script consumers of `GraphicsQuality` are the setup and apply paths of `TdUIScene_VideoSettingsPC`. Setup subtracts one from the level. Apply adds one to the selected index before calling `SetVideoSettingValue(2, level)`. The native path from 0x129E050 through 0xB33DC0 reaches a table lookup at 0xB328A0, using a 400-byte stride at 0x1FFA73C without an upper-bound check. Appending two strings to the shared data store would expose levels 6 and 7 to that code.

The extra choices exist only in the arrow handling and the displayed text. The actual button and its data store stay in the original range. Both presets use index 4, which maps to level 5. The mod stores only the name in `[Menu] Preset=frames` or `Preset=ultra` in unbound.ini. An old profile without that key keeps its normal quality name. Reopening either page checks the saved name against the actual game controls and the current linked settings. A mismatch shows Custom on UNBOUND and the ordinary quality on Video. Saving clears the stale name. Removing the mod leaves a stock game level. To recover your own earlier values, restore your saved copies of the profile and unbound.ini.

## Preset values

The table named `values` in [menu.cpp](../../src/ui/menu.cpp) is the single list of choices. Missing modules are skipped.

| Setting | Frames | Ultra |
| --- | --- | --- |
| Anti-aliasing | Off | 4× if offered, otherwise keep the player's setting |
| Edge smoothing, corner shading, contact shadows, shadow quality | Off | On |
| Character detail | Maximum | Maximum |
| Character lighting, character shadows | Off | On |
| Smooth arms, character models | On, Best | On, Best |
| Scenery distance | Original | Twice as far |
| Reflections | Original | Full |
| Window glass | Original | All buildings if available, otherwise Mirror |
| Floor reflections | Off | On |
| High precision, smooth animation | On | On |
| Pieces on the floor, broken glass stays | 1000, a few seconds | 8000, 5 minutes |
| Effects physics | 62 per second | Every frame |

Character shadows change sunlight. In shade the game draws its original shadow. Scenery distance defaults to Original. Both debris settings apply to broken objects. Litter blowing through the level is separate.

**All buildings** needs a `Graphics / CityMirrors` listener in addition to the ordinary glass listener, and a renderer exposing `IUbCity` in the version of `city_api.h` (`UbCityVersion`). Both listeners receive the GlassReflections value. There is no new city INI key. The menu checks the current device on opening and releases the interface immediately. A saved 3 without support behaves and displays as Mirror. The original 3 stays in the file until you change that setting.

## Why Ultra keeps two settings

Seconds 26 to 32 of the flight, 2560x1440, three flights each in turns, delay from two to six flights. The graphics card needs 1.78 of the 1.93 ms per picture there.

| Ultra | Average FPS | 1% low | 0.1% low | Mouse to finished picture |
|---|---:|---:|---:|---:|
| Anti-Lag 2 off | 521 | 411 | 367 | 6.7 ms |
| Anti-Lag 2 on (stays the default) | 519 | 386 | 341 | 5.5 ms |
| Effects physics every picture (Ultra) | 519 | 392 | 351 | |
| Effects physics 62 a second | 518 | 372 | 321 | |

Anti-Lag 2 costs 25 FPS of the 1% low and saves about 1.2 ms of delay. The delay comes first, and the player can switch it off in UNBOUND under Presets and frame rate. One flight with Anti-Lag 2 was disturbed (333 FPS on average) and is left out of the delay.

## Controls and saving

* The stock button's wrap flag normally allows the arrows at both ends. The menu refreshes them after linking and on preset selection. It checks `UIScreenObject.IsEnabled` before allowing quality input. The disabled stock control in pause stays disabled even after a live edit clears the name.
* The game's setter at 0x1273210 calls 0x1273020, then 0x1270480 to refresh the localized text even if the index did not change. Returning to Highest, clearing a preset and restoring defaults use that path.
* `FindStr` uses a case-insensitive comparison (0x12880E0 to 0x40A370). The game localizes Off and supplies the remaining labels from its list of supported modes. If 4× is absent, moving through Frames on the way to Ultra preserves the player's earlier choice for Ultra.
* Both pages keep the actual graphics controls in the original data store. The extra Preset row on UNBOUND writes those same four controls on its own scene. The game applies a confirmed PhysX restart before the profile callback, so the mod saves at that point.

## Measuring one setting at a time

Run [preset_costs.py](../../tools/preset_costs.py) from the repository root with Python. Use a new output directory (or that of a stopped run, whole rounds are kept), an isolated user directory saved at Highest with PhysX on, the matching DLL, the renderer being measured and a folder with the prepared city files. `--renderer`, `--city` and `--profile` have no default. Leave OBS closed. The script checks for a free screen and takes and returns a separate turn for each of three rounds. There is no need to take a turn in advance.

```powershell
python -B tools\preset_costs.py --dll build\dinput8.dll --renderer <path\to\d3d9.dll> --city <path\to\city_packs> --profile <path\to\user_dir> --out build\costs
```

Each round has a Frames control, four single-change launches for AA and the three restart settings, one launch with all buildings in the glass, and two flights with one live change at a time. The test reads the preset table directly. For settings already at maximum in Frames it compares against Original. It also checks both longer scenery distances and the live mirror. The script stops before the first launch if a setting stands twice in the plan. Contact shadows require corner shading, so with Frames as the control that row measures an inactive switch. The two view locations may also lack the relevant content.

* Each launch checks the copied DLL's SHA-256, modules, renderer and 2560×1440 target. It follows ChaseFlyby in Escape, then opens the full Prologue story checkpoint at SWAT_Response, waits for readiness and holds the view at `-28500 2220 7280 -2350 6350`.
* AA, the restart settings and `GlassReflections=3` use the whole flight interval from 11 to 20 seconds and 10.12 seconds on the roof. To keep the run short, the live groups split the same nine seconds into eight slots each. Each comparison uses matching flight times from the Frames control. The slots rotate by a third per repeat. The first 160 ms and final 80 ms of each slot are excluded. On the roof each live setting has 2.65 seconds after settling. These short intervals limit the precision of the 1% lows. Use a dedicated longer run for a borderline result.
* `GlassReflections=3` is set from the start because the city needs 0.2 to 0.7 seconds to load after every switch. `--city` is passed on as `UNBOUND_Graphics_CityFolder`. The folder needs a complete `escape.pack` and `edge.pack` in the version this checkout reads. Samples count only after the log line `GlassReflections: all buildings of <map>` for the level in question. If it is missing, or the mod falls back to the still picture, the run ends with an error.
* A run has 24 launches and takes about 21 minutes, in three turns of about 7 minutes. This is an estimate from the start and loading times of earlier test runs. A turn ends after 575 seconds at the latest, and the captures made so far stay in the output directory.
* `windows.csv` contains the individual paired samples. `costs.csv` gives three-run averages, the matching reference and the change in milliseconds. Average FPS is the reciprocal of mean frame time. The 1% low uses the slowest one percent of intervals. GPU and render-thread durations overlap. The harness records the CPU endpoint before Present. Positive differences cost time. Disabled or unavailable live choices are reported and omitted.
* The script stops on a bad hash, interrupted measurement, missing frames or insufficient remaining time. Raw logs stay in the output directory. The evaluation checks all captures first and writes both CSV files only if every one is complete. It removes older ones before it starts, so a failed evaluation leaves none. To recheck completed captures offline, use `--analyze --out build\costs` through the lab's quiet runner.


