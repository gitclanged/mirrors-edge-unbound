# Other mods

Start with a backup of Binaries and any modified packages. Use one mod for
each job. Check unbound.log for SKIP messages after combining mods.

## Tested

- **UnhobbleX** uses Binaries\PhysXLoader.dll to spread PhysX particle
  collisions across cores. Earlier [lab runs](dev/FINDINGS.md) ran Unbound
  with it present. EffectsCores checks the stage and packet calls in PhysXCore
  and steps aside if they have changed. Leave PhysXLocal\PhysXLoader.dll alone.
- **A companion DLL** can be loaded at the first engine tick. Put a trusted
  32-bit DLL beside Unbound's dinput8.dll and put its filename alone in
  [Core] LoadAlso in unbound.ini. Leave it blank to disable. Restart after
  changing it. Paths, reparse points and the reserved names dinput8.dll and
  d3d9.dll are refused. The test covers a Unicode filename and a link to
  Unbound itself. DirectInput calls still go to Windows. This is suitable
  for a mod that initializes when loaded and can start at that point.
  A minimal 32-bit test DLL loaded in the isolated game in both timing modes.
- **Renderer routing** was tested with stand-ins. A changed Direct3DCreate9
  import is left alone. The independent vertical sync hook can still work.
  A private DXVK load resolving to the imported DLL falls back to the
  original entry point. These checks do not establish ReShade compatibility.

## Custom maps

Install a trusted map as its author directs, usually under `TdGame\CookedPC\Maps`.
Restart and open **Options → UNBOUND → Interface** from the offline main menu.
On **Custom map**, use left or right to choose the package and press Enter or A.
Save or discard any pending settings first. The game starts in story mode with
checkpoint saving and level achievements off.

The row appears only when the game finds an extra `.me1` package.
Names can have up to 63 English letters, digits, underscores or hyphens.
Avoid a leading hyphen and the game's own chapter prefixes.
If a map comes in several packages, choose the main one, often ending in `_p`.
Unbound cannot tell whether every piece can run by itself. Launching a community map
still needs an in-game test.

## Should work, not tested

- **Map-only mods** can use the [custom map list](#custom-maps). Map Manager's Custom Map Menu dependency and
  packs that also replace scripts need separate testing. Check any map-specific
  effects and glass data on new maps.
- **Mirror's Edge Tweaks** settings that touch unrelated files, such as
  an audio replacement, should coexist. Options can change TdEngine.ini,
  TdInput.ini, Engine.u and TdGame.u. Use one field-of-view change, one
  online check and one renderer. Script replacements can change the menu,
  race countdown or timing even when native hook bytes match.
- **ReShade** as Binaries\d3d9.dll uses the D3D9 entry point. Choose
  [Render] Backend=native for that route. With Backend=dxvk, Unbound calls
  its own unbound\d3d9.dll directly. A Vulkan layer is the candidate for
  that route. We have no ReShade run confirming effects or HDR.

## Unknown

- **softsoundd's multiplayer** (mmultiplayer.dll) is reported to hook the
  renderer and game tick. Those overlap Unbound's device and timing work.
  Exact addresses, loading order and multiplayer sync are unverified.
- **MedgeNet** uses a launcher and changes online services in the running
  game, including leaderboards and ghosts. Leave [Startup] OfflineTrials=0
  and disable any other skip-online option. No launcher or server test.
- **Softimer** is offered through Tweaks. The exact file, loading method and
  addresses are unknown here. Its timer, splits and load removal need checks
  with faster loading, restart and both engine modes. No claim of run validity.

## Does not work

- **Framerate Independence** and Unbound cannot both occupy
  Binaries\dinput8.dll. Its framerate-mod.ini controls simulation, smoothing,
  loading, mouse timing and pacing. Do not chain two timing mods.
- A DLL that needs to receive DirectInput exports or must start before engine
  initialization cannot use LoadAlso for that purpose. Renaming a D3D9 proxy
  to dinput8.dll also collides with Unbound.
- OfflineTrials=1 selects local races. It cannot open MedgeNet's online
  race lists. The local D3D9 proxy route cannot be selected simultaneously
  with Unbound's private DXVK entry point.

The inventory uses locally recorded public descriptions, the local
Framerate Independence DLL and ini, and the earlier UnhobbleX results.
No other listed mod binary was available in the comparison folder.
A byte mismatch skips the affected hook. Dependent hooks may need to stay
off together, and a changed executable identity check can disable Unbound.
A mod applied later can still change a previously checked site.
