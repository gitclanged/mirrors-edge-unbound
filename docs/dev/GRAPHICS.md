# Graphics

The shipped values are in `unbound.ini`. `MipBias=0` stayed as the default because sharper textures (`-0.5`) shimmered,
and `[Graphics] GlassSoftness=1.5` (default `1.5`, `0` = original, `unbound.ini` only, restart required) was added against sparkling glass. `GlassShineSoftness=40` lets the white shine on glass pieces fade instead of switch (DEBRIS.md).

## Planar reflections (experimental)

In Video, switch **Unbound** to **World** and select **Reflections**. `[Graphics] Reflections=1` (Sharp)
uses at least half the screen width and height or twice each original dimension, up to full resolution.
Full (2) targets the full output. Both enhanced modes let the mirror update each time the world clock
advances. Original (0) restores the asset dimensions and update rate. At 2560×1440 Sharp already
gives the Prologue glass and menu skyline full size. The training monitor uses 1280×720 on Sharp.
The many baked cubemaps stay unchanged. See [Reflections](REFLECTIONS.md) for the maps, tests and limits.

## Window glass

`[Graphics] GlassReflections=1` uses a local still on selected flat windows in Edge, Cranes and Mall.
Use `0` for the original glass or `2` for a live mirror where available, with a still as fallback. `3` mirrors the city in the glass of all buildings.
See [the surface survey and limits](GLASS.md). The existing front mirror has its own setting.

## Scenery distance

`[Graphics] SceneryDistance=0` (default `0`, live in Video) keeps the map's draw distances. Use `1` to double them or `2` to use
the engine's unlimited distance for each object. This affects loaded scenery. It leaves level streaming,
mesh detail, fog and the camera's own range alone. Longer distances can cost draw calls on open roofs.

The render thread changes the compact record shared by FastVisibility and the game's visibility test.
The full record retains the original distance for live edits and Cancel. Planar mirrors, live window
captures and character light probes use the original distances. Switching between those views and the
main view takes a pass over the scene. There is no extra shadow pass. Newly visible objects can still
need lighting and shadows.

On the walk to Pope's office, both longer settings restored a small rooftop structure visible through
the railing. The bright transition at the office door also occurred in native D3D9 and remained at all
three settings. In three instrumented HDR flights at 2560×1440 (seconds 8–59), average FPS was
782 / 769 / 751 and the 1% low was 510 / 469 / 457 for settings 0 / 1 / 2.

### Distant walls and thin lines

Two different problems can look alike in motion. The following numbers describe the projection.
They do not establish which draw flickered in a particular scene.

* `CalcSceneView` at `0xB404C9` calls `0x583880` with near distance `n` from `0x1F723DC` (initially 10).
  The coefficients at `0x1B06308` and `0x1B0630C` give device depth `0.999 × (1 − n/z)`
  for forward view distance `z`. There is no finite far plane to pull in. Zoom can change the near
  distance. `fov::Nearest` also moves it closer on wider views to keep shoulders and walls visible.
* One D24 step spans about `z² / (0.999 × n × (2²⁴ − 1))` game units. With `n = 10` this is
  0.60 at 10,000, 2.39 at 20,000 and 9.55 at 40,000. As a numerical example, round the depth
  of two parallel faces one unit apart to D24 at `z = 20000 + i/10` for `i = 0…1000`.
  Their codes tie at 586 of the 1,001 positions. The draw order and depth test decide who wins a tie.
* At 90° horizontal and 2,560 pixels wide, one pixel spans 15.6 units at 20,000.
  A thin stripe of geometry can vanish between samples even if there is only one surface.
  Anisotropy and mipmaps filter texture samples. They cannot recover missing geometry coverage.
* `0xC04DC0` passes the texture's requested mip count to the renderer. For the normal linear
  texture filter, `0x18B519E` selects anisotropic minification when `MaxAnisotropy > 1`
  and `0x18B51B1` selects linear mip filtering when `Trilinear` is on. Highest requests
  16× and trilinear filtering. Neither setting can supply a missing mip chain.
* `temporal_reactive.hlsl` compares current colour with the reprojected previous sample.
  A thin static line sampled differently on successive frames can also trigger this mask.
  If flicker appears only under FSR, compare the raw scene, mask and resolved colour.

Reversing fixed-point D24 keeps the same spacing. Forward D32F has spacing `2⁻²⁴` between
0.5 and 1, almost identical at distance. Moving the near plane out clips nearby geometry.
Reversed float would need a different projection, clears, comparisons and bias, with stencil intact.
The FSR input in `temporal_vectors.hlsl` and corner shading in `ao_downsample.hlsl` use forward
hardware depth. Planar captures have oblique clipping. Floor reflections, fog and depth of field
depend on linear view depth in scene alpha. A format swap alone cannot cover those paths.

For a repeatable pan, compare **Scenery distance → Original** with the longer distance first.
Keep the same lighting and **Texture bias → Original**. Compare single sampling, 4× MSAA,
200% supersampling and native FSR separately. FSR replaces MSAA and supersampling.
Track the same world point across consecutive frames. Inspect pixel history in the prepass
and base pass for competing surfaces with equal depth. For one stable draw, inspect coverage,
bound mip levels and sampler states, then the baked lightmap and the result before and after
post effects. The dynamic shadow atlas does not control baked wall detail. With defaults,
corner shading stops at 6,000 units and contact shadows stop at 4,500.

## Office windows

As Faith enters Pope's office in Flight, the original game can wash out a building through one pane
at a time and flash the green blinds pale. It sorts the translucent surfaces by the depth of their
centres. Turning the camera can reverse their order even though the glass stays between the blinds
and the sheet of light outside.

`OfficeWindows` keeps that order for the affected panes in the office. It adjusts the depths used
for sorting, with no extra draws or changes to scenery distance. To restore the original behaviour,
set `OfficeWindows=0` under `[Modules]` and restart.

## Scene size (experimental, off by default)

In `[Graphics]`, `KeepFps=0` and `SceneScale=100` (defaults; `SceneScale` is in `unbound.ini` only) leave all scene size hooks out. Restart after changing either setting or `SmallestScene` (default `67`).
For a fixed test set `SceneScale=75`. This overrides the automatic setting. Return it to 100 and set `KeepFps` to any positive target to try automatic sizing.
The target depends on available GPU and CPU time. It cannot override a frame limit. `SmallestScene=67` sets a lower bound on both dimensions.
The actual minimum rounds up to a step with the original aspect ratio. Some resolutions have no smaller exact step in range.

`src/render/scale.cpp` tags the copied view at `0xCE7C1E` inside the main submission at `0xB43087`. The scene constructor call is `0xCE8221`.
The render thread picks up the saved rectangle at `0xCE6CDC`, after reflection captures. The stock bilinear draw uses the saved destination at `0x10663CA`.
After RenderFinish at `0xCE762A`, the view again describes the full output for edge smoothing. The original player view and global ScreenPercentage stay untouched.

GPU timestamps cover BeginScene through EndScene, including UI. The controller reserves 6% of the target interval.
Look for `SceneScale: gameplay` and the ten-second `SceneScale:` summaries. Zero samples means timing is unavailable for that interval.
The offline tests use the original view and renderer constructors. Still check HUD sharpness, borders, reflections, exposure, HDR highlights,
reset and menu transitions in a complete level. Compare same-scene FPS, lows, frame times and input delay before enabling by default.

## Character models

`[Graphics] CharacterModels=1` uses higher-resolution shipped maps for Faith, Celeste and Pursuit.
It repairs the colour edge at Faith's neck and uses cinematic highlights on her black hair.
Zero restores the original appearance. Geometry, shadows, animation and equipment are unchanged. See the
[character inventory](CHARACTER_MODELS.md) for the mesh and texture comparisons, exclusions and tests.

## First-person subdivision (experimental)

`[Graphics] SmoothArms=1` rounds Faith's first-person hands, glove and arms. **Smooth arms** in Video previews it live.
Legs and shoes stay original. The experimental weight blend folded triangles during real jumps and slides.
Off selects the original index range. Cancel restores the previous setting. `[Modules] SmoothArms=0` omits the hooks at launch.
See [Smooth arms](SMOOTH_ARMS.md) for the mesh checks, costs, limitations and offline comparison.

## Character lighting (experimental)

`[Graphics] CharacterLight=1` (default `1`) adds one light draw after each recognised opaque skeletal SH draw. **Character lighting** in Video
switches it live. Cancel restores the previous choice. Set `CharacterLight=0` to disable it. `CharacterLightStrength=1.0` (default `1.0`, `unbound.ini` only, restart required) is read
at startup and clamped to 0–2. Zero skips the extra draw. The shader uses the same geometry, skinning, UVs, normal map and light
environment as the original material. No extra render target, history, exposure adjustment or change to fog order.

`src/render/character_light.cpp` tags the skeletal section at `00D2B023` for the duration of its submission. The checked D3D9
method loads at `018B6D86` and `018B6E46` identify shaders at creation. `018BAC3F` issues the original indexed draw first.
Only the light PDI (`01CB8784`) with a matching triangle range, verified skin declaration, known VS and PS, and a known linear
DXT1 normal bound at s2 qualifies. The shader table checks the original SM3 bytes by FNV-1a and checks the constant table,
including `SHBasisCubeTextures` at s0–1. `quality.cpp` supplies owner names, compression and LOD group on creation and streaming.
Some verified normals, including SWAT and the glove, are in group World. A name or group alone cannot enable the draw.
No filter excludes world, foreground, intermediate or reflection views. Missing evidence, including a disabled Quality module,
leaves the original lighting in place.

The DXVK numbers belong to the original recording. The hashes identify the SM3 programs, including their constant tables.
The first-person arms and glove use CPU skinning. Their stream has the same position, tangent and normal at offsets
0, 12 and 16 followed by float2 UVs at 20, 28 and 36. Require all three and the specific pixel program and material.

| Material or shader | DXVK entry | FNV-1a | What the pass uses |
|---|---:|---|---|
| GPU skin VS | 443 | `C0BCF0EE` | Normal and sign in COLOR0, tangent in COLOR1, UV0 and tangent-space view in TEXCOORD6 |
| CPU skin VS | | `148E12E2` | Same output basis, restricted to skin and glove with PS `F966A26E` |
| Generic character SH, including SWAT | 616 | `4F75AC58` | Normal at s2 and colour at s3 |
| Skin SH, including patrol heads, first-person arm and glove | 574 | `F966A26E` | The normal's asset identity selects the response |
| First-person lower body SH | 569 | `AF39A468` | Normal and colour at UV0 |
| Alternate simple material | 465 | `777695CC` | Same basis and normal layout |
| Blended, transformed UVs | 442 | `AE54F20B` | Rejected even though the SH sampler names match |

`src/render/shaders/character_light.hlsl` reconstructs the world normal using c9–11. The SH mean (c2) sets the sky and bounce
colour and bounds the added energy. The luminance-weighted first band (c3, c5, c7 in −Y, Z, −X order) sets the light direction.
As that band weakens, the two highlights and directional wrap fade out. At zero ambient energy the pass contributes nothing.
Where s3 carries diffuse colour it tints the fill. Uniforms and gloves get a grazing sheen and procedural crossed threads,
faded by view distance and UV derivatives. Identified skin gets warm wrapped light. Mixed atlases get only fill.
For the SWAT material, `character_swat.hlsl` also uses the verified `T_TKY_Cop_SWAT_AO` at s5 to keep folds dark.
The shared shoe and trouser atlas takes 68% of the usual contribution to preserve black rubber.

The replay requires ONE + ONE additive blending, depth test without writes, no alpha test or fixed-function fog, and either
disabled stencil or one-sided EQUAL with KEEP on every outcome. It narrows LESSEQUAL to EQUAL and disables alpha writes if
needed, then restores the pixel shader, PS c20, depth comparison and write mask, including on failure. The original draw result
is returned. The shader is created with the first device shader and released on RHI shutdown or device replacement.

### Checking character lighting

After `build.bat build_char`, run `python tests/character_preview.py build_char` with NumPy and Pillow. The script evaluates
the compiled SM3 listing and writes `character_comparison.png` and three individual PNGs there. The reference is an analytic
diffuse sphere and cylinder at fixed exposure. `tests/character_light_test.cpp` checks synthetic draw and failure paths.
Its executable optionally accepts the path to `RefShaderCache-PC-D3D-SM3.upk` and a second path for a mock capture.

For an isolated run set `UNBOUND_Harness_CharDraws=<file>`. Set `UNBOUND_Harness_CharDrawsFrom` to the earliest level time
in seconds (default 0) and `UNBOUND_Harness_CharDrawsCount` to the sample count **per outcome** (default 64, range 1–128).
Only for the scripted ChaseFlyby, set `UNBOUND_Harness_CharDrawsFlyby=1` with `UNBOUND_Harness_CharDrawsFrom=14`.
At a requested time of 8 seconds or later this permits the cinematic's disabled movement input. It still requires
a player and every requested level part loaded and visible as appropriate. Time trials keep the countdown check.
After half a second of continuous level readiness, the harness skips the partial picture and collects one whole picture
between presents. The next game tick after collection writes the file. It works with lighting switched off as well.
The header counts all hits and misses. Entries include the pass, section, DPG, reason, shader hashes, declaration, PS samplers,
texture owners and formats, blend/depth/stencil states and VS/PS c0–20 after restoration. The two generated SH cubes have
slot labels. `<untracked>` means no owner was recorded. Surface IDs 0–4 mean unknown, uniform, glove, skin and mixed.

For time trials and chapters require `lab.ready(p)` or ` start: ready, ` in the log. For the flight check the loaded map,
game clock, streaming status and rendered picture. Keep capture off for timings.

### Live checks at 2560×1440

* The ChaseFlyby picture at 14.006 s repeated four world SWAT sections. It skipped 51 draws outside the light pass,
  34 other light draws and 12 unverified SH layouts. Equipment and eyes keep their original shaders.
* TT_EdgeA01_p at 6.50 and 10.90 s repeated five sections. DPG 2 had `Faith_Cine_Lower_N` and two
  `Asia_Fixer_Upper_N` sections, DPG 3 had `Female_1p_N` and `Faith_Glove_N`. The latter two used the CPU stream.
  Each picture skipped 25 draws in other passes and five non-SH light draws.
* Escape_p, Plaza at 8.61 s also lit two outdoor `T_TKY_CopPatrol_01_N` uniforms and `patrol_V2_N` and
  `patrol_V4_N` heads. The game's red outline was visible in both SDR images. Reflections and other story faces
  still need their own captures. Verify the skin mask, material UVs, tangent basis and any separate eyes or hair
  before adding a new atlas. Shared skin and cloth textures get no skin-specific treatment without a mask.
* With the default output settings and the ahead renderer, two alternating off/on pairs profiled 12.8–13.3 s
  of ChaseFlyby. The means of run medians went from 0.674 to 0.690 ms in the render thread's scene function
  and from 0.066 to 0.081 ms in GPU lights. Whole render frames and whole GPU frames rose by 0.020 and
  0.028 ms respectively. Soldier poses and unrelated draw counts vary. This meets the 0.06 ms limits in
  the sampled scene. The twelve-soldier target remains unverified.
* Three alternating runs per setting over flight seconds 1–59 averaged 942.1 FPS off and 938.1 on,
  1.0615 and 1.0660 ms per frame. The slowest 1% averaged 566.2 and 532.6 FPS. The individual lows spanned
  532–590 off and 483–579 on. All five longest frames in the last run fell outside the office.
* For motion, 48 consecutive 120 Hz frames per setting were supplemented by 40 matched off/on poses per
  scene. On interior pixels, measure each frame's absolute difference from the average of its two neighbours.
  Using (R + 2G + B) / 4 on a 0–255 scale, this averaged 6.46 on the original moving hand, 1.69 on SWAT,
  and 2.07 on a distant patrol. Applied to the added light alone it averaged 0.50, 1.00 and 1.24.
  This includes motion, dithering and small pose differences between adjacent renders.

## Quality

Implemented in `src/render/quality.cpp` (`Quality`), `src/render/motion_blur.cpp` (`MotionBlur`), and `src/render/character_detail.cpp` (`CharacterDetail`).
All settings are applied in memory after the engine reads the player's INI files and before render targets are allocated (`FSystemSettings::ApplyNewSettings` at `0x00B323C0`, called at the end of `FSystemSettings::Initialize` `0x00B32A80` and once per frame in `FEngineLoop::Tick` `0x00404D5A`). The player's INI files are never modified. Every feature is individually toggleable under `[Graphics]` in `unbound.ini`; `CharacterDetail` switches live in the menu, while the other keys in this section are read at startup and need a restart.

### 1. Dynamic Shadows (`src/render/quality.cpp`)

Static world shadows are baked into Beast directional lightmaps; dynamic shadow maps are redrawn every frame (`RenderLights` `0x103F540` / `RenderModulatedShadows` `0x103E100` -> `RenderProjectedShadows` `0x106D8E0` -> `RenderDepth` `0x106C3A0` + `RenderProjection` `0x106CD50`) for dynamic casters (Faith, SWAT, helicopters, doors, physics props).

#### How each parameter affects a character shadow and CPU/GPU cost

1. **Atlas cap (`DAT_01F6760C`: `2048` -> `4096`, checked in `FSceneRenderTargets::GetShadowDepthTextureResolution` `0xCEA480`)**:
   - `0xCEA480` computes `AtlasSize = clamp(MaxShadowResolution * 2, 1, DAT_01F6760C)`.
   - `FSceneRenderTargets::InitDynamicRHI` (`0xCEA880`) allocates `ShadowDepthZ` (`D3DFMT_D24X8` when HwPCF is supported, 4 B/px; `ShadowDepthRT` uses `'NULL'` = 0 B) as `AtlasSize x AtlasSize`.
   - Lifting the cap from `2048` to `4096` increases `ShadowDepthZ` VRAM from 16 MB to 64 MB (`D3DPOOL_DEFAULT`, ~0 MB 32-bit VA).
   - **Render-thread CPU cost**: **0 extra draw calls** when all shadows fit in one atlas pass; in fact, a 4096² atlas packs 4× the shadow area per pass (`0x106D8E0`), *reducing* atlas-flush passes when multiple characters/props cast large shadows simultaneously.

2. **`MaxShadowResolution` (`0x01FFA794`, `1024` -> `2048`) & `MinShadowResolution` (`0x01FFA790`, `32` -> `128`) & `ShadowTexelsPerPixel` (`0x01FFA798`, `2.0` -> `3.5`)**:
   - In `FSceneRenderer::CreateProjectedShadow` (`0x106E8C0`), each projected shadow's square resolution is:
     `ShadowRes = clamp(int(ShadowTexelsPerPixel * ScreenRadiusPx), MinShadowResolution, min(AtlasSize - 10, MaxShadowResolution - 10))`
     (a 5-texel border is added on each side in `0x106C3A0` and `0x106D8E0`).
   - For a character filling ~300–600 px on screen at 2560×1440:
     - Stock (`2.0 * 500 = 1000`, capped at `1014`): shadow map is ~1000×1000.
     - Upgraded (`3.5 * 500 = 1750`, capped at `2038`): ~1.75–2.0× linear shadow texel density (~3–4× texels), removing stairstepped silhouettes on Faith's limbs, SWAT, and props.
     - Distant characters/props stay at least `128×128` instead of collapsing to `32×32` blobs.
   - **Cost**: Identical vertex count and draw calls on the render thread (`0 µs` CPU). GPU rasterization of depth-only character meshes into 2048² vs 1024² on RX 7900 XTX is tiny (~0.02–0.05 ms) because Mirror's Edge has very few dynamic casters per frame.

3. **Branching PCF soft filter (`GEngine+0x1A0` bit `0x10000`, `bEnableBranchingPCFShadows`: `False` -> `True`, paired with `ShadowFilterQualityBias = 2`)**:
   - **Shader cache verification**: Parsed all 81,575 compiled shaders in `TdGame/CookedPC/RefShaderCache-PC-D3D-SM3.upk`. **All 36 Branching PCF `ps_3_0` shaders are present with compiled bytecode**:
     - All 9 non-modulated variants (`Low/Medium/HighQualityShaderName`, `HwPCF...`, `Fetch4PCF...`, 1694–3954 B each).
     - All 27 modulated variants (`TBranchingPCFModProjectionPixelShaderF{Directional,Point,Spot}LightPolicyF{Low,Medium,High}Quality{Hw,Fetch4,Manual}PCF`, 1794–4590 B each).
   - **Safety check**: `0x00F19220..0x00F1D130` read `GEngine->RandomAngleTexture` (`GEngine + 0x294`, configured as `EngineMaterials.RandomAngles` in `BaseEngine.ini:46`). `quality.cpp` verifies `*(void**)(GEngine + 0x294) != nullptr` before setting bit `0x10000`.
   - **Visual effect**: Stock uniform PCF (`0x106CCA0`) only has 2 tiers (4-tap or 16-tap axis-aligned grid, so `ShadowFilterQualityBias=2` acted identically to `1`). Branching PCF (`0x10B0B10` / `0x0F2CAB0`) unlocks the 3rd (`HighQuality`) tier: rotated per-pixel edge-detection samples (`RandomAngleTexture`) followed by a dynamic branch that only executes extra refining taps in the penumbra (`0.0001 < coverage < 0.9999`), eliminating grid banding while skipping extra taps in fully lit or fully shadowed interiors.
   - **Cost**: Same projection draw calls on the render thread (~0 µs CPU, one extra texture bind for `RandomAngleTexture` per shadow frustum); ~0.02–0.04 ms GPU on RX 7900 XTX.

4. **`DepthBias` (`GEngine+0x350`: `0.02` -> `0.012`) & `ShadowFilterRadius` (`GEngine+0x34C`: `2.0`)**:
   - In `0x1068440` (`FShadowDepthVertexShader::SetParameters`), the actual shader depth bias is:
     `ShaderBias = (GEngine->DepthBias * 512.0f) / ShadowRes + (UseBranchingPCF ? 0.001f : 0.0f)`
   - Because `0x1068440` already divides by `ShadowRes` and adds `+0.001` for Branching PCF, lowering `DepthBias` from `0.02` (stock `DefaultEngine.ini`) to `0.012` (UE3's `BaseEngine.ini` default) cuts a 2048² character shadow's bias from `0.006` to `0.004` (vs stock 1024² `0.010`), reducing Peter-Panning around feet and handrails while keeping Branching PCF's `+0.001` acne margin.
   - In `0x00F19220`, Branching PCF scales sample offsets by `ShadowFilterRadius / AtlasSize`. Keeping `ShadowFilterRadius = 2.0` at `AtlasSize = 4096` halves the world-space filter width relative to stock 2048², yielding crisp, softly anti-aliased penumbrae that fit Mirror's Edge's sharp sunlight (tunable via `ShadowFilterRadius`).

---

### 2. Textures, Streaming, and 32-Bit Address Space Budget (`src/render/quality.cpp`)

#### `TextureReductionSettings` (`0x011C5E80`) — Dead on PC
- `DefaultEngine.ini:390-490` sets `= 3` under `[Engine.TextureReductionSettings]` for every level/checkpoint.
- **Disassembly of `0x011C5E80` proves this INI value does NOTHING on PC**:
  - At `0x11C5EC4`, the stack local `[esp+0x14]` is initialized to `3` and overwritten by `GConfig->GetInt(L"Engine.TextureReductionSettings", MapName, &Setting, GEngineIni)` at `0x11C5EF3`.
  - **`[esp+0x14]` is never read again anywhere in `0x11C5E80`**, and `TextureReductionSettings` has only 1 string occurrence in `MirrorsEdge.exe`.
  - What `0x11C5E80` actually does is iterate `UTexture2D`s and, for textures listed in `UTdGameEngine::ActiveRequestedTextureResources` (`GEngine+0x4F8`) where `ResidentMips <= WantedMips`, set `CachedRequestedMips` (`+0xD8`) and call `StreamingManager->AddPrestreamTexture` so the loading screen pre-streams them *up* before play begins.
- **Decision**: Do **not** hook or disable `0x11C5E80` (skipping it would worsen initial texture pop-in after loads).

#### `OnlyStreamInTextures` (`0x01FFA874`) & `EnableLightMapStreaming` (`0x01F978C8`)
- `OnlyStreamInTextures = 1`: In `FStreamingManagerTexture::UpdateResourceStreaming` (`0x00B2E670:10871`), any streamable `UTexture2D` or `ULightMapTexture2D` rendered within the last **300 seconds** is forced to `MaxAllowedMips` (full resolution), preventing mip-drop pop-in while still allowing unloaded streaming zones to be garbage-collected and idle textures > 300 s old to drop mips.
- `EnableLightMapStreaming = 0` (`DAT_01F978C8`): Read once in `appInit` (`0x00406970`). At runtime it is checked in `StaticMeshComponent::GetStreamingTextureInfo` (`0x00BEA010`), `ModelComponent::GetStreamingTextureInfo` (`0x00ED8320`), and `ULevel::BuildStreamingData` (`0x00E8F240`). Setting it to `0` skips distance-based lightmap mip-dropping so cooked `ULightMapTexture2D`s stay at full resolution (via `OnlyStreamInTextures` for 300 s, or the `0x00B2DD50` 45 s last-render fallback if `OnlyStreamInTextures=0`).

#### Texture pool on PC

The PC configuration lists `[TextureStreaming] PoolSize=250`. Both presets choose Highest
texture quality and leave this key alone. There is no corresponding 250 MiB residency limit
in the PC streamer. The 1.0.1.0 executable has no ASCII or UTF-16 `PoolSize` key.

* The streaming manager constructor at `0xB2E340` reads the four free-space thresholds
  (hysteresis, drop mips, stop increasing, stop streaming) in MiB. At `0xB2E670` the manager
  first asks the renderer for memory statistics. Every pressure check depends on success.
  The prestream path at `0xB2EBB0` has the same guard.
* For native D3D9 and DXVK, slot `+0x40` of the game's D3D9 vtable at `0x1DBEC20` points
  to `0x18B74F0`. It always returns false without writing either count. Crossing 250 MiB
  therefore triggers no special eviction or stop. Real memory pressure can still cause a
  driver eviction or an allocation failure.
* The 3 MiB comparison at `0xB2EA8F` limits new requests per update. `src/core/smooth.cpp`
  scales that work with elapsed time. It does not cap total resident bytes.

The estimates below are not upper bounds. Managed textures, temporary copies during mip
changes and unrelated allocations share a fragmented address space. Free video memory
cannot guarantee a free range in a 32-bit process. No pool or extra texture allocation
is introduced here.

#### 32-Bit Virtual Address Space Calculation (Target: < 3.0 GB)
- `MirrorsEdge.exe` PE characteristics = `0x0122` (**`IMAGE_FILE_LARGE_ADDRESS_AWARE = True`** -> **4.0 GB** user VA on 64-bit Windows).
- Measured cooked chapter totals (`TdGame/CookedPC/Maps/*/*.me1`, LZO-compressed on disk):
  - **Largest chapter `SP01` (Flight / Escape)**: 90 `.me1` files, 574.1 MB on disk, **1,133.4 MB uncompressed across the entire chapter** (only ~10–15 checkpoint sublevels are loaded simultaneously).
  - **`SP05` (Mall)**: 79 `.me1` files, 411.6 MB disk, **790.7 MB uncompressed total**.
  - **`SP09` (The Shard)**: 85 `.me1` files, 387.6 MB disk, **751.5 MB uncompressed total**.
  - **`SP06` (Factory)**: 53 `.me1` files, 338.7 MB disk, **667.4 MB uncompressed total**.
- **Pool behavior (`0x018B7B50`)**: Game `UTexture2D` / `ULightMapTexture2D` are created with `Pool = ((Flags & 0x106) == 0) ? D3DPOOL_MANAGED : D3DPOOL_DEFAULT`. Render targets (`ShadowDepthZ`, `SceneColor`, etc.) use `D3DPOOL_DEFAULT` (~0 MB 32-bit VA).
  - **Under DXVK**: `d3d9_common_texture.cpp:101,386` backs `D3DPOOL_MANAGED` with a pagefile-backed `D3D9MemoryAllocator` mapped on demand and uploads to 24 GB Vulkan device-local VRAM, keeping 32-bit VA overhead small (~50–100 MB delta).
  - **Under native D3D9 (worst case)**: `D3DPOOL_MANAGED` mirrors resident mips in 32-bit VA.
    - Base game (exe + DLLs + `RefShaderCache` 116 MB + UE3 heap + PhysX + audio + loaded geometry): ~0.9–1.1 GB VA.
    - Active streaming window (~150–300 MB uncompressed sublevels + shared `.upk`s `B_Vista` 44 MB, `P_SP01` 40 MB, etc.) with `OnlyStreamInTextures=1` + `EnableLightMapStreaming=0`: retaining Mip 0/1 on all rendered textures & lightmaps over a 5-minute window adds **~150–350 MB** VA over stock distance streaming (even if 100% of an active chapter zone's ~400–600 MB of textures/lightmaps stayed resident simultaneously, total VA is **~1.5–1.9 GB**).
    - 4096² `ShadowDepthZ` (`D24X8`): 64 MB VRAM (+48 MB over stock 2048²), **~0 MB 32-bit VA** (`D3DPOOL_DEFAULT`).
  - **Estimated peak 32-bit VA**: **~1.2–1.5 GB on DXVK**, **~1.5–2.0 GB on native D3D9** — well below the 3.0 GB safety ceiling (and 4.0 GB LAA limit). Must still be runtime-verified by measuring peak commit/VA across `SP01`, `SP05`, and `SP09`.

---

### 3. Selective Negative Mip Bias & Seamless Cube Maps

#### Mip Bias (default `0`, `-2.0..0.0` on normal colour textures with mip maps only — `src/render/quality.cpp`)
- `FD3D9DynamicRHI::CreateSamplerState` (`0x18B50E0`) and `SetSamplerState` (`0x18BA5A0`) always write `D3DSAMP_MIPMAPLODBIAS = 0` (except `'GET4'` = `0x34544547` for ATI Fetch4 shadow depth).
- We tag normal colour `UTexture2D`s once at creation time (`FTexture2DResource::InitRHI` `0x00C04DC0`, `BeginUpdateMipCount` `0x00C050C0`, `FD3D9DynamicRHI::CreateTexture2D` `0x018B7B50`, `FD3D9Texture2D::ctor` `0x018B7840`), using bit 31 of `FD3D9Texture2D + 0x0C` (bits 2..31 are deterministically cleared on every `FD3D9Texture2D`).
- A texture is tagged **only** if:
  - `SRGB == true` (`+0x3C & 1`), `CompressionNoMipmaps == false` (`+0x3C & 0x10 == 0`), `RequestedMips > 1` (`+0xEC`), `NumMips > 1`, and `(RHIFlags & 0x106) == 0` (not render target / depth / dynamic).
  - `CompressionSettings` (`+0x90`) is `TC_Default` (0) or `TC_HighDynamicRange` (5) — excludes `TC_Normalmap`, `TC_Displacementmap`, `TC_NormalmapAlpha`, `TC_Grayscale`.
  - `LODGroup` (`+0x92`) is `< 15` and not a `*NormalMap` group (`1, 4, 7, 10`) — excludes `TEXTUREGROUP_UI` (15), `TEXTUREGROUP_LightAndShadowMap` (16), `TEXTUREGROUP_RenderTarget` (17), and all normal maps.
- Inside `FD3D9DynamicRHI::SetSamplerState` (`0x018BA671`), a 6-byte call thunk checks `g_mipBiasBits != 0`, `sampler->MipBias == 0` (never touches `'GET4'`), `sampler->MipFilter != D3DTEXF_NONE`, `vtable == 0x01DBF59C` (`FD3D9Texture2D`), and bit 31 of `FD3D9Texture2D + 0x0C`. Cost: < 1 µs/frame; 0 allocations; works on both native D3D9 and DXVK; off = `0` (`g_mipBiasBits == 0`).

#### Seamless Cube Maps (D3D9 Limit & Exact `dxvk.conf` Options)
- **Not possible from D3D9**: Direct3D 9 has no render state or sampler state for seamless cubemap filtering (per-face clamp-to-edge is mandated by D3D9; seamless cubemap filtering was introduced in D3D10 / OpenGL 3.2).
- **Exact `dxvk.conf` option**:
  ```ini
  d3d9.seamlessCubes = True
  ```
  - Verified in `dxvk/src/d3d9/d3d9_device.cpp:7216-7224` and `d3d9_options.cpp:74`: `d3d9.seamlessCubes` **only** sets `!legacyCubeFilter` when `tex->IsCube()` is true. It does **not** touch any 2D texture, UI, lightmap, or shadow sampler. In Mirror's Edge, all cube textures are pre-baked reflection cubemaps (`CM_WaterCube_*`, `T_WaterCube_*`, glass/water environment maps), so zero samplers are wrongly affected.
- **Why NOT to use `d3d9.samplerLodBias = -0.5` in `dxvk.conf`**:
  - Verified in `dxvk/src/d3d9/d3d9_device.cpp:7245-7246`: DXVK's `d3d9.samplerLodBias` is applied globally to **every** sampler whose texture has `MipLevels > 1` and `mipFilter != D3DTEXF_NONE`. That would **wrongly touch**:
    1. **Normal maps** (`TC_Normalmap` / `TEXTUREGROUP_*NormalMap`) — causes specular aliasing and high-frequency sparkle on concrete/metal bump maps.
    2. **Baked lightmaps** (`ULightMapTexture2D`, `TEXTUREGROUP_LightAndShadowMap`, which have mipmaps) — disrupts `TdBicubicFiltering` mip selection and amplifies DXT1 block shimmer.
    3. **Reflection cubemaps** (`TextureCube`, which have mipmaps) — sharpens pre-filtered glossy reflection mips.
    4. **Mipmapped UI / HUD textures** — sharpens/aliases UI icons when scaled down.
  - Use our selective D3D9 hook (`MipBiasEnabled=1`, `MipBias=-0.5`) instead of `d3d9.samplerLodBias`. (Note: DXVK's `d3d9.clampNegativeLodBias` defaults to `False`, so DXVK honors the per-sampler negative bias passed by `quality.cpp`.)

---

### 4. `TdMotionBlur` & Render-Path Per-Frame Smoothing (`src/render/motion_blur.cpp`)

All smoothings use `kStockDt = 1/62 s` as the reference (exact match at 62 Hz, rate-independent from 31 Hz to 3968+ Hz).

#### Fixed in `src/render/motion_blur.cpp`
1. **`FTdMotionBlurSceneProxy::Render` (`0x12D42A0`) — Direction smoothing (`0x12D4660`)**:
   - Stock: `u = Normalize(u + v * 0.1f)` per frame (where `v = diff * 0.7 + fwd * 0.3`).
   - Fix: `w = expm1(log1p(0.1 * dot(u, v)) * dt / kStockDt) / dot(u, v)` (or `0.1 * dt / kStockDt` when `|dot(u, v)| <= 1e-5`), then `u = Normalize(u + v * w)`. Bit-exact at 62 Hz; `< 0.05°` error from 31 Hz to 3968 Hz across 15°–150° turns.
   - *(Note on shipped shader)*: `TdMotionBlurShader.usf:66` declares `float offset = DestinationScreenVector*amount*INV_NUM_SAMPLES;` (truncating a `float2` to `.x`). Left untouched here to keep stock visuals; only timing is fixed.
2. **`FTdMotionBlurSceneProxy::Render` (`0x12D42A0`) — Strength smoothing (`0x12D4731`)**:
   - Stock: `amt = target * 0.2f + amt * 0.8f` per frame (`DAT_02057380`).
   - Fix: `k = 0.8^(dt / kStockDt)`, `amt = target * (1 - k) + amt * k`. Exact closed form at all frame rates.
3. **`UTdHudEffect_ReactionTime` aiming-distance filter (`0x1262CA0`)**:
   - Stock: `UsedTargetingDistance += (NormalizedTargetingDistance - UsedTargetingDistance) * TargetingDistanceFilter` (`0.1` per frame, no `dt`; drives both the Reaction Time shader's `FXFScreen_PlayerAimingDistance` and `DOFAndBloomPP->FocusDistance` at `0x1264300`).
   - Fix: temporarily scales `TargetingDistanceFilter` (`+0xA0`) to `1 - (1 - filter)^(dt / kStockDt)` using undilated frame `dt` (matching 62 real ticks/s even while `TimeDilation = 0.25`).
4. **`UTdHudEffect_Saturation` fade-out (`0x1263760`)**:
   - Stock: during fade-out, feeds `CurrentStrength` (`+0x8C`) back into `FCubicInterp(TargetStrength, 0, CurrentStrength, 0, FadeOutTimer / FadeOutDuration)` every frame, collapsing the fade ~10× faster at 650 FPS than at 62 FPS.
   - Fix: evaluates `s = smoothstep(clamp((remAfter + 0.5*(dt - kStockDt)) / dur, 0, 1))` and steps `cur = target + (cur - target) * s^(dt / kStockDt)`. Exact at 62 Hz and within `0.005` across 31–3968 Hz.
5. **`UTdHudEffectManager::UpdateDOF` (`TdGame.TdHudEffectManager.UpdateDOF`)**:
   - Stock: `AverageFocusDistance` steps via Euler `+= (Hit - Avg) * AutofocusSpeed * DeltaTime` (`AutofocusSpeedDown = 6.0` / `ZoomAutofocusSpeedDown = 4.5`, ~5% drift between 62 Hz and 650 Hz).
   - Fix: replaces the `AverageFocusDistance` step with exact `1 - (1 - speed * kStockDt)^(dt / kStockDt)`.

#### Complete Audit of Other Render / Post-Process / HUD Smoothings
- **Auto-exposure (`TdToneMapExposure` `0x12D37E0` + `TdToneMapping` `0x12D64E0`)**:
  - `0x12D37E0` multiplies **both** `MaxDeltaUp` (`0x12D3B56`) and `MaxDeltaDown` (`0x12D3BDE`) by real QPC `dt`, integrating `dE/dt = ±speed * (T - E)^2` in `TdToneMapExposurePixelShader.usf`. Already time-based (~1–2% Euler difference between 62 Hz and 650 Hz).
  - Note: in `0x12D64E0`, the 512→1 luminance downsample pyramid advances 1 stage per 7 frames (`DAT_01ffcc10` cases 0..6 when `DAT_01f99420 == 0`), so luminance sampling latency drops from 113 ms at 62 FPS to 10.8 ms at 650 FPS (strictly cleaner; no fix needed).
- **Directional sun haze (`TdDirectionalHaze` `0x12D3CF0`)**: Purely instantaneous per frame; `LastSunScale` / `SunScaleTime` in `TdHudEffectManager.uc` are unused in shipped scripts/code. No smoothing bug.
- **Sprint speed streaks (`TdGame.TdHudEffectManager.UpdateStreakEffect`)**: Hardcoded `0.9` per-frame `VLerp` + Euler `Delta / StreakEffectFadeTime` — **already fixed** in `src/rate/engine.cpp`.
- **HUD damage/impact effects (`TdHudEffect` `0x1262AB0`, `Flashbang` `0x12635F0`, `Taser` `0x1263020`, `FallDamage` `0x12632E0`, `Health` `0x1261BE0`, `HitEffectBlur` `0x1261E00`, `Death` `0x1262080`, `UncontrolledFalling`, `UIBlur`)**: All use `DeltaTime` countdown timers (`0x1262AB0` and `0x12635F0` phase-edge sampling **already fixed** in `src/rate/engine.cpp`).
- **Hit direction indicator (`TdHudHitIndicator_vf2A8` `0x1263980`)**: Uses `Alpha += (0 - Alpha) * (dt / RemainingTime); RemainingTime -= dt;` — algebraically an exact linear ramp `Alpha_0 * (t_rem / T)` independent of `dt`.
- **Camera fade (`0xE0BAA3`) & Time Trial progress bar (`DrawTrackProgress`)**: **Already fixed** in `src/rate/engine.cpp`.
- **Projected shadow distance fade (`CreateProjectedShadow` `0x106E8C0`)**: Uses `WorldTime - LastRenderTime` — already time-based.

---

### 5. Character Detail (`src/render/character_detail.cpp`)

 Faith and story characters ship with a single LOD, while enemy soldiers/police (`CH_TKY_Cop_*`), ambient pedestrians (`CH_Peds`), held weapons (`WP_*`), and two backdrop police vehicles (`VH_*`) ship with 2–4 skeletal LODs. In stock `FSkeletalMeshObject::UpdateMinDesiredLODLevel` (`0x01091BF0`), `factor = ScreenRadiusPx / 320.0f` (`0x01AC54D8`) drops SWAT, Patrol, Pursuit, and Support enemies from LOD 0 (~9,000–12,413 triangles) to LOD 1 (~1/4 triangles) at a projected bounding-sphere radius of ~96 px and to LOD 2 (~1/12 triangles) at ~48 px — very noticeable at 2560×1440+.

- **Single choke point (`0x01091C80..0x01091CCF` inside `0x01091BF0`)**:
  - `[Graphics] CharacterDetail=1` (default `1`, live-switchable on the Video Options page; `unbound.ini` also accepts `original`/`stock`, `extended`/`far` and `maximum`/`always`):
    - `0` (*Original*): stock thresholds (`factor * 1.0`).
    - `1` (*Extended*): `factor * 2.5` for the LOD threshold check only (2.5× view distance; SWAT holds LOD 0 down to ~38.4 px projected radius and LOD 1 down to ~19.2 px, with `LODHysteresis` scaling proportionally in distance).
    - `2` (*Maximum*): always selects `LOD 0` on auto-LOD components.
  - Every render pass on `FSkeletalMeshSceneProxy` — main view & scene captures (`DrawDynamicElements` `0x00D2D9D0`), projected shadow depths (`DrawShadowDepth` `0x00D2ADB0`), decals (`0x00D2DEA0`), and shadow volumes (`0x00D2B060`) — draws `MeshObject->GetLOD()` (`0x01089DC0` / `0x01091640`, reading `DynamicData->LODIndex`), and attached Patrol Cop heads inherit `ParentAnimComponent->PredictedLODLevel` (`0x00D1DB95`). Shadows, reflections, attached heads, and bone skinning matrices stay strictly consistent with the drawn mesh, with zero per-frame object scans.
  - **Simulation & game-rule safety**: `xmm1` retains the unscaled `factor` for `WorkingMaxDistanceFactor` (`+0x1C` -> `MeshObject+0x08` -> `MaxDistanceFactor` `+0x2C8`), preserving `MinDistFactorForKinematicUpdate` (`0x00D236B6`) and cloth blend distance (`0x00D1DF65`). Scripted `ForcedLodModel > 0` (`+0x2BC`, checked first at `0x00D1DE0D`) and `SkeletalMeshLODBias` (`0x01FFA77C`) stay untouched. Animation rate & notifies (`0x00D1DBE0` / `0x00D02850`), root motion (`0x00D237E4`), and hit detection (`0x00D53060` -> `0x00BD90F0`) do not depend on `PredictedLODLevel`.
  - **Per-second LOD draw telemetry**: Set `[Graphics] CharacterLodLog=1` or `[Harness] CharacterLodLog=1` (default `0`, `unbound.ini` only, restart required) to log once per second how many skeletal meshes (total and multi-LOD, excluding 16×16 downward light probes) were drawn at `lod0`..`lod3`.

---

### 6. `unbound.ini` Keys (`[Graphics]`)

For soft screen-space reflections on selected polished floors, see [Floor reflections](FLOORS.md). `FloorReflections=0` keeps the stock picture.

```ini
[Graphics]
ShadowQuality=1
CharacterDetail=1
SmoothArms=1
Reflections=1
ShadowAtlasResolution=4096
MaxShadowResolution=2048
MinShadowResolution=128
ShadowTexelsPerPixel=3.5
ShadowBranchingPCF=1
ShadowDepthBias=0.012
ShadowFilterRadius=2.0
OnlyStreamInTextures=1
DisableLightMapStreaming=1
MipBiasEnabled=1
MipBias=0
GlassSoftness=1.5
MotionBlurRateFix=1
HudSmoothingRateFix=1
```

---

### 7. In-Game Verification Checklist (What to Look At & Which Scene)

1. **Dynamic Shadows (`ShadowQuality` on vs off)**:
   - **Scene**: `SP01` (*Flight* / *Prologue* rooftop at start, sunny concrete deck with Faith's 1P shadow and rooftop pipes/vents) and `SP03` (*Heat* / *Cranes* plaza with SWAT enemies in sunlight).
   - **Check**:
     - Stand near sunlit white concrete walls/floors and inspect Faith's shadow edges (arms, legs, jump/slide) and SWAT shadows: compare stairstepping (2048² vs 1024²), penumbra smoothness (Branching PCF rotated soft edge vs uniform 4×4 box grid), foot/railing contact (`DepthBias=0.012` — confirm reduced Peter-Panning AND zero self-shadow acne striping on flat sunlit surfaces or character torsos), and distant character/prop shadows (`MinShadowResolution=128`).
     - Confirm zero crash or visual corruption with `ShadowQuality` 0 and 1 (read at startup), on Alt-Tab / resolution change, and with `MaxMultisamples` 1, 2, 4, 8.
     - Profile frame time and render-thread CPU before vs after at 2560×1440 (~650 FPS).
2. **Texture & Lightmap Streaming (`OnlyStreamInTextures`, `DisableLightMapStreaming`) & 32-Bit VA**:
   - **Scene**: Fast run through `SP01` (*Flight* -> *Escape*), `SP05` (*Mall*), and `SP09` (*The Shard*).
   - **Check**:
     - Rapid 180° turns and fast rooftop/corridor transitions: confirm zero low-mip texture or lightmap pop-in on approaching walls/floors.
     - Monitor process Virtual Bytes / Private Bytes across full chapter runs in `SP01`, `SP05`, and `SP09` (both DXVK and native D3D9) and verify peak 32-bit VA stays safely below 3.0 GB.
3. **Selective Mip Bias (`MipBiasEnabled`, `MipBias=-0.5`) & Seamless Cube Maps (`dxvk.conf`)**:
   - **Scene**: `SP01` rooftops (oblique concrete floor tiles, red runner-vision panels, chain-link fences, reflective skyscraper glass) and `SP02` (*Jacknife* / *Stormdrain* water reflections & dark concrete tunnels).
   - **Check**:
     - Grazing-angle concrete/tiles/signs look noticeably crisper with `MipBias=-0.5` vs `0.0`.
     - Confirm **no** shimmer/sparkle on metallic normal-mapped vents/grilles (normal maps excluded), **no** DXT1 block shimmer on shadowed Beast lightmaps (lightmaps excluded), **no** sharp UI font/icon aliasing (UI excluded), and **no** broken Fetch4/HwPCF shadows.
     - With `d3d9.seamlessCubes = True` in `dxvk.conf`, inspect glossy skyscraper windows (`SP01`) and stormdrain water (`SP02`) at 45° cube-face corners for vanished seam lines.
4. **`TdMotionBlur` & HUD Smoothings (`MotionBlurRateFix`, `HudSmoothingRateFix`)**:
   - **Scene**: `SP01` rooftop sprint (with `TdMotionBlur=True` in `TdEngine.ini`), `SP03`/`SP04` combat (trigger Reaction Time while sweeping aim between near wall and far enemy; take damage / trigger saturation fade-out; zoom with sniper rifle for DOF autofocus).
   - **Check**:
     - Sprint from standstill to full speed and turn quickly at 62 FPS vs 500+ FPS: radial blur ramp-in/ramp-out and direction lag feel identical at both frame rates.
     - Activate Reaction Time and sweep crosshair across near/far cover at 62 FPS vs 500+ FPS: focus/aiming-distance transition matches 62 FPS speed instead of snapping instantaneously.
     - Verify saturation fade-out (e.g. entering/leaving menus or combat triggers) and sniper zoom DOF focus match 62 FPS pacing.
5. **Character Detail (`CharacterDetail=0/1/2` & Video Options row)**:
   - **Scene**: `Escape_p` (*ChaseFlyby* / rooftop plaza with multiple SWAT and Patrol enemies at mid-to-far range) and `SP03` (*Heat* plaza).
   - **Check**:
     - Toggle **CHARACTER DETAIL** (`ORIGINAL` / `EXTENDED` / `MAXIMUM`) live on the Video Options page (both main menu and paused in-level at 720p and 1440p) and verify up to 15 Video rows lay out cleanly without button-bar overlap.
     - Approach and retreat from SWAT/Patrol enemies at 2560×1440: confirm silhouettes, helmets, hands, weapons, and projected shadows hold full LOD 0 detail 2.5× further away in `Extended` (and permanently in `Maximum`) with zero neck-seam mismatch on Patrol heads and zero hysteresis flicker.
     - Run with `UNBOUND_Harness_CharacterLodLog=1` across modes `0`, `1`, and `2` to verify `lod1`/`lod2` draw counts shift to `lod0`, and compare same-scene FPS, 1% low, frame time, and input delay.
