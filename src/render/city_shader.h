// GlassReflections=3: the game's own glass programs show our picture of the city in place of their cube. See city_shader.cpp.
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d9.h>

namespace ub::city {
// Render thread only. Between Begin and End every program the game binds for a surface with baked light reads `picture` where it reads its cube:
// the picture's colour, 0 to 1 and linear like the cube, in proportion to its alpha. Alpha 0 is the original, bit for bit.
//   picture  borrowed until End, any size. It covers exactly `view`, the pixels of the bound target that the scene is drawn into.
// Open it for the opaque part of the main view only, from the base pass (CE58F0, group 1) to the end of the lights (103F540): behind glass one can
// see through, in the first-person body and in a mirror's own view, the same place of the screen shows something else.
// False: nothing is changed and End is not needed. Without a call to Begin this file costs nothing and touches nothing.
bool Begin(IDirect3DDevice9* d, IDirect3DTexture9* picture, const RECT& view);
void End();
// Forget all programs: when the setting leaves 3, and before a device reset.
void Drop();

// While the city is shown, GetPixelShader returns our version of a glass program. This is the game's own behind it, for everyone who knows programs
// by their hash; any other program comes back as it is. No reference is added.
IDirect3DPixelShader9* Original(IDirect3DPixelShader9* bound);

struct Counts { unsigned looked, glass, full, failed; double seconds; };    // full: glass whose program has no sampler left, it keeps its cube
const Counts& Seen();
} // namespace ub::city
