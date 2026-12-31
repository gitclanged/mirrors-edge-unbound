# Steam Deck and Linux with Proton

**We haven't tested Unbound on Linux or Steam Deck yet.** These steps are for the Steam version of Mirror's Edge (2008), app 17410.

## Install the manual ZIP

1. On Deck, switch to Desktop Mode. Start the unmodified game through Steam with Proton. Reach the main menu and quit.
2. Choose **Manage → Browse local files** in Steam. Use `sha256sum` to check `Binaries/MirrorsEdge.exe` against the [supported checksum](INSTALL.md#supported-game-version) and the manual ZIP against the release's `SHA256SUMS.txt`. Stop if either differs.
3. Extract the ZIP elsewhere. Uninstall any previous Setup installation through Setup. Back up matching files outside the game folder and move any other `dinput8.dll` mod there.
4. Copy `dinput8.dll`, `unbound.ini`, `city.exe` and the whole `unbound` folder into `Binaries`. Keep the exact case. Leave the new `d3d9.dll` and `OpenAL32.dll` inside `Binaries/unbound`.
5. In **Properties → General → Launch Options**, save any previous options and enter this line.

   ```text
   WINEDLLOVERRIDES="dinput8=n,b" %command%
   ```

6. Start from Steam. Look for **Options → UNBOUND** and a fresh `Binaries/unbound.log`. If missing, check the launch option, file locations and write access.

To remove Unbound, restore your launch options and follow [manual removal](INSTALL.md#remove-a-manual-installation). Keep your Proton prefix and saves.

**Need Windows Setup?** Try `protontricks-launch --appid 17410 ./UnboundSetup.exe` with [Protontricks](https://github.com/Matoking/protontricks#usage) as your usual Linux user. Browse to `Binaries` if detection fails. Launch the game from Steam yourself.

## Deck starting point

Try **1280×800** and **Options → UNBOUND → Presets and frame rate → Preset → Unbound Frames**. Set **Frame rate limit** to 60 for 60 Hz or 90 for 90 Hz. Choose **Save Settings** and restart. If 90 is missing, close the game and set `Limit=90` under `[Rate]` in `unbound.ini`. For the Deck's four cores, leave `[Physics]` at `EffectsCores=0` (automatic).

## What to expect

* We expect the frame rate fixes, menus and ordinary gamepad controls to work. Steam Input may present a DualSense as an Xbox pad. Direct features such as adaptive triggers need access to the real pad through `hidraw`. If the mouse won't turn, try `RawMouse=0` under `[Input]` and restart.
* If the screen stays black or startup fails, try `Backend=native` under `[Render]` and restart. This uses Proton's Direct3D 9, usually its own DXVK. Leave Proton's DLLs alone.
* Anti-Lag 2 stays inactive without driver support. The game stays in SDR if the display or renderer doesn't offer HDR. **All buildings** uses **Mirror** if the city renderer is unavailable. If Unbound's sound library can't open the output, it tries the game's sound.

## Reporting a problem

Copy `unbound.log` before restarting. Include `unbound.ini`, steps to reproduce, Unbound and Proton versions, Deck model or Linux distribution, GPU and driver. For startup failures, put `PROTON_LOG=1` before `WINEDLLOVERRIDES` for one run. Include relevant lines from [Proton's log](https://github.com/ValveSoftware/Proton#runtime-config-options) at `~/steam-17410.log`. Remove names, personal paths and device IDs before sharing.
