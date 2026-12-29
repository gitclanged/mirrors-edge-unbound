# Documentation

Mirror's Edge Unbound supports only the Steam PC release (`MirrorsEdge.exe` 1.0.1.0) and was tested on one PC (Ryzen 9 7950X3D, Radeon RX 7900 XTX, Windows 11, 2560×1440).

Open **Options → UNBOUND** from the main menu or while paused. Use **Group** on the first row. Choose **Presets and frame rate → Preset** for **Unbound Frames** or **Unbound Ultra** with Graphics installed. Both also follow **Highest** on **Video → Graphics Quality**. Game Settings stays unchanged.

## Player and build guides

- [INSTALL.md](INSTALL.md) · Installing, updating, repairing and uninstalling with `UnboundSetup.exe`, backups and command-line options.
- [PARTS.md](PARTS.md) · Optional parts of the mod that can be included or left out in the installer.
- [SETTINGS.md](SETTINGS.md) · All 82 settings in menu order, their defaults and how to edit `unbound.ini`.
- [PRESETS.md](PRESETS.md) · What the **Unbound Frames** and **Unbound Ultra** presets change and leave alone.
- [GRAPHICS.md](GRAPHICS.md) · What each graphics setting shows visually, what it requires and what it costs.
- [SPEEDRUN.md](SPEEDRUN.md) · Original 62 steps per second mode and speedrun trick behaviour at higher frame rates.
- [TROUBLESHOOTING.md](TROUBLESHOOTING.md) · Log files, crash reports, switching single modules off, native Direct3D 9, overlays and common issues.
- [BUILDING.md](BUILDING.md) · Building `dinput8.dll`, `city.exe`, the patched DXVK renderer and the installer from source.
- [ROADMAP.md](ROADMAP.md) · Planned features and future ideas (no dates).

## Engineering notes (`dev/`)

Short commit names in these notes mean development builds from before 1.0.0. They are not in this repository.

- [dev/DESIGN.md](dev/DESIGN.md) · Core design decisions, trade-offs, dropped experiments and known limits.
- [dev/FINDINGS.md](dev/FINDINGS.md) · Frame-rate, physics, mouse, movement, AI and VSync measurements and root causes.
- [dev/INPUT_DELAY.md](dev/INPUT_DELAY.md) · Software mouse-to-GPU input delay measurements for thread priority, Anti-Lag 2, frame limits and `LateInput`.
- [dev/SLOW_FRAMES.md](dev/SLOW_FRAMES.md) · Frame hitch root causes, core interrupt avoidance, DXVK stall fixes, Steam overlay waits and stuck 100 Hz recovery.
- [dev/FRAME_COMMANDS.md](dev/FRAME_COMMANDS.md) · Pre-scene render command timing and the `ReserveFrameCores` PhysX worker budget.
- [dev/ENGINE62.md](dev/ENGINE62.md) · Implementation and verification of the optional 62 steps per second simulation mode (`EngineRate=62`).
- [dev/TRICKS.md](dev/TRICKS.md) · Measurements and mechanics of speedrun tricks across 62, 144 and 500 Hz (`StockWindows=1`).
- [dev/PRESETS.md](dev/PRESETS.md) · Profile index safety, preset upgrade rules, UI arrow hooks and single-setting cost harness.
- [dev/GRAPHICS.md](dev/GRAPHICS.md) · Engine addresses and internals for dynamic shadows, texture streaming, mip bias, character lighting, character detail, motion blur and scene scaling.
- [dev/HDR.md](dev/HDR.md) · Extended sRGB FP16 pipeline, tone-mapping shoulder curve, dithering and DXVK HDR presentation.
- [dev/EFFECTS.md](dev/EFFECTS.md) · Direct3D 9 hook architecture and shaders for ambient occlusion, sun contact shadows and SMAA 1x edge smoothing.
- [dev/REFLECTIONS.md](dev/REFLECTIONS.md) · Cooked capture survey, sizing, cadence and particle-reset fix for live planar reflections.
- [dev/GLASS.md](dev/GLASS.md) · Surface survey, local cubemap stills, live window mirror and `city.exe` ray-traced city reflections across all buildings.
- [dev/FLOORS.md](dev/FLOORS.md) · Qualifying floor materials, screen-space trace and depth-bias replay fix for polished floor reflections.
- [dev/CHARACTER_MODELS.md](dev/CHARACTER_MODELS.md) · Inventory of all shipped character packages and higher-resolution texture bindings for Faith, Celeste and Pursuit.
- [dev/CHARACTER_SHADOWS.md](dev/CHARACTER_SHADOWS.md) · Directional outdoor sun shadows and world ray-column masking for characters.
- [dev/SMOOTH_ARMS.md](dev/SMOOTH_ARMS.md) · PN-triangle edge midpoint subdivision and CPU skinning upload for first-person hands and arms.
- [dev/DEBRIS.md](dev/DEBRIS.md) · Debris classification, lifetime curve remapping, resting removal from PhysX, foot and wind waking, visibility holds and glint softening.
- [dev/MENU.md](dev/MENU.md) · Cloning UE3 option rows, layout solver, navigation linking, live previews and counter flight recording.
- [dev/UI.md](dev/UI.md) · Audit and hooks for HUD scaling, ultrawide font sizing, subtitle underflow and pixel-docked UI widgets from 720p to 8K.
- [dev/HEAP.md](dev/HEAP.md) · Per-thread lock-free remote-free memory allocator replacing `FMallocThreadSafeProxy`.
- [dev/LOADING.md](dev/LOADING.md) · Startup profiling, WMI controller query slimming, synchronous archive read-ahead, shader CRC32 and `QuickRestart`.
- [dev/GAME_THREAD.md](dev/GAME_THREAD.md) · Game-thread CPU profile and `FastTick` optimizations (SIMD matrix math, 62 Hz texture scan, script VM fast path, offscreen poses).
- [dev/LESS_WORK_GAME.md](dev/LESS_WORK_GAME.md) · `LessGameWork` micro-optimizations for SH light blends, emitter registration, box merges, function lookup, clean components and bounds.
- [dev/PARALLEL_GAME.md](dev/PARALLEL_GAME.md) · Render-fence wait analysis, `HeldKeysOnly`, `SoundRate` and why game-thread ticks are not split across worker threads.
- [dev/RENDER_THREAD.md](dev/RENDER_THREAD.md) · `FastDraw` render-thread optimizations for bit iterators, static draw lists, light sphere rejection, history lookup, cloth triangle remap and 16-byte CRC.
- [dev/LESS_WORK_RENDER.md](dev/LESS_WORK_RENDER.md) · `LessRenderWork` optimizations for visible-object requery scaling, instanced particle vertex declarations and compact actor visibility.
- [dev/PARALLEL.md](dev/PARALLEL.md) · Render-thread profile, SIMD cloth skinning, 32-way visibility culling, 16×16 light-probe filtering and why no render job pool is used.
