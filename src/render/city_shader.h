// Shared by glass_still.hlsl (also the live view), the city rays and the CPU preview.
// Slopes in radians. A mirror doubles the angle, so .0004 moves a distant edge
// about one pixel at 2560 wide and a 90 degree field of view.
#define UB_PANE_TILT .00084f
#define UB_PANE_BOW  .00110f
#define UB_PANE_WAVE .00057f
#define UB_PANE_CM   180.f

#ifdef __cplusplus
#pragma once
// GlassReflections=3. The game's own glass programs show our picture of the city. See city_shader.cpp.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d9.h>

namespace ub::city {
// Render thread only. Between Begin and End every program the game binds for a surface with baked light reads `picture` where it reads its cube:
// the picture's colour, 0 to 1 and linear like the cube, in proportion to its positive alpha. Negative alpha is
// reserved for selected non-cube base passes. Alpha 0 is the original, bit for bit.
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
#include <algorithm>
#include <cmath>

namespace ub::city {
// A fixed grid in the plane of the wall. There are no pane boundaries on
// many of these meshes. Ease the slopes back to zero at the joins.
inline float PaneSlope(float x, float y) {
    auto frac = [](float a) { return a - std::floor(a); };
    const float t = 2 * frac(x) - 1, u = 2 * frac(y) - 1;
    const float tilt = 2 * frac(std::floor(x) * .38197f + std::floor(y) * .75488f) - 1;
    const float w = 2 * frac(.2f * x + .125f * y) - 1;
    return (UB_PANE_TILT * tilt + UB_PANE_BOW * t) * (1 - t*t) * (1 - u*u) + UB_PANE_WAVE * (2.5f * w * (1 - w*w));
}

// CPU counterpart of d3d9_city_common.glsl. Distances in cm.
inline float WindowGain(float coverage, float cosine) {
    const float grazing = 1 - std::min(std::abs(cosine), 1.f);
    return coverage * (.30f + .48f*grazing*grazing);
}
inline float Softness(float distance, float cosine, bool window = false) {
    const float angle = std::abs(cosine);
    const float glide = window ? std::clamp((.55f-angle)*4.f,0.f,1.f) : 0.f;
    const float start = 6000 - 2400*glide;
    const float end = window ? 10200 + 3000*angle - 4400*glide : 12000 + 6000*angle;
    const float t = std::clamp((distance-start)/(end-start),0.f,1.f);
    return t*t*(3-2*t);
}
// A broad, nearly head-on window can share rays between columns.
// Keep the close-up and the outline. Only the light is reconstructed.
inline float RaySpacing(float distance, float cosine, bool window, float soft) {
    if (!window) return soft;
    const float view = std::clamp((std::abs(cosine)-.5f)*5.f, 0.f, 1.f);
    const float range = std::clamp((distance-200.f)/200.f, 0.f, 1.f);
    return std::max(soft, .5f * view*view*(3-2*view) * range*range*(3-2*range));
}
inline float FarBlend(float soft) {
    float t = std::clamp((soft - .72f) / .28f, 0.f, 1.f);
    return t*t*(3-2*t);
}
// Mix two linear filters. At even samples both have the same value.
// Between them the odd sample fades, without a discontinuity at the join.
inline float WindowTap(float delta, int index, float fade) {
    const float d = std::abs(delta);
    return std::lerp(std::max(0.f,1-d), index & 1 ? 0.f : std::max(0.f,1-.5f*d), std::clamp(fade,0.f,1.f));
}
inline float RayWeight(int x, int y, float soft, bool window = false) {
    if (!((x | y) & 1)) return 1;
    return std::clamp(((window ? x : x ^ y) & 1 ? .50f : 1.f) * 2 - soft * 2, 0.f, 1.f);
}
}
#else
float2 paneSlope(float2 p) {
    float2 t = 2 * frac(p) - 1;
    float2 cell = floor(p);
    float2 tilt = 2 * frac(cell * .38197 + cell.yx * .75488) - 1;
    float2 wave = 2 * frac(p * .2 + p.yx * .125) - 1;
    return (UB_PANE_TILT * tilt + UB_PANE_BOW * t) * (1 - t.x*t.x) * (1 - t.y*t.y)
        + UB_PANE_WAVE * (2.5 * wave * (1 - wave*wave));
}
#endif
