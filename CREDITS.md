# Credits and distribution notices

Unbound's own code is under the [MIT licence](LICENSE). Keep that file, this page and the entire [LICENSES](LICENSES/) directory with source and binary releases, including the installer. The game and its content belong to their respective rights holders. Supply your own copy. Keep generated city packs, extracted assets and test inputs private.

## Code and data in the distribution

| Component and source | How it is used | Licence and redistribution terms |
| --- | --- | --- |
| [MinHook](https://github.com/TsudaKageyu/minhook) by Tsuda Kageyu, revision e1a9a8d | Source in `third_party/minhook`. The proxy links the x86 hook engine and Vyacheslav Patkov's HDE32. HDE64 is in the source tree only. | [BSD 2-Clause, including both HDE notices](LICENSES/MinHook.txt). Keep the notices and disclaimers in source and binary distributions. |
| [libopus 1.6.1](https://opus-codec.org/) by Xiph.Org and contributors | CELT encoder in `third_party/opus`, linked into the proxy for the wireless DualSense speaker. Unmodified, with a stand-in for one unused header. | [BSD 3-Clause](LICENSES/Opus.txt) and royalty-free patent licences. Keep the notice in source and binary distributions. |
| [OpenAL Soft 1.25.2](https://github.com/kcat/openal-soft/tree/1.25.2) by Chris Robinson and contributors | Separate Win32 library with a [WASAPI memory ownership fix](tools/openal/), named `unbound/OpenAL32.dll`. You can replace it with a compatible build. | GNU Library General Public License v2 or later. Setup includes COPYING, the PFFFT notice, the patch and build instructions in `unbound/LICENSES.txt`. The manual ZIP includes them in `LICENSES/OpenAL-Soft/`. [Corresponding source](https://github.com/kcat/openal-soft/archive/refs/tags/1.25.2.tar.gz). |
| [AMD FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) 1.1.4 | [FSR 3.1.4 upscaler](third_party/fsr3/), modified for x86 and scene alpha, with a custom Vulkan backend in DXVK | [MIT](LICENSES/FidelityFX.txt) |
| [DXVK](https://github.com/doitsujin/dxvk) 3.2.1 by Philip Rebohle and contributors | **Modified** D3D9 renderer. Unbound applies [twelve patches](third_party/dxvk/) including the city pass, pacing and temporal upscaling. | [zlib/libpng](LICENSES/DXVK.txt). Redistribution is allowed. Mark altered sources and retain the notice. |
| [dxbc-spirv](https://github.com/doitsujin/dxbc-spirv) by Philip Rebohle | Static shader translator in the renderer. Its interface parser credits Tim Jones's SlimShader for the chunk layout. Its MD5 implementation cites Wikipedia pseudocode. | [MIT](LICENSES/dxbc-spirv.txt). Retain the notice. |
| [libdisplay-info](https://github.com/doitsujin/libdisplay-info) | Static display information library. Includes CVT and GTF code credited to Red Hat and Cisco from edid-decode. | [MIT and additional attributions](LICENSES/libdisplay-info.txt). Retain the notices. |
| Khronos [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) and [SPIRV-Headers](https://github.com/KhronosGroup/SPIRV-Headers) | Header definitions for DXVK and its translator. The Anti-Lag 2 patch uses the Vulkan extension `VK_AMD_anti_lag` directly. No AMD SDK header or library is bundled. | [Vulkan](LICENSES/Vulkan-Headers.txt), MIT option for the headers used here. [SPIR-V](LICENSES/SPIRV-Headers.txt), Khronos permissive terms. Retain the notices. |
| Valve's [OpenVR](https://github.com/ValveSoftware/openvr) interface | DXVK includes a header. The runtime is separate. | [BSD 3-Clause](LICENSES/OpenVR.txt). Retain the notice. No endorsement implied. |
| Adobe [Source Code Pro](https://github.com/adobe-fonts/source-code-pro) | DXVK's HUD embeds a glyph texture and metrics made with [Evan Wallace's font texture generator](https://evanw.github.io/font-texture-generator/). | [SIL Open Font License 1.1](LICENSES/SourceCodePro.txt). Keep the notice and licence with the font. Respect the reserved font name. |
| [Archivo by Omnibus-Type](https://github.com/Omnibus-Type/Archivo/tree/211127690e8ff106c36c935f7e5e697114cff103/fonts/ttf) | Setup embeds the original Regular, Bold, Expanded Bold Italic and Expanded Light Italic fonts for use inside its own window. | [SIL Open Font License 1.1](LICENSES/Archivo.txt). Keep the copyright and licence with the fonts. |
| Steve Reid's SHA-1 implementation from OpenBSD | DXVK's internal utility library, `src/util/sha1` in its source tree | [Public domain dedication](LICENSES/SHA1.txt). |

The Windows build uses Microsoft's SDK headers and statically links the MSVC runtime. Use a licensed toolchain and its redistribution terms. No compiler, Windows DLL, graphics driver, DirectX runtime or font file from Windows is bundled. The counter cards request Segoe UI or Consolas through Windows. In-game prompts and font pages use the player's game resources. The Windows build does not use DXVK's non-Windows MinGW DirectX headers.

## References and development tools

- Framerate Independence 0.9.0 for Mirror's Edge (MIT) provided engine addresses. Its code is not included.
- [UnhobbleX](https://github.com/villevu/UnhobbleX), copyright 2026 UnhobbleX authors, [MIT](LICENSES/UnhobbleX.txt), identified where PhysX 2.8.0 tests particles and how to split that work. Unbound implements the idea in `src/phys/cores.cpp` and leaves an installed copy alone.
- The edge shaders implement SMAA (Jimenez, Echevarria, Sousa and Gutierrez) with analytic coverage. The ambient pass uses ground-truth ambient occlusion (Jimenez and colleagues). The shader sources live in `src/render/shaders`. No SMAA lookup textures are bundled.
- The tone mapping shader uses interleaved gradient noise for dithering, a technique described by Jorge Jimenez.
- The city and character readers decode LZO1X blocks locally. The city tool also encodes BC1 textures and reads the game's cooked packages. No external compression library is linked into either program.
- Python's zlib writes lab screenshots. The optional cards tool runs a separately installed FFmpeg with libx264. Git, Python, Meson, Ninja, glslang, FFmpeg and the test tools are development dependencies. They are outside the installer.
