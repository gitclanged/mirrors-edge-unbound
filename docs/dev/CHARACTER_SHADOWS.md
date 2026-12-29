# Shadows of characters

`[Graphics] CharacterShadows`: `0` = the game's own shadows (default), `1` = ours. Live in the menu. Checked
in the game on two sunny roofs (Edge, Mall) and in the Plaza: obvious at first sight in the sun, as dark as the baked shadows beside it.

## What the game does
Every moving character has a light of its own, about 8 radii away, standing roughly where the sun is. Its shadow ends 3 radii behind the middle of the
body and fades on the way: about 0.58 of its strength is left at the feet, next to nothing at the shadow of the head. The edge is equally soft
everywhere. On a sunny roof a person has almost no shadow beside deep baked ones.

## What ours does
- **Who:** people (`Engine.Pawn`) that the sun reaches. The game asks this itself, some times per second; we listen to the answer. A light counts as the
  sun if it casts shadows of moving and of static things (flags 2 and 4). Escape's plaza has a fill light that is brighter than its sun and lacks flag 4.
- **Direction:** in the sun a parallel light along the sun, 1100 units long, fading from 605 on. **In the shade and indoors the game's own shadow stays,
  untouched:** a test run showed that nothing we tried there looked better. Between the two ours goes away in 0.1 s and the game's comes in 0.15 s, at
  every frame rate.
- **Strength:** the game leaves 31 to 77 % of the light. A sunny roof is several times brighter than the screen can show, so that stayed white beside
  baked shade. We take the game's colour to the power of 2.2 (31, 35, 40 % become 8, 10, 13 %).
- **Edge:** the width grows by 0.04 units per unit of distance from what throws the shadow, at most 16 units.
- **Walls and floors:** line checks along the sun, 16 x 16 columns of 24 units around the character, fixed in the world. Where the sun does not come in
  a baked shadow lies already and ours is left out; behind the first surface it ends. At most 6000 checks per second for all characters, at every
  frame rate from 30 up, 8 characters.
- Faith's own view of her body keeps the game's shadow.
- **A sun that is gone:** a light leaves with its part of the level. Before a character's line checks the module asks the game's table of objects whether
  the light is still in its place there and not marked for deletion; if not, the game's own shadow is back until the game asks again.

At 0 the light and the shader are the game's; what stays is listening to the game's question and a few comparisons per shadow.
With `[Modules] GraphicsEffects=0` nothing of this is installed, because the shared effects release our textures before a device reset.

## Where
[character_shadows.cpp](../../src/render/character_shadows.cpp), [character_shadow.hlsl](../../src/render/shaders/character_shadow.hlsl),
[character_shadows_test.cpp](../../tests/character_shadows_test.cpp) (choice of characters, fading, size of the shadow's space with the game's own matrix
function, mask, setting, a light that is gone, the checks per second, the switch of the shared effects).

## Measured (Edge roof, seven people, 2560x1440, first version with the same work)
Card: 63 -> 94 us for drawing the shadows and 105 -> 136 us for their depths, 1000 -> 1024 us for the whole picture. Our module: 0.6 us on the game
thread and 0.8 us on the render thread per picture. Camera in motion: as calm as the game's own (44.8 against 45.0).

## Still open
HDR, device reset and restart after death with the final strength; corpses lose the mask, so their shadow may double in baked shade.
