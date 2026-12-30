# OpenAL Soft for Windows

Use a dedicated checkout of [OpenAL Soft 1.25.2](https://github.com/kcat/openal-soft/tree/1.25.2) at `b2c48f7`. The supplied patch changes the WASAPI backend to release a borrowed activation blob without freeing stack storage. The unmodified binary can terminate the game when Windows spatial sound starts.

With Visual Studio 2022 C++ Build Tools, CMake, Ninja and Git, run these commands from the Unbound root in cmd.exe. The script applies the patch in the checkout. Run it again to rebuild.

```bat
git clone --depth 1 --branch 1.25.2 https://github.com/kcat/openal-soft.git build\openal-soft
call tools\openal\build_win32.bat build\openal-soft build\openal-win32
```

Setup, the wave tests and the release tool default to `build\openal-win32\OpenAL32.dll` and `build\openal-soft`. Set `UNBOUND_OPENAL` to the DLL path and `UNBOUND_OPENAL_SOURCE` to the source directory to use different locations. Keep the generated checksum beside the DLL for packaging. Runtime loading accepts a compatible replacement without checking this checksum.

OpenAL Soft uses the GNU Library General Public License version 2 or later. Distribute the separate library with COPYING, the PFFFT notice, this build script, the patch and a [link to the corresponding upstream source](https://github.com/kcat/openal-soft/archive/refs/tags/1.25.2.tar.gz). These are included in Setup’s licence text and the manual ZIP. Keep the corresponding source available with the release.
