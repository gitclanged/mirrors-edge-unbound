# Sharp HUD and PlayStation prompts

`[UI] SharpHUD=1` changes how Canvas paints each picture. The default is `0`.
`[Input] ButtonPrompts=playstation` forces the PlayStation diagram and legends even
with Sharp HUD off. `controller` forces Xbox, `keyboard` keeps key names and
`stock` delegates device choice to the game. The default `follow` uses the active
slot's existing XInput identification. Only Sony vendor ID 054C selects PlayStation.
Steam Input can expose an Xbox ID. Use the manual choice in that case. Reopen the
controls page to reload its controller diagram.

## Rendering

The checked call through the RHI table at `1048F72` draws indexed Canvas batches.
By default the original method runs directly. If a widget has received an
extra stick or D-pad glyph, switching both options off keeps only those
cached symbols drawable. New labels use the original localization. With either option active the render thread
checks the resource type, object path and shader before changing a draw. Only the
two known simple Canvas pixel programs qualify. The shader cache belongs to the
source D3D9 texture. It holds no game object references or additional images.
The previous program and constant register are restored after the same draw.
The texture retains a reference to the last verified Canvas shader, so a match
costs a pointer comparison. A different shader must pass the bytecode check.

For arrows, the ghost and the clock, the shader uses the original texel
dimensions. Replacements of another size use the game's draw method.

The shaders use screen derivatives for edge width. Photos, shaded panels and
letters get a bounded, local enlargement of the installed pixels. The four
surrounding texels limit overshoot. The original sampler handles reduction.
All original screen positions, clipping, indices, colours, alpha, draw order and
timing stay in the engine. The only vertex edits are UVs on a temporary copy
of recognised controller quads. Unrecognised batches fall back to the game.

The PC localization uses Xbox style tags even for glyphs inside text. The PS3
1080 button page in this installation is blank and the smaller pages change
advances. Keep Xbox layout and draw the appropriate symbols inside its cells;
for PlayStation prompts (`src/render/shaders/hud_buttons.hlsl`), Back is drawn
as the DualSense Create sign (three rays) and Start as Options (three lines).
The checked localization call at `128B0D9` supplies the five missing left-click
and D-pad aliases from the existing button style. Regular unmodified PC bindings
do not exercise all five. The 480 page uses the same rectangle for right stick
and right click. The higher pages distinguish them. During controls scene
initialization the game can load its installed PS3 controller diagram in place
of the Xbox diagram. No package, localization file or installed font is edited.

## Picture inventory

Sizes below are pixels at 16:9 with HUD scaling on. An asterisk denotes a
reference size from a widget's authored bounds or a nominal 720-line placement.
Docking, animation, image fitting and the current menu can change these.
The two right columns give width × height at 2560×1440 and 3840×2160.
Package names omit `.upk`. In the table `R` means `TdUIResources`, `T` means
`TdUIResources_InGame_TimeTrial` and `I` means `TdUIResources_InGame`.

| Package and picture | Source | Draw site | 1440 | 2160 |
|---|---|---|---|---|
| I · CrossHair_Unarmed, CrossHair_Reaction | 16² | TdSPHUD.DrawLivingHUD, centre and reaction time | 32² | 48² |
| I · CrossHair_Weapon | 64² | same, armed ring | 128² | 192² |
| I · CrossHair_Standard | 32² | spare reticle, no standard story draw found | 64²* | 96²* |
| R · Icons.Icon_Bag_White_Outline, Icon_Check_White_Outline | 32² | TdSPHUD.DrawPopUp | 64² | 96² |
| T · CP_Bar_TOP_{Green,Red,White} | 32×8 | TdTimeTrialHUD.DrawTrackProgress and TdUIRaceProgressBar | 40×16 | 60×24 |
| T · CP_Bar_MIDDLE_{Green,Red,White} | 32×4 | same, stretched or repeated between splits | 40×variable | 60×variable |
| T · CP_Bar_BOTTOM_{Green,Red,White} | 32×16 | same, cropped to 10 rows on HUD and 12 or 16 in menu | 40×20 / 24 / 32 | 60×30 / 36 / 48 |
| T · CP_Bar_Blackline | 32×4 | race progress divider | 40×8* | 60×12* |
| T · StarSmall, StarMid, StarBig | 32², 64², 128² | DrawStarRating uses 70% of medium digit height. Start-race qualifying and profile stars measured separately | ~52² / 46² / 74² | ~78² / 69² / 112²* |
| T · Trophy | 256² | TdEndOfLevelRace and TdNewRecord trophy slot, fitted square | 474²* | 711²* |
| R · Icons.Arrow_Black, Arrow_White, Arrow_White_{Left,Right}, Arrow_Black_{Left,Right} with plain, _Medium and _Unfocused variants | 32² | option arrows and selections, 23–30 unit rows | 46–60²* | 69–90²* |
| R · Icons.Check, List_Arrow, MapList_Arrow | 32² | menu choices and track lists | 64²* | 96²* |
| R · Icons.Ghost_Small, Ghost, Icon_Bag, Icon_Time, SelectArrow | 16² or 64² | race list, collectibles, menu clock and selection | 32² / 128²* | 48² / 192²* |
| R · button_full, button_white, Scene.KeyBind_Button_BG | 128×32, 32², 64×32 | button bar and key binding field | 256×64, 64², 128×64* | 384×96, 96², 192×96* |
| R · Scene.BG_EditBox, BG_Square, ListMarkerBar, LongWhiteLine | 128×64, 256², 16×64, 512×8 | edit, panel, list, rule | 256×128, 512², 32×128, 1024×16* | 384×192, 768², 48×192, 1536×24* |
| R · Scene.Panel1024x128, Panel1024x256, Panel512x256, Panel512x512, LoadCheckpoint_BG, CheckpointBgImage (package root) | as named, last two 1024×256, 256² | fitted and sliced panel or save slot backdrops, example centre strip of start-race panel | 1243×256 | 1864×384* |
| R · Scene.Tab2Side, Tab3Mid, Tab3Side, Tab_bottom, Tab_2_side, Tab_3_mid, Tab_3_side | 1024×512 or 1024×64 | tabbed pages, clipped to panel, nominal strip | 1536×768 / 128* | 2304×1152 / 192* |
| R · Materials.LoadingCircle, Materials.SavingArrow, SavingArrowMask, SavingRing | 128² | TdLoadIndicator, TdDiskAccessIndicator, material masks | 101²* | 152²* |
| R · Scene.CreditsLogo, Scene.StartTitleImage and UI_Menus · T_EALogo_01 | 512×256, 1024×256, 128² | credits, title and publisher logo, untouched | 1000×524, 2176×544, 256²* | 1500×786, 3264×816, 384²* |
| R_InGame_Hints · splash01–07 | 512×256 | TdSplashHint.HintImage | 1348×576* | 2022×864* |
| R_ObjectiveImages · Objective_0A and 1A–9B | 512×256 | TdGameObjectives.CurrentObjetiveImage | 841×290* | 1262×435* |
| R_ChallengeImages · Challenge_1–8 | 512×256 | TdChallengeObjectives preview | 839×364* | 1258×546* |
| R_CheckpointImages · Level{1a,1b,2…9}_CP1 up to CP{6,5,7,4,6,4,5,6,5,7} respectively | 512×256 | TdLoadCheckpoint.CheckpointImage, 55 images | 1024×512* | 1536×768* |
| R_Xbox · 360Pad and R_PS3 · PS3Pad | 1024² | TdControlsSettings.ControllerImage | 1099×824* | 1648×1236* |
| UI_Fonts_Xbox · UI_Fonts_XboxButtons.Texture2D_{35,53,54} | 256² pages | hints and button bar, 32² faces, 31/30×32 Back/Start, 42×32/33 sticks | ~43², 41/40×43, 56×43/44* | 64², 62/60×64, 84×64/66* |
| UI_Fonts_PS3 · UI_Fonts_PS3Buttons.Texture2D_{35,36,49}, UI_Fonts_PS3Sixaxis.Texture2D_{35,37,52} | 256² pages | unused on PC, geometric replacements occupy the Xbox cells above | same | same |
| UI_Fonts_Final · Symbols.Texture2D_{35,36,37}, UnispaceNumbers.Texture2D_{41,42,43} | 256×128 or 256² | glyphs in lists, time and speed readouts | 32² symbols, digits ×4/3* | 48² symbols, digits ×2* |
| UI_Fonts_Final and CZE/HUN/POL/RUS variants · Helvetica_*_Page* | 256 wide, variable page height | key names, mouse labels, subtitles and menu type | glyph ×4/3* | glyph ×2* |
| EngineResources · Cursors.Arrow | 32² | PC pointer, drawn at native size | 32² | 32²* |

The four UI_Fonts_PC pages (Texture2D_43–46) are empty. Key and mouse labels
are localized text. The standard story HUD has no dedicated ammunition counter,
health tile or objective arrow. Damage feedback comes from TdHudEffectManager.
The checkpoint target in the world is a scene effect. The race clock is text.
Neither world effects nor these absent HUD elements gain new information.
The loading and disk materials, calibration fills, gallery art, UI city backdrop,
title, publisher and credits marks stay on their original paths. The gallery's
62 large 2048² art textures can still lose detail at lower world LOD settings.
See [the scaling audit](UI.md) for layout, filtering and font selection.

## Checks and limits

In the isolated 2560×1440 runs, the module logged the expected texture paths
and shader changes in Playground One and The Edge. The time-trial movement
CSVs matched byte for byte in SDR and scRGB with the 144 Hz script. The Edge
used EngineRate 62 and travelled 303.155 horizontal units in both runs.
At three moving samples the bright centre of the dot stayed at (1279.5, 719.5).
Thresholded star bounds shifted 0.5 px per axis. The two pause prompts shifted
at most 0.5 px. These are sampled results. The tests separately check that
positions and non-UV fields remain bit-identical in the glyph copy.

The following measurements precede the shader identity cache. Each row is
the mean of three alternating 10-second HDR samples in TT_EdgeA01_p with
controller prompts, engine rate 0 and both timing probes enabled.

| SharpHUD | FPS | 1% low | Frame ms | Render thread ms | GPU ms |
|---|---:|---:|---:|---:|---:|
| 0 | 930.8 | 664.1 | 1.074 | 1.074 | 0.898 |
| 1 | 821.7 | 597.3 | 1.217 | 1.217 | 0.904 |

The launcher flagged foreground changes at startup, including on repeat runs.
A separate foreground trace found them at frame zero and no interruption
from level readiness through GPU timing completion. Treat the numbers as
diagnostic. The frame timer logged the same 0.02 ms average input-read offset
in all eleven launches. This measures scheduling within a frame. Free address
space was at least 1658 MiB here. DXVK maps shader
bytecode on each read. Caching the verified program cut the median cost of a
bind and restore from 5.21 to 0.075 µs across seven groups of 12,000 calls on a
hidden device. The 48 comparison sheets for 480 draws were byte-identical.
Two device resets with 1080 repeated binds, original shader and register
restores and rejection of other programs passed on that device.

## With the shader cache

Three alternating pairs at the start of Playground One (TT_EdgeA01_p) used
DXVK, 2560 × 1440 HDR, no MSAA, Xbox prompts and no frame limit. Each row
pools level seconds 10–20 after the level was ready. The launcher briefly
held focus during startup. The game stayed in front from readiness through
capture. The 1% low uses the mean of the slowest 1% of intervals between render
ends. Delay measures an injected mouse move through GPU completion.

| SharpHUD | FPS | 1% low | Frame ms | Render thread ms | GPU ms | Delay ms |
|---|---:|---:|---:|---:|---:|---:|
| 0 | 999.54 | 805.00 | 1.0005 | 0.4267 | 0.8456 | 3.417 |
| 1 | 997.70 | 788.48 | 1.0023 | 0.4372 | 0.8482 | 3.431 |

The render thread averaged 0.0105 ms more with sharpening. Individual runs
overlapped in FPS and delay. Keep the option off by default. In the Edge
chapter, switching prompts live showed PlayStation legends before sharpening
was enabled. With both on, two VSync resets and a death and restart succeeded.

1080p and 2160p comparisons used offscreen DXVK draws from local packages.
Only 1440p was captured in the game. The offline cards use reference bounds.
Coverage is incomplete for other menus, native D3D9, a physical Sony pad,
remapped D-pad and L3 keys, the controls diagram, the full frame rate range
and input-to-display latency.
