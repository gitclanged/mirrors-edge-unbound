# Installation and removal

For [Steam Deck or Linux with Proton](LINUX.md), follow the manual ZIP steps and set the launch option in that guide. We haven't tested Proton yet.

Close Mirror's Edge before changing files. Choose either **UnboundSetup.exe** or the **manual ZIP** from the release. The separate symbols ZIP is for crash reports. Leave it out of the game folder.

## Check the download

Download `SHA256SUMS.txt` from the same release. In PowerShell, open the download folder and run the following commands. For a ZIP, substitute its file name in the first command.

```powershell
Get-FileHash -Algorithm SHA256 -LiteralPath .\UnboundSetup.exe
Get-Content -LiteralPath .\SHA256SUMS.txt
```

Compare all 64 characters of the hash with the line for the same file. Uppercase and lowercase mean the same thing. Stop if the hashes differ. A match checks file contents. Get the checksum list from a source you trust.

These files are unsigned. Windows SmartScreen may show **Windows protected your PC** or an unknown publisher warning. If you are unsure of the source, cancel. Do not turn off protection to install the mod.

## Use Setup

1. Open `UnboundSetup.exe`. **Details** shows the game folder and file checks. If the game is running, close it and switch back to Setup. Setup checks again when you return. You can also choose **Check Again**.
2. To change folders, open **Game Folder**. Use the arrows to pick a copy or enter the full path, then choose **Check Again**. You can also **Browse** for the game folder or its `Binaries` folder.
3. Choose **Install** for all six parts on a fresh installation. To choose parts first, open **What to Install**. Switch each part on or off and choose **OK**. Turn on **Uninstall Entry** to list Unbound under **Installed apps** in Windows Settings.
4. Review any changes to other mods before choosing **Continue**. **Details** opens the installation log. It opens automatically for warnings and errors.
5. At **Done**, choose **Start the game** to launch through Steam and check Unbound. If Setup has administrator rights, start the game in Steam yourself and choose **Check Startup**. You can also close Setup and play later.

At the main menu, switch back to Setup. **First Start** shows the version, the parts switched on or off and any skips or errors in the new log. A skipped feature can leave the rest of its part working. **Check Again** refreshes the report. Setup checks the selected folder for up to two minutes. Closing Setup leaves the game running.

If no new log appears, check that Steam opened the copy you installed into. Look for `dinput8.dll` and `unbound.ini` in `Binaries` and make sure the game can write `unbound.log` there. Check antivirus history for blocked files. Leave protection on, verify the download, close the game and choose **Repair**. If `MirrorsEdge.exe` is missing, verify the game files in Steam first.

Open **Options → UNBOUND** from the main menu or while paused. Move left or right on **Group** to find your [settings](SETTINGS.md). If you installed Graphics, try **Presets and frame rate → Preset** and choose **Save Settings**. The [two presets](PRESETS.md) also follow **Highest** on **Video → Graphics Quality**. Game Settings is unchanged.

Keep `unbound.ini` beside `dinput8.dll` in `Binaries`. You can install in a folder with non-English characters and use UTF-8, UTF-16 or Windows ANSI for the file. Decimal points and commas both work.

Setup is a single 64-bit Windows program with its payloads inside. It scales with the monitor and uses system colours in high contrast. Use Tab or the up and down arrows to move, left and right to change a value, Enter to choose and Escape to go back.

Choose **Licences** to read the credits and licence texts before installing. The text opens in Setup without an internet connection. Use Page Up and Page Down to scroll and Escape to close.

For a later change, open Setup again, choose parts and press **Update**. Update and Repair keep your choices by default. Earlier installations without `[Parts]` start with everything selected. Setup merges your existing settings when you update. See [Choosing parts](PARTS.md) for the full list.

## Privacy & Scope

- **No network access and no telemetry.** The installer links no networking libraries and never contacts any server.
- **Files and settings.** Installed files and backups live under `<GameRoot>\Binaries\`. All buildings prepares maps in `%LOCALAPPDATA%\Unbound\city` for the current user. It keeps about 4.5 GB and can use up to 11 GB while packing. Removing these files is a separate choice during uninstall. The Windows Settings entry is optional.
- **Administrator rights only when needed.** The executable manifest requests `asInvoker`. If the selected game folder is writable by your user account, no UAC prompt is shown. If a protected folder denies write access, Setup asks for administrator rights through UAC.

## Supported Game Version

Select the game root or its `Binaries` folder. Setup also checks these locations.

| Store | Where Setup looks |
|---|---|
| Steam | `libraryfolders.vdf` and `appmanifest_17410.acf` (App ID `17410`) |
| GOG | Both registry views of `HKLM\SOFTWARE\GOG.com\Games`, including ID `1801418160` |
| EA or Origin | The `EA Games\Mirror's Edge` and `Electronic Arts\EA Games\Mirror's Edge` registry entries |

Before installing or repairing files, Setup computes the SHA-256 checksum of `Binaries\MirrorsEdge.exe`. Only **Mirror's Edge 1.0.1.0 (Steam)** has been verified so far.

```text
MirrorsEdge.exe (31,946,072 bytes)
SHA-256: a0f653b63b299d5d3899b8b4fa6e4d47eeb390bf26b1f020710482eabfe297f0
```

If the checksum differs, Setup refuses to install or repair Unbound. **Details** shows the detected checksum. Setup leaves the game files alone. You can still uninstall Unbound if the executable has changed or is missing.

## What Gets Installed

| File | Purpose |
|---|---|
| `Binaries\dinput8.dll` | Mirror's Edge Unbound mod DLL |
| `Binaries\unbound\LICENSES.txt` | Credits and licence texts for every Setup installation, including the core alone. |
| `%LOCALAPPDATA%\Unbound\city` | Created during play for All buildings. About 4.5 GB kept with compression, up to 11 GB while packing or without compression. |
| `Binaries\city.exe` | Only with Graphics. 64-bit map preparation tool for [World → Window glass → All buildings](GRAPHICS.md). All game data stays on the player's PC. |
| `Binaries\unbound\OpenAL32.dll` and `sound.conf` | Only with [Sound](SOUND.md). Replaceable OpenAL Soft and its configuration. Leave the game’s own OpenAL32.dll directly in Binaries alone. |
| `Binaries\unbound\d3d9.dll` | Included with Frame rate, Performance, Graphics or Interface. DXVK Direct3D 9-on-Vulkan build (loaded by path so native D3D9 and overlays remain unaffected) |
| `Binaries\unbound.ini` | Setup merges new options and comments into your settings. It keeps your values, extra keys and custom sections. |

## Install the ZIP by hand

Manual installation has no automatic backups, verification or recovery. Use it on a game without a Setup installation. To switch from Setup, uninstall through Setup first and keep a copy of your settings.

1. Find `Binaries\MirrorsEdge.exe`. Run `Get-FileHash -Algorithm SHA256 -LiteralPath .\Binaries\MirrorsEdge.exe` in the game folder and compare it with the supported checksum above.
2. Back up any files with the same names as the six files below to a separate folder. If another mod supplies `dinput8.dll`, move it and its `framerate-mod.ini` out of `Binaries`. Record what you moved.
3. Extract the manual ZIP to a temporary folder. Copy `dinput8.dll` and `unbound.ini` to `Binaries`. Edit `[Parts]` before starting the game. For a manual update, keep a copy of your old INI and transfer your changes to the new one.
4. Copy `unbound\d3d9.dll` to `Binaries\unbound\d3d9.dll` for Frame rate, Performance, Graphics or Interface. For Sound, copy `unbound\OpenAL32.dll` and `unbound\sound.conf` into `Binaries\unbound`. Copy `city.exe` to `Binaries` for Graphics. Keep the ZIP, its README and licence texts for reference.
5. Start the game normally and check the version and parts in `unbound.log`.

### Remove a manual installation

Close the game. Save your INI if you want to keep its settings. Compare the files with the ZIP and remove only your copies of `dinput8.dll`, `unbound.ini`, `city.exe`, `unbound\d3d9.dll`, `unbound\OpenAL32.dll` and `unbound\sound.conf` from `Binaries`. Keep changed or unfamiliar files until you identify them. Remove the `unbound` folder only if empty. You may also remove `unbound.log`. Restore the files you backed up to their original paths. Leave the game's executable and PhysX files alone.

Prepared maps can remain under `%LOCALAPPDATA%\Unbound\city`. If you want the space back, remove only files you know the tool created. Keep any other files. A custom `CityFolder` is your responsibility.

## Other Mods & PhysX

If Setup finds another `Binaries\dinput8.dll`, it explains that Unbound replaces it. It backs up the DLL and any `framerate-mod.ini` in `Binaries\unbound_backup`. Setup verifies their SHA-256 checksums before replacement so uninstall can restore them.

Frame rate, Performance and Glass share a module that can spread particle collision work across cores. Setup reports an existing `Binaries\PhysXLoader.dll`, including UnhobbleX. It leaves that file and `Binaries\PhysXLocal\PhysXLoader.dll` alone.

Setup leaves a separate `Binaries\d3d9.dll` in place. Set **Renderer** to **Direct3D 9** (`Backend=native`) to use that DLL. Unbound's Vulkan renderer uses its own copy under `unbound`. If ReShade uses `dinput8.dll`, cancel and reconfigure it before installing. DLL labels come from file metadata when available. Quiet mode prints these notes without prompting.

If `MirrorsEdge.exe` is running from the target folder, Setup asks you to close it and refuses to proceed. It never ends the game process.

## Backups, Manifest & Crash Safety

Every replaced or moved file is copied into a unique timestamped slot under `Binaries\unbound_backup\<YYYYMMDDTHHMMSSZ>_<NNN>\`. Older backup slots are never overwritten.

- `Binaries\unbound_backup\manifest.json` records the selected parts and these file details.
  - `game_exe` (`path`, `size`, `sha256`),
  - `installed_files` (`path`, `size`, `sha256`, `date`),
  - `backups` (`id`, `path`, `backup_path`, `size`, `sha256`, `date`, `reason`, `restore_on_uninstall`).
- All file writes use temporary files + `FlushFileBuffers` + atomic rename (`MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH`).
- During install/repair, a write-ahead journal (`Binaries\unbound_backup\pending.json`) records the intended parts before changing files, every completed backup, and every file before it is written. If the process is killed or power is lost mid-install, open Setup again. Choose **Resume Install** or **Repair** to finish, or **Uninstall** to restore your original files.
- If `manifest.json` or `pending.json` cannot be read, install and uninstall stop without changing anything. They name the original files, so they never count as missing.
- One setup at a time works on a folder (`Binaries\unbound_backup\lock`, gone when it ends).
- `city.exe` comes last. If it cannot be written, for example because virus protection takes it away, the installer warns and finishes everything else.

Changing parts uses the same checksums and backup rules as uninstall. Setup removes only unchanged, recorded companion files that the new parts no longer need. It restores verified originals and reports modified files it keeps. An interrupted change can be resumed even if Setup stopped before writing the new INI. If the INI is missing, Repair uses the choice from the manifest. Changing parts leaves prepared maps alone.

## Repair & Uninstall

Run the same `UnboundSetup.exe` at any time.

- **Repair** verifies all installed files against the embedded payloads, backs up any corrupted/unexpected files before replacing them, recovers interrupted installs, and preserves your `unbound.ini` settings (unless `/reset-ini` is passed).
- **Uninstall** checks the SHA-256 of every file listed in `manifest.json`.
  - Files that match what Unbound installed are removed.
  - Files modified by the user after install (or unexpected extra files inside `Binaries\unbound\`) are **never deleted**. Setup reports which files it kept. An `unbound.ini` with values of your own counts as modified, also after an update or a repair has written it.
  - Pre-Unbound backups (such as a previous `dinput8.dll` and `framerate-mod.ini`) are checksum-verified against `manifest.json` and restored (refusing to restore if a backup is corrupted, and refusing to overwrite a user-modified file at the destination). If another mod was updated after Unbound was installed, its newest file comes back.
  - If a file is in use, uninstall says so and Unbound still counts as installed. Run uninstall again to finish.
  - If an optional Windows Settings uninstall entry was created, it is removed.

**Uninstall** starts with **Cancel** selected. Choose **Keep Maps** to remove Unbound and keep prepared maps, or **Remove All** to remove both.

Quiet uninstall keeps prepared maps unless you pass `/remove-city-cache`. The flag also works after Unbound has been uninstalled. With permission, uninstall checks `%LOCALAPPDATA%\Unbound\city` and says what it removed or why something stays. It never follows a redirected Unbound or city folder, enters a subfolder, or visits a custom CityFolder. It checks the map filename, MECPACK version 2 header, declared file size and the tool record in the source list. For an interrupted write it requires the tool's `<map>.pack.<pid>-<attempt>.new` name and versioned signature. Only a `prepare.log` starting with the Unbound city preparation marker qualifies. Unrecognised files stay in place. Only an empty city directory is removed.

## Building the Installer

`installer\build.bat` takes the payload paths on the command line so it does not hard-code where DXVK or the mod DLL live.

```bat
installer\build.bat <path\to\dinput8.dll> <path\to\dxvk\d3d9.dll> [path\to\unbound.ini] [path\to\UnboundSetup.exe] [path\to\city.exe]
```

The optional arguments have these defaults.
- `unbound.ini` -> `<repo>\unbound.ini`
- output exe -> `<repo>\build\installer\UnboundSetup.exe`
- `city.exe` comes from beside `dinput8.dll`. Run `build.bat build release` to build both for players. The default build includes test tools. The installer build fails if the tool is missing.

[Build the separate Win32 sound library](../tools/openal/) before building Setup or the release ZIP. Setup includes its source link, licence texts, correction and build instructions.

Requires Visual Studio 2022 (or Build Tools) with the C++ desktop workload (`x64`) and Python 3. Setup builds its notices from `LICENSE`, `CREDITS.md` and `LICENSES/*.txt`. Keep all of them in the checkout.

## Assemble a release

From a clean checkout, provide a patched 32-bit renderer with no private paths, the licence texts in `LICENSES` and a reference executable for the offline tests. Run the following command from the repository root.

```bat
python tools\release.py "path\to\d3d9.dll" --game-exe "path\to\MirrorsEdge.exe"
```

The script builds the player DLL, city tool and installer. It runs the offline tests, including installer recovery and the development stub. It checks the payloads, ZIP members and public symbols before creating a new versioned folder under `build`. Use `--output` for another new folder. Only the public PDBs go in the symbols ZIP. Keep the full PDBs beside the build outputs for local debugging. The script does not publish anything.

## Command-Line Reference

Use `UnboundSetup.exe /quiet /parts framerate,graphics /dir "path\to\game"` for just those two parts. Use `/parts all` for all six or `/parts none` for the core alone. Keys are case insensitive. Separate them with commas and no spaces. Use `/parts` only with Install or Update. Repair keeps the current choice. `/reset-ini` resets other settings and keeps the selection.

```text
UnboundSetup.exe [options]
  /quiet, /q              Run without GUI (UTF-8 status lines to stdout/stderr)
  /install                Install or update (default in /quiet mode)
  /parts <list>           all, none or a list from FrameRate,Performance,Graphics,Glass,Interface,Sound
  /repair                 Verify and repair installation (recovers interrupted installs)
  /uninstall              Uninstall and restore verified backups
  /remove-city-cache      Also remove prepared maps during quiet uninstall
  /check                  Inspect game folder and exit without modifying files
  /dir <path>             Game root or Binaries folder. Required in quiet mode if several copies are found
  /register-uninstall     Create optional Windows Settings uninstall entry (HKCU by default)
  /all-users              With /register-uninstall while elevated, register under HKLM
  /reset-ini              Back up existing unbound.ini and write defaults instead of merging
  /log <path>             Write UTF-8 log to a new file. Existing files are kept
  /help, /?               Show usage
```

### Exit Codes

| Code | Meaning |
|---:|---|
| `0` | Success (any non-fatal warnings, such as user-modified files kept on uninstall, are logged) |
| `1` | Invalid arguments or general I/O error |
| `2` | Game folder not found or `Binaries\MirrorsEdge.exe` missing |
| `3` | `MirrorsEdge.exe` checksum did not match verified 1.0.1.0 Steam build (refused) |
| `4` | `MirrorsEdge.exe` is currently running (close the game first) |
| `5` | Access denied (administrator rights required for target folder) |
| `6` | Verification/integrity error (e.g. missing/corrupted backup or nothing installed to uninstall) |

## Automated Testing

`test.bat installer_look` checks the hidden window without a game. These checks also run with `test.bat`. To save pictures in `build\installer_look`, run `tests\installer_look.bat --pictures`.

Run the isolated test suite with fake game trees and a private LOCALAPPDATA under `build`. `tests\ini_merge_test.cpp` compares the settings before and after an update as Windows reads them.

```bat
python tests\installer_test.py
```

Set `UNBOUND_EXE` (or pass a path as the first argument) to point to a verified `MirrorsEdge.exe`. You can also set `UNBOUND_GAME` to its game folder.
