# Building Mirror's Edge Unbound on Windows

The proxy and renderer are x86. The city tool and installer are x64. A clean checkout builds without the game.

## Proxy, city tool and tests

Install Visual Studio 2022 or Build Tools with Desktop development with C++, x86 and x64 MSVC and a Windows SDK with `fxc.exe`. Put Git and Python 3.11 or newer on PATH. In Command Prompt at the repository root, run

```bat
call .\build.bat
call tools\offline_tests.bat --headless
```

The build generates shader headers under `build\shaders` and produces `build\dinput8.dll` and `build\city.exe`. Use the default output directory for tests. The second command builds the x86 tests and runs the structural checks in `tools\check.py`. Missing game comparisons print `skipped, no game file` and exit 77 individually. The runner counts skips separately. A failure still fails the suite.

For the full local suite run `call .\test.bat` after building. Use a verified, unmodified 1.0.1.0 executable that you own. Several tests execute routines from that file in the test process. They never need to start the game. Run `python tools\check.py` separately to audit patch bytes, overlaps and part boundaries. Its optional first argument is the original executable. A skipped comparison does not verify the release.

## Local inputs

Set variables in the shell running the tools. Keep paths out of tracked files.

| Variable | Meaning |
| --- | --- |
| `UNBOUND_GAME` | Installation directory, Binaries directory or MirrorsEdge.exe. Without it, tools read Steam's registry entry, libraryfolders.vdf and the app 17410 manifest. Use `-` to disable discovery. |
| `UNBOUND_EXE` | Optional offline reference file. Overrides game discovery for comparisons only. Clear it too when testing without the game. |
| `UNBOUND_LAB` | Private data directory. Defaults to `%LOCALAPPDATA%\Unbound\lab`. Keep it outside the checkout. |
| `UNBOUND_PYTHON` | Path to python.exe. Used by batch scripts, tests and Python subprocesses. Put the interpreter and build tools on PATH as well. |
| `UNBOUND_SHADERS` | Optional RefShaderCache-PC-D3D-SM3.upk override. Defaults to TdGame\CookedPC under the installed game root. |
| `UNBOUND_FUNCS` | Optional profiler symbol list. Defaults to `re\functions.tsv` under the lab root. |

For example, in Command Prompt with an active virtual environment

```bat
set "UNBOUND_GAME=%ProgramFiles(x86)%\Steam\steamapps\common\mirrors edge"
set "UNBOUND_LAB=%LOCALAPPDATA%\Unbound\lab"
set "UNBOUND_PYTHON=%VIRTUAL_ENV%\Scripts\python.exe"
```

Run standalone tests from the repository root so they can call `tools\unbound_paths.py` for Steam discovery. An optional unpacked animation fixture goes under `runs\wf\_unpacked\AS_C1P_Unarmed.upk` in the lab.

Live tests need Steam, the development proxy and a prepared isolated profile in `inst\<instance>\user` under the lab root. `lab.LAB` points at `inst`. The launch helper writes a temporary `unbound_dev.env` in Binaries. Back up installed files and record recovery steps before preparing a live test. Use only trusted lab scripts. If present, `scripts\turn.py` coordinates shared use and `scripts\quietrun.py` schedules preset analysis. The optional `UNBOUND_LAUNCHER` names an allowed foreground launcher executable during preset startup. Preset analysis needs NumPy. The [counter card tests](../tools/cards/README.md) use FFmpeg and ffprobe on PATH.

## Modified DXVK renderer

Use a separate, fresh checkout of [DXVK 3.2.1](https://github.com/doitsujin/dxvk/tree/83247ae03db742faee609d31619a86dcdbfe0a3e), including its recursive submodules. The tested tools were MSVC 19.44.35230, Meson 1.13.1, Ninja 1.13.2 and glslang 16.7.0. Put `meson.exe`, `ninja.exe` and `glslang.exe` on PATH.

```bat
git -c core.autocrlf=false clone --no-tags --no-checkout https://github.com/doitsujin/dxvk.git build\dxvk
git -C build\dxvk config core.autocrlf false
git -C build\dxvk checkout --detach 83247ae03db742faee609d31619a86dcdbfe0a3e
git -C build\dxvk submodule update --init --recursive
call tools\build_dxvk.bat build\dxvk
```

| Submodule | Commit |
| --- | --- |
| include/native/directx | 9df86f2341616ef1888ae59919feaa6d4fad693d |
| include/spirv | 04f10f650d514df88b76d25e83db360142c7b174 |
| include/vulkan | 6802bb4733b63ed5efd3adb308a6c885ef180ea1 |
| subprojects/dxbc-spirv | 2ecf5bc90a18faf8ed54d2e54f5bb973fdfc445f |
| subprojects/dxbc-spirv/submodules/spirv_headers | c8ad050fcb29e42a2f57d9f59e97488f465c436d |
| subprojects/libdisplay-info | e31831929007a7b46c4150a43597a2ba73d0db76 |

[The script](../tools/build_dxvk.py) checks the revision and submodules, then applies `third_party/dxvk/0001` through `0012` in numeric order with `git apply --index`. Patch 0008 contains two changes. Inspect the result with `git -C build\dxvk diff --cached`. Start from a fresh checkout to reapply. The script downloads nothing. Keeping tags out of the checkout lets Meson use the release version string.

Patch 0012 links the MIT FSR 3.1.4 host library into the x86 renderer. The script stages [the source subset](../third_party/fsr3) into the checkout and runs [fsr3_shaders.py](../tools/fsr3_shaders.py) with glslang. It compiles the Vulkan compute passes, reads the binding names from SPIR-V and writes `src/fsr3/fsr3_shaders.h` there. No FidelityFX binaries are required. See the [offline test](dev/FSR31.md).

The batch file selects the x64-hosted x86 compiler. Meson uses `--buildtype=release --wrap-mode=nodownload -Db_vscrt=static_from_buildtype -Denable_dxgi=false -Denable_d3d8=false -Denable_d3d9=true -Denable_d3d10=false -Denable_d3d11=false -Dbuild_id=false -Ddxbc-spirv:enable_tests=false -Ddxbc-spirv:enable_tools=false -Dlibdisplay-info:tools=disabled`. Ninja builds `src/d3d9/d3d9.dll` in `build-x86`.

MSVC can embed a full PDB path and UTF-16 source paths from assertions. The script uses `/Brepro` for reproducible linker timestamps and `/PDBALTPATH`, `/experimental:deterministic` and `/pathmap` to give both a virtual relative root of `.\third_party\dxvk-3.2.1\source`. Its length preserves the reference build's string layout. Keep these switches for rebuilds. Keep the full DXVK PDB private. The separate symbols ZIP contains only stripped symbols for the proxy, city tool and Setup. Compiler versions and debug records can change section contents.

## Installer and release checks

```bat
call installer\build.bat build\dinput8.dll build\dxvk\build-x86\src\d3d9\d3d9.dll
python tools\public_check.py
```

The builder takes city.exe from beside the proxy and uses the root unbound.ini. It writes `build\installer\UnboundSetup.exe`. Ship it with [CREDITS.md](../CREDITS.md), LICENSE and LICENSES. Check binaries separately for private ASCII and UTF-16 paths. The proxy build already uses a filename-only PDB reference. For player builds and public symbols follow [Assemble a release](INSTALL.md#assemble-a-release).

The source check reads tracked and non-ignored new files. It rejects binary data, game files, files over 1 MB, personal path patterns, email addresses and missing licence notices. Before release set `UNBOUND_PRIVATE_WORDS` to an untracked UTF-8 file outside the tree. Use one case-insensitive literal per line for local paths, names and other private terms. Blank lines and lines starting with # are ignored. Review the results and history separately before publishing.
