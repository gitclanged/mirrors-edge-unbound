# UNBOUND in Options

Open **Options → UNBOUND** from the main menu or while paused. Move left or right on **Group** to switch groups. Use the arrows, keyboard or controller to change a value. The last group stays selected until you quit the game. Missing parts and unavailable controls disappear, along with any empty groups. With all parts installed there are up to 119 settings across 13 groups. The added text is in English.

| Group | What to look for |
| --- | --- |
| Presets and frame rate | Preset, frame rate limit, minimum frame rate, scene size, supersampling, renderer, AMD Anti-Lag 2, borderless full screen |
| Graphics | Edge smoothing, colour precision, HDR, shadows, character detail and lighting, texture bias |
| World | Scenery distance, shading, contact shadows, reflections, window glass, floor reflections |
| Camera | Field of view, cutscenes, screen shape, motion blur, depth of field, bloom, speed lines, camera motion, arms and animation |
| Glass and debris | How long pieces stay, count, fade, glass filtering and shine, effects physics and smoothing |
| Input | Button prompts including PlayStation, raw mouse, smoothing, even mouse speed, mouse speed, late input, analog keyboards |
| Controller | Controller feel, touchpad clicks, touchpad look, gyro look, L4, R4, L5, R5, radio on controller, radio volume, stick settings |
| Interface | HUD scale, Sharp HUD, subtitle size and box, centre dot, frame counter and its details, intro videos, save backups, race connection |
| Sound | 3D sound |
| Practice | Practice tools, speedometer, pressed keys, move timing |
| Speedrun | Game engine timing, exact chapter clock, trick timing, trial countdown, open all races, quick restart |
| Advanced: system | Frame pacing, thread priority and cores, memory, device checks, overlay, held keys, controller search, loading |
| Advanced: engine | Math, scripts, visibility, light captures, textures, hidden poses, parallel effects and cloth, bundled PhysX |

**Preset** is also available on **Video → Graphics Quality** after **Highest**. A preset sets the game's Anti-Aliasing, texture quality, graphics quality and PhysX as well as individual Unbound options across several groups. See [Presets](PRESETS.md) for the exact values and how to change back. The standard Video page keeps its original rows and restrictions while paused. Game Settings is unchanged.

## Saving and reverting

* A live setting previews immediately. A restart setting says so in the description. **Save Settings** saves changes from all groups on this page to `unbound.ini` beside the DLL once the game accepts the profile. If the game cannot write the profile, you can retry. A failed INI write restores that setting's preview and logs the key.
* **Defaults** asks for confirmation and stages the defaults for all available UNBOUND rows, including the groups out of view. It discards pending preset changes to the game's controls and leaves the saved game settings alone. Video's own Defaults still uses the game's detected values.
* **Cancel** and Back use the game's discard question. Discarding or leaving the scene without saving restores the live values. A change of PhysX can prompt the game to restart.
* Each opening reads the file again. Values outside the offered list show as **Custom** and survive unrelated edits. This includes hand-written frame limits, USB vendor lists and counter titles. The frame limit list also offers the monitor refresh rate. `ButtonPrompts=stock` displays **Game default**. A setting supplied through an environment variable is locked.
* **Controller** checks `XInput.HasExtras` when the page opens. Only a supported active pad gets the four [extra button rows](../CONTROLLER.md#extra-buttons). Share stays in the file. The new controls have yet to be tried in the game or on a real pad.
* **Fill the screen** appears when the camera module makes it available for the display shape or the setting is already on. **Renderer** requires the Vulkan DLL. **Window glass** offers **All buildings** with a compatible renderer and the city module. Its description shows preparation progress and errors. Preview can prepare the current level, saving permits all maps, and leaving this choice stops preparation. Until the city is ready you see Mirror.

**Camera → Photo mode** assigns a shortcut in offline story play. Existing bindings, practice keys and quick keys have priority. The [photo guide](../PHOTO.md) lists the controls and output folder.

**Mouse speed** shows an estimate in centimetres per full turn after the game has read the mouse sensitivity in a level. Set `[Input] MouseDPI` to your mouse's counts per inch and restart. The default of zero hides the estimate. **Even mouse speed**, the multiplier, **Camera motion** and **Exact chapter clock** use the original behaviour in Original 62.

**Supersampling** requires SceneScale. A fixed **Scene size** below 100% takes priority. The presets leave supersampling and the personal controls above alone. See [Supersampling](SUPERSAMPLING.md), [Sharp HUD and prompts](SHARP_HUD.md), [Save backups](../SAVES.md) and [Offline races](../OFFLINE_TRIALS.md).

Set `[Menu] Page=0` and restart to omit both the entry and the Video presets. The default is `1`. Old `VideoPage` and `GamePage` switches are ignored. The installation, module switches under `[Modules]`, paths, diagnostic options and arbitrary free text are managed outside the page. See [unbound.ini](../../unbound.ini) for the shipped keys and defaults.

## Adding a setting

For a setting in an existing module, add one line to `settings[]` in [menu.cpp](../../src/ui/menu.cpp). Rows in a group follow table order. For example, this is the raw mouse row.

```cpp
{Unbound, "Input", "RawMouse", L"Raw mouse", "1", toggle, L"Reads every mouse movement directly.", Restart, Input, "Mouse"},
```

The fields are scope, INI section, key, caption, default string, choices, description, mode, group and registered module name. Use the exact default spelling in the choice list. Keep the section, key and module as literals so the offline checks can read them.

* Use `Unbound` for an ordinary setting. `Video` marks settings linked to both preset selectors. All rows appear on UNBOUND only. A new preset link also needs both targets in `values[]` and a decision about upgrading old presets in [preset_upgrade.h](../../src/ui/preset_upgrade.h).
* The groups in order are `Performance`, `Graphics`, `World`, `Camera`, `Glass`, `Input`, `Controller`, `Interface`, `Audio`, `Practice`, `Speedrun`, `System` and `Engine`. Keep captions short. The largest group currently uses 15 controls including Group. Check the 720p layout when making it larger.
* Use `toggle`, an existing `Choice` array or a new array of INI strings and wide display labels. For stepped arrows, `lightStrength.items` spans 0–200% in steps of 10% and stores a multiplier. `softness.items` spans 0–3 in steps of 0.25. To define a different scale use `constexpr Range<end, step, format, start> name`. The default format stores a decimal in hundredths. `Format::Percent` stores whole percentages and `Format::Multiplier` always keeps two decimal places.
* Use `Restart` for a value the module reads at startup. Use `Live` for a reversible change. In the owning module's engine-ready callback register `ub::RegisterMenuSetting("Section", "Key", Apply)`. The game thread calls `void Apply(const char* value)` with the new value and again with the old value on discard. Do not retain the pointer or write the file in the callback. A missing listener hides a live row.
* `Monitor` adds a refresh-rate choice to a live setting. `Prompts` handles the legacy input default. For other device-dependent choices see `Edit::Begin` and `CityAvailable`. Check support once per opening and keep the fallback in sync with the module. `Present` filters whole rows by installed module, configuration and prerequisites.
* A new module needs registration in `src/core/order.h` and file ownership in `parts.txt`. Run the menu and preset upgrade tests and `tools/check.py` after building. They cover part combinations, group order, choice cycling, layout, persistence and the mapping from rows to listeners.

## Inside the game

The Options entry and its description are copies of existing engine widgets. The original click dispatcher opens a separate instance of the game's VideoSettingsPC scene for UNBOUND. Only that instance hides the stock controls and uses the UNBOUND title. The hidden controls retain their data bindings for the game's preset checks, profile handling and PhysX question. No game package is edited.

The menu checks the script fields and functions, the four native arrow entry points, and the shape and ownership of the original widgets. It creates fresh option buttons from the vertical sync widget, clears the profile binding and assigns fresh widget IDs. The buttons retain the game's focus, sounds, click handling and repeat delay. Switching groups reuses this pool. Each button docks directly to the panel so a resolution change does not have to resolve a chain of rows.

The scene holds the widgets. The menu checks the Unreal object slot, instance name and class before reusing a scene, releases the copied rows on deactivation and rolls back abandoned previews. Its post-tick callback is attached only while one of the two settings pages is open.

In `unbound.log`, look for `Menu: ready`, `UNBOUND entry`, `opening`, the preset and group, then `preview`, `saved` or `reverted` and `closed`. The row count includes Group. `keeping stock` indicates a failed compatibility check. Set `[Menu] Dump=1` for a widget tree on opening.

## Detailed counter

Enable **Frame counter** and **Detailed counter** in Interface. The live switch is `[Overlay] FrameRate`. Detail, position and title take effect on restart. The normal defaults are `FrameRate=0`, `Detail=0`, `Position=right` and an empty title. Set `Position=center` for the middle of the upper edge. Use `Title=<text>` in the file for a custom heading.

FPS and frame time average a quarter of a second. The 1% low covers two seconds. The 0.1% low and slowest frame cover ten seconds. Game steps count engine ticks and show the multiple of 62. Pieces counts flying and resting debris. The first second of a level is excluded. Input delay needs a separate test run.

### Recording a scripted flight

Set `UNBOUND_Harness_CounterLog=C:\lab\flight.csv` for the flight without video capture. The mod and standalone panel log real seconds, level seconds, cumulative steps and pieces on every Present. Set `UNBOUND_Overlay_FrameRate=0` to measure without drawing anything. Both Detail settings support logging. The writer flushes in the background.

Unset CounterLog for the video take. Use [cards](../../tools/cards/README.md) to render the measured flight as a separate MP4 with a disclosure. For a live detail panel, `[Overlay] Note=<text>` in the file adds a line below the graph after a restart.
