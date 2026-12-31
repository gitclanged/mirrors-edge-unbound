# Troubleshooting

## Supported game version and tested hardware

- **Only the Steam version `1.0.1.0` of `MirrorsEdge.exe` is supported** (`31,946,072` bytes, SHA-256 `a0f653b63b299d5d3899b8b4fa6e4d47eeb390bf26b1f020710482eabfe297f0`). [Setup](INSTALL.md) checks the full checksum before installation or repair. For manual installation, verify the checksum yourself. The proxy checks the loaded executable’s header and selected instructions. A modified copy can still pass those checks.
- **Tested on one PC:** AMD Ryzen 9 7950X3D, AMD Radeon RX 7900 XTX, Windows 11, `2560×1440`.

## Log file (`Binaries\unbound.log`)

At startup the proxy replaces `Binaries\unbound.log` if it can write there. An unsupported `MirrorsEdge.exe` gets a diagnostic in that file. If an unrelated program loads the proxy, it leaves the log alone.

- `module <name>: on` / `off in settings` / `NOT INSTALLED` shows which modules started.
- `SKIP <what>: ...` means expected original bytes did not match (for example because another mod patched the same instructions); that patch is skipped without modifying memory.
- `renderer: DXVK (...)` or `renderer: native D3D9` shows which Direct3D 9 backend is active.
- `engine ready` means Unbound finished its startup work at the beginning of the first engine tick.

Save a copy of `unbound.log` before launching the game again if you want to inspect or report a run.

## Crash log

Unreal Engine 3 normally catches its own exceptions and closes silently without an error box. The `CrashLog` module (`src/core/crash.cpp`) records fatal exceptions (`ACCESS_VIOLATION`, `STACK_OVERFLOW`, `ILLEGAL_INSTRUCTION`, `INT_DIVIDE_BY_ZERO`, `0xC0000409`, `0xC0000374`) directly to `Binaries\unbound.log`:

- Look for lines starting with `ERROR`, followed by the CPU registers and `called from:` return addresses on the stack.
- Even after background logging starts, `ERROR` lines and the second following them wait briefly for the log writer. The last lines may be missing after a crash.

## Missing page, group or setting

Open **Options → UNBOUND** from the main menu or while paused. Use **Group** on the first row. Video only adds presets after **Highest** on **Graphics Quality**. Game Settings is unchanged.

- If UNBOUND is missing, check that `Page=1` under `[Menu]` and that `[Modules]` has no `Menu=0`. Restart the game. Look for `Menu: ready` and `UNBOUND entry` in the log.
- Empty groups and unavailable rows disappear. Check your [installed parts](PARTS.md). You need Graphics for **Presets and frame rate → Preset** and the Vulkan DLL for **Renderer**.
- If saving fails, look for `profile write failed` or `Menu: write failed` in the log. Check that you can write your profile and `Binaries\unbound.ini` before trying again.
- If you see **Custom**, check the value in the file. You can keep it while changing other settings. See [all settings](SETTINGS.md).

## Frame drops with Steam's window open

Steam keeps drawing its library window behind the game. On the test PC that cut the 1% low from about 570 to 270 FPS, the average by 6%.
**Minimize Steam's window before you play.** In Steam you can also turn on **Settings → Library → Low Performance Mode**. We haven't measured that one.

## Switching single settings or modules off

You can isolate any issue in `Binaries\unbound.ini` without uninstalling the mod. Delete a line to restore its default, or set `0` to turn individual parts off:

| Setting in `unbound.ini` | Applies | What it turns off |
|---|---|---|
| `[Rate] StockWindows=0` | Restart | 62 Hz timing windows at high frame rates for side jumps, wall boosts, rolls after a light trigger brush, airborne animation exits and repeated use ([SPEEDRUN.md](SPEEDRUN.md)). `[Modules] StockWindows=0` skips the module completely. |
| `[Rate] EngineRate=0` | Live in **UNBOUND → Speedrun → Game engine → Every frame** | Optional 62 steps per second mode (`0` is already the default; [SPEEDRUN.md](SPEEDRUN.md)). `[Modules] Engine62=0` removes the mode and its menu row on restart. |
| `[Render] FreeStuckPace=0` | Restart | Hidden 2×2 window used to free a screen stuck near 100 pictures a second ([dev/SLOW_FRAMES.md](dev/SLOW_FRAMES.md)). The `pace: stuck for` log line stays unless `[Modules] Pace=0` is set. |
| `[Render] NeverWaitForOverlay=0` | Restart | Skipping Steam's overlay 10 ms wait while the overlay is closed ([dev/SLOW_FRAMES.md](dev/SLOW_FRAMES.md)). `[Modules] OverlayWait=0` skips the module completely. |
| `[Physics] KeepNewPieces=0` | Restart | Keeping new shards and sparks over a skipped physics step ([dev/DEBRIS.md](dev/DEBRIS.md)). |
| `[Physics] BurstsOnce=0` | Restart | Firing each burst of an effect once above 62 FPS ([dev/DEBRIS.md](dev/DEBRIS.md)). |
| `[Physics] ReserveFrameCores=0` | Restart | Leaving up to four logical processors for the frame and graphics driver when `EffectsCores=0` ([dev/FRAME_COMMANDS.md](dev/FRAME_COMMANDS.md)); restores the two-processor reserve. |
| `[Physics] EffectsOffGameThread=0` | Restart | Running glass, particles and cloth beside the game thread. |
| `[Core] FastHeap=0` | Restart | Per-thread memory manager; falls back to the game's single-lock allocator. |
| `[Core] QuickRestart=0` | Restart | Skipping the 1-second wait after death once texture reads finish. |

To turn off an entire module at startup, add `<Name>=0` under `[Modules]` in `unbound.ini` using the module name printed in `unbound.log`:

- `[Modules] Renderer=0` disables DXVK loading, borderless fullscreen, AMD Anti-Lag 2 and immediate Vertical Sync device resets together.
- Set `Page=0` under `[Menu]` and restart to hide UNBOUND and the two Video presets. `[Modules] Menu=0` disables the whole menu module.
- `[Modules] HUDScale=0` or `[Modules] SharpFonts=0` disables UI scaling or high-resolution font page selection.
- `[Modules] Mouse=0` also disables `MouseTurn`; `[Modules] Input=0` also disables `XInput`.
- `[Modules] MoveTiming=0` disables the elapsed-time fixes for move timers, speed history, air barge, folded grabs, walking taps, ladders and the last rollable sweep ([dev/MOVES_AUDIT.md](dev/MOVES_AUDIT.md)).
- `[Modules] GraphicsEffects=0` disables the shared D3D9 post-effect hooks along with `CharacterModels`, `CharacterShadows`, `FloorReflections`, `GlassReflections`, `LiveMirrors` and `CityMirrors`.

To verify or restore installed files, run `UnboundSetup.exe` and choose **Repair** or **Uninstall** ([INSTALL.md](INSTALL.md)).

## Native Direct3D 9 instead of Vulkan

By default Unbound loads its patched DXVK renderer (`Binaries\unbound\d3d9.dll`) for Vulkan rendering. To switch to Windows and your graphics driver's native Direct3D 9:

- Choose **Options → UNBOUND → Presets and frame rate → Renderer → Direct3D 9**, then **Save Settings** and restart.
- Or open `unbound.ini`, set `[Render] Backend=native` (or `Backend=on12` for Windows D3D9On12) and restart.

If DXVK fails to start, Unbound logs the error and falls back to `native` automatically. Under `native`:

- HDR output, borderless flip fullscreen, AMD Anti-Lag 2 and **World → Window glass → All buildings** (`GlassReflections=3`, falls back to `Mirror`) are unavailable.
- **World → Corner shading** (`AmbientOcclusion=1`) together with in-game Anti-Aliasing (`2x`–`8x`) requires a Radeon card (`RESZ` depth resolve); without Anti-Aliasing it works on any card via `INTZ`.
- Full-screen Vertical Sync can be ignored by the driver on some systems.
- 32-bit process address-space usage is higher than under Vulkan because `D3DPOOL_MANAGED` textures keep a copy in process memory ([dev/GRAPHICS.md](dev/GRAPHICS.md)).

On the first launch with Vulkan after installing or updating graphics drivers, shader compilation can cause brief hitches; pipeline combinations are cached beside the DXVK shader cache (`.dxvk.bin.pipelines`) for later starts.

## Other mods

- **Framerate Independence (`dinput8.dll`, `framerate-mod.ini`):** Unbound replaces it. `UnboundSetup.exe` moves an existing foreign `dinput8.dll` and `framerate-mod.ini` into `Binaries\unbound_backup\` and restores them on uninstall. Do not load two framerate mods at once.
- **UnhobbleX (`Binaries\PhysXLoader.dll`):** Unbound spreads PhysX 2.8.0 particle collisions across cores itself (`[Physics] EffectsCores`). If `UnhobbleX` is already installed, the installer leaves it untouched and Unbound's `EffectsCores` module steps aside automatically.
- **NVIDIA PhysX System Software:** `[Physics] OwnPhysX=1` (default) loads the PhysX runtime shipped in `Binaries\PhysXLocal` so newer or older system-wide PhysX installations do not conflict.
- **Package or script mods:** Unbound never modifies `.upk`, `.me1`, `.u` or player `.ini` files on disk. If a mod alters the options scenes (`TdUI*.upk`) in an incompatible way, `Menu` logs `keeping stock menu` or `keeping stock settings` and leaves the options page as the mod made it; use `unbound.ini` directly in that case.

## Overlays and recording software

- **Steam overlay 10 ms stalls:** When Steam's overlay is closed and its helper process has not sent a new frame for over 120 ms, `gameoverlayrenderer.dll` normally waits up to 10 ms inside every `Present` call. `[Render] NeverWaitForOverlay=1` (default) polls without waiting while the overlay is closed. If a future Steam update changes the overlay binary, `unbound.log` logs a skip and leaves it untouched; set `[Render] NeverWaitForOverlay=0` if you suspect an overlay conflict.
- **OBS and capture tools:** Running OBS as Administrator raises its GPU scheduling priority above the game and can cut 1% lows severely (measured 232 FPS with OBS as Administrator vs 363 FPS without Administrator, vs 440–460 FPS closed). Even with OBS open and idle, periodic 60/120 Hz GPU load spikes lower 1% lows by 8–10%. Run OBS without Administrator rights, and close capture software when benchmarking.
- **Third-party overlays (RTSS, Discord, driver overlays):** Unbound loads DXVK from `Binaries\unbound\d3d9.dll` rather than placing `d3d9.dll` in `Binaries\`, avoiding `d3d9.dll` proxy collisions. If a third-party hook causes crashes or stalls, test with that overlay disabled.

## Stuck near 100 pictures a second

On variable-refresh (FreeSync / VRR) monitors with Vulkan borderless fullscreen, starting the game or returning focus (`Alt+Tab`) right as a slow frame finishes can leave the monitor refresh stuck at its ~10.1–10.2 ms floor (~98–100 FPS) with ~30 ms display latency even though the GPU needs under 2 ms ([dev/SLOW_FRAMES.md](dev/SLOW_FRAMES.md)).

- `[Render] FreeStuckPace=1` (default) detects this state (`pace: stuck for ...` in `unbound.log`) and briefly places an invisible 2×2 window over the game for 0.5 s (up to 5 tries) so Windows leaves direct flip long enough for the display refresh to ramp back up, without taking focus or dropping held keys.
- If the screen stays stuck after all automatic tries, press `Alt+Tab` out for half a second and return to the game.
- Set `[Render] FreeStuckPace=0` if you want to disable the hidden recovery window while keeping the `pace: stuck for` diagnostic log line.

## Window glass "All buildings" preparation issues

**Options → UNBOUND → World → Window glass → All buildings** (`[Graphics] GlassReflections=3`) runs `Binaries\city.exe` in the background to build ray-tracing packs from your local cooked maps into `%LOCALAPPDATA%\Unbound\city` ([GRAPHICS.md](GRAPHICS.md)). It uses up to eight processors the game does not use. If the game uses all of them, it works on a single one, which takes longer but keeps the frame rate:

- Requires `Backend=dxvk` with Unbound's bundled `unbound\d3d9.dll` and `Binaries\city.exe`.
- Needs at least **2 GiB** of free disk space to start each map (about **4.5 GB** kept across all 34 maps with NTFS compression, up to **11 GB** while packing or without compression).
- Check the **Window glass** description under **UNBOUND → World** for live map progress or error messages, and check both `Binaries\unbound.log` and `%LOCALAPPDATA%\Unbound\city\prepare.log`. If antivirus software removed `Binaries\city.exe`, run `UnboundSetup.exe` and select **Repair**.

## How to report a problem

When opening an issue on GitHub, include:

1. `Binaries\unbound.log` from the run where the problem occurred (copy it before starting the game again).
2. `Binaries\unbound.ini` (and `%LOCALAPPDATA%\Unbound\city\prepare.log` if the issue involves **All buildings**).
3. Your CPU, GPU, graphics driver version, Windows version, resolution, refresh rate (and whether VRR / HDR is enabled).
4. Active renderer (`Vulkan` or `Direct3D 9`) and any other installed mods, overlays or recording programs.
5. The chapter or time trial, checkpoint, and steps to reproduce the issue.
