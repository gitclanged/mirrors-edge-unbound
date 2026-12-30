# Choosing parts

On a new installation, press **Install** for all six parts. To choose a subset, open **What to install**, tick the parts you want, press **Use selection**, then **Install**. **Everything (recommended)** ticks all six. You can reach the controls with Tab, change a checkbox with Space and cancel the dialog with Escape.

Run Setup again and press **Update** to change parts. An update without a new selection keeps your choices. **Repair** keeps the installed selection and finishes an interrupted change. Close the game before doing either.

## Where to find your settings

Open **Options → UNBOUND** from the main menu or while paused. Use **Group** on the first row to switch between the available [settings](SETTINGS.md). A group can contain settings from several parts. For example, **Glass and debris** includes **Broken glass stays** from Glass, **Glass filtering** from Graphics and **Effects physics** from Frame rate.

With Graphics installed, choose **Presets and frame rate → Preset**. The two [presets](PRESETS.md) also appear after **Highest** on **Video → Graphics Quality**. Game Settings stays unchanged.

## What you get

| Part and INI key | Included | If you leave it out |
|---|---|---|
| Frame rate (`FrameRate`) | Frame timing, movement and physics fixes, the optional frame limit, engine timing, animation smoothing, camera motion, the chapter race clock, late input and effects timing. | The game controls its own frame rate and simulation. Unbound's timing and Anti-Lag input controls disappear. |
| Performance (`Performance`) | Memory, loading and restart changes, rendering and visibility optimizations, shorter waits, scene resolution scaling and supersampling. | The original memory, loading and drawing paths remain. There is no minimum frame rate target or scene scaling. |
| Graphics (`Graphics`) | Picture effects, bloom, edge smoothing, lighting, shadows, character and scenery detail, window and floor reflections, field of view and video presets. | No graphics presets or All buildings preparation tool. Broken pieces still work with Glass. |
| Glass (`Glass`) | Longer-lived broken pieces, limits on their number and settings for how long they rest. Moving objects and wind can wake them. | The game handles debris. The counter cannot report piece counts. Window reflections still work with Graphics. |
| Interface (`Interface`) | Keyboard, Xbox and PlayStation prompts, mouse controls, quick keys, HUD scaling, Sharp HUD, subtitles, centre dot, sharper fonts, the frame counter, practice tools, photo mode, save backups, offline races, trial countdown, intro skipping and close handling. | Those options disappear. The settings for the remaining parts stay in the game's menus. |
| Sound (`Sound`) | [3D sound](SOUND.md) follows Windows spatial sound, headphone or headset output and the speaker layout. | The game uses its own OpenAL driver. |

## Shared work

There is one `dinput8.dll`. It reads the selection once at startup. An omitted part has no registered modules, hooks, patches or settings rows. The core still forwards DirectInput, checks the executable, runs the module callbacks, logs crashes, protects world changes and supplies the settings menu. It hides empty groups. If you leave out all six parts, the core stays installed and the UNBOUND entry disappears. To remove it, uninstall.

| Module | Enabled when you choose at least one of these parts |
|---|---|
| Renderer and particle reset | Frame rate, Performance, Graphics, Interface |
| Controller polling, stick settings and mouse turning | Frame rate, Interface |
| Clock for moving effects (`Glide`) | Frame rate, Glass |
| Particle collision workers (`EffectsCores`) | Frame rate, Performance, Glass |

Glass alone keeps the clock and the shared PhysX collision code. The original game controls when physics runs. On supported PhysX builds the workers can divide large collision jobs across available cores. Another mod may already do this. Keeping pieces longer can add work. The offline tests check the division and order of collision tests, not the time a particular machine takes.

Only Graphics needs `city.exe`. All buildings uses it on demand. Setup includes `unbound\d3d9.dll` whenever the renderer is available, even if you currently use native Direct3D 9. Glass alone and the core alone need neither file.

Only Sound needs `unbound\OpenAL32.dll` and `unbound\sound.conf`. Leave the original `OpenAL32.dll` and `wrap_oal.dll` directly in Binaries alone.

The core can also [load a trusted companion DLL](OTHER_MODS.md) at startup. The filename is empty by default.

## Manual selection

Edit `Binaries\unbound.ini` with the game closed. Set each part to 1 to include it or 0 to omit it. This example keeps Frame rate and Graphics.

```ini
[Parts]
FrameRate=1
Performance=0
Graphics=1
Glass=0
Interface=0
Sound=0
```

A missing file or section enables all parts. A missing key enables that part. The first lines of `unbound.log` show the version and the selection. Individual switches under `[Modules]` still work for the selected modules. Your other values stay in the INI for later. Presets only change settings that exist in your selection.

Editing the INI does not move files. Run Setup's **Update** after a manual edit to add or remove companion files. For a manual ZIP installation see [Installation and removal](INSTALL.md).

## For modders

`src/core/parts.h` defines the keys and the bits used in the installer records. `src/core/order.h` lists the modules and their hosts. In `parts.txt`, Rate means Frame rate and Speed means Performance.

In a development build, `UNBOUND_Parts_Graphics=0` has the same effect as `Graphics=0` under `[Parts]`. The other five keys work the same way. A release build ignores `UNBOUND_` overrides and the `[Harness]` section. Its counter still works on screen. Test recordings, startup probes, captures and relay commands are unavailable.
