#pragma once

// Reflections of the static city: interface between the mod and the renderer.
// Plain types only, the mod uses a copy of this file. Everything is made on
// the player's PC out of the installed game, the renderer only gets arrays.
//
// ORDER OF THE CALLS (all from the thread that draws; every call but GetVersion takes the device's lock)
//
//   Once a device
//     device->QueryInterface(__uuidof(IUbCity), &city)   E_NOINTERFACE: another renderer, setting off
//     city->GetVersion() == UbCityVersion                 otherwise the same
//     device->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A16B16G16R16F,
//                           D3DPOOL_DEFAULT, ...)         size of the picture the glass is drawn in
//   Once a chapter, while it loads
//     Begin                   removes the chapter before
//     SetTexture              every class, layer and size, the masks of the glass too
//     Reserve                 the most that can be there at the same time
//     All data is copied before a call returns.
//   When a level part comes
//     AddPart, WritePart (any stream, any order, pieces of about 256 KiB, spread over pictures), FinishPart
//   When a level part goes
//     RemovePart
//     Both show up some pictures later, when the spare thread has laid a new top over all parts
//     (0.05 s, on a crowded PC more than a second). Until then the old state is drawn, nothing waits.
//   Once a picture, when the camera is known and before the first glass of the main view is drawn
//     Render(view, target)
//       D3D_OK    ub::city::Begin(device, target, rectangle of the view), ub::city::End after the lights
//       S_FALSE   preparing the first picture: no ub::city::Begin, the glass keeps its cube
//       an error  the same, and turn the setting off
//     Not for the nested views of mirrors. No state of the device changes.
//     Pictures without this call (menu, pause) do no harm.
//   Before IDirect3DDevice9::Reset
//     Release the target, make it again after. The city stays.
//   Setting off, main menu
//     Clear                   gives all video memory back (waits for the spare thread). Next: Begin
//   End
//     city->Release() before the last Release of the device: it counts for the device.

#include <cstdint>
#include <d3d9.h>

constexpr uint32_t UbCityVersion = 6u;

enum UbCityFormat : uint32_t {
  UbCityBC1      = 1u, // sRGB, one bit of alpha
  UbCityBC3      = 2u, // sRGB
  UbCityE5B9G9R9 = 3u, // linear
  UbCityRGBA16F  = 4u, // linear
  UbCityBC7      = 5u, // sRGB
  UbCityR8       = 6u, // linear. Only for the masks of the glass, at most one size of them
};

// Textures of the same size and format are layers of one array, a "class". Materials name
// a texture by class << 10 | layer, 0xffff: none.
constexpr uint32_t UbCityMaxClasses = 63u;
constexpr uint32_t UbCityMaxLayers  = 1024u;
constexpr uint32_t UbCityNoTexture  = 0xffffu;
constexpr uint32_t UbCityPlace(uint32_t kind, uint32_t layer) { return kind << 10u | layer; }

struct UbCityClass {
  uint32_t width, height, mips, layers;
  uint32_t format;
};

struct UbCityMaterial {
  uint32_t textures;     // low half colour, high half glow: UbCityPlace or UbCityNoTexture
  uint32_t flags;        // as in the prepared file, 16 holes, 128 unlit
  uint32_t tint[3];      // six half floats: tint of the colour, tint of the glow
  uint32_t widths;       // two half floats: log2 of the widths of both textures
  // Glass seen in glass takes its part from a picture of all directions (cubeTexture below):
  // low half texture, 1 << 16: it does, 1 << 17: belongs to the glow, from bit 20: log2 of the width
  uint32_t mirror;
  // ten half floats: tint, strength from the front, at the edge, power, share of the sixth power, what the colour holds already
  uint32_t mirrorValues[5];
};

// A step through the tree looks at four boxes at once. child: 26 bits place, 6 bits number of
// triangles from there, 0: the place is another node. No fourth, third or second child: a box
// turned inside out (lo greater than hi). Node 0 of a part is its root.
struct UbCityNode {
  float lo[3][4]; // x of all four, y, z
  float hi[3][4];
  uint32_t child[4];
  uint32_t pad[4];
};

constexpr uint32_t UbCityPlaceBits = 26u;
constexpr uint32_t UbCityPlaceMask = (1u << UbCityPlaceBits) - 1u;

struct UbCityTriangle {
  float a[3];  uint32_t flags; // 1: has holes
  float e1[3]; uint32_t pad0;
  float e2[3]; uint32_t pad1;
};

// What colours a hit, same order as the triangles.
struct UbCityShade {
  float    uv[3][2];
  uint32_t light[3];     // place in the light texture (2 x 16 bit) or the light itself (E5B9G9R9)
  uint32_t lightScale;   // E5B9G9R9, factor for the light texture
  uint32_t material;     // low half material, high half light texture as above or 0xffff
  uint32_t densities;    // two half floats: log2 of texture units per world unit, light: of texels
};

struct UbCityPlane {
  float n[3], d;         // dot(n, p) = d
};

// Which places of a facade reflect is read from a mask that repeats like the colour
// texture: 0 no ray. mask: layer of the texture size with the format UbCityR8, UbCityNoMask: all of it.
constexpr uint32_t UbCityNoMask = 0xffffu; // low half of mask
constexpr uint32_t UbCityWindow = 1u << 31; // upright window, uneven glass
constexpr uint32_t UbCityPaint = 1u << 30;  // use fractional coverage, no cube
constexpr uint32_t UbCityBoost = 1u << 29;  // cube mask plus coverage at the next layer
constexpr uint32_t UbCityFine = 1u << 28;   // area occupies 8x8 layers, 224 texels plus a 16 texel border
constexpr uint32_t UbCityPlaneLimit = 0x00ffffffu; // upper byte reserved on screen

struct UbCityGlassVertex {
  float p[3]; uint32_t plane;
  float uv[2]; uint32_t mask;
};

struct UbCityChunk {
  float lo[3], hi[3];
  uint32_t firstIndex, indexCount, glass;
};

enum UbCityStream : uint32_t {
  UbCityNodes, UbCityTriangles, UbCityShades, UbCityPlanes,
  UbCityGlassVertices, UbCityGlassIndices, UbCitySolidVertices, UbCitySolidIndices,
  UbCityStreamCount
};

struct UbCityPart {
  uint32_t counts[UbCityStreamCount]; // solid vertices: number of points
  uint32_t top;                       // so many nodes at the start are ordered by size
  uint32_t chunkCount;
  const UbCityChunk* chunks;
  float lo[3], hi[3];
};

struct UbCityEnvironment {
  float fogColour[3], fogStart, fogEnd, fogDensity;
  float cubeScale[3];
  float skyScale[3];
  uint32_t skyTexture;                // UbCityPlace, UbCityNoTexture: gradient
  float skyLow[3], skyHigh[3];
  // the game's sun haze, added by distance and direction to the sun. Multiplier 0: none
  float hazeSun[3], hazeColour[3];
  float hazeAngleStart, hazeAngleClamp, hazeAngleCurve;
  float hazeDivider, hazeDistanceCurve;
  float hazeMultiplier, hazeLow, hazeNear, hazeFar, hazeFarDistance;
  uint32_t cubeTexture;               // latitude and longitude in the directions of a wall, or UbCityNoTexture
};

enum UbCityViewFlag : uint32_t {
  UbCityCheapTextures = 1u, // mip level from the distance only, as in the first study
  UbCityRawPrimary    = 2u, // test: the city as the camera sees it, no reflection
  UbCityNoFade        = 4u, // test: alpha 1 wherever there is an answer
  UbCityNoHistory     = 8u,
  UbCityShowWork      = 16u, // test: red steps through the tree, alpha width of the ray at its end
  UbCityWholeGlass    = 32u, // test: no masks, a ray for the whole facade
};

struct UbCityView {
  float eye[3];
  float forward[3];      // length 1
  float right[3], up[3]; // times the tangent of half the opening angle
  uint32_t raysWidth, raysHeight; // 1280 x 720 as a rule, never more than the target
  uint32_t flags;        // 0
  float fadeStart, fadeEnd; // width of a pixel at the reflected thing, world units: 40 and 80
  float pane[4];         // tilt, bow, wave (slopes), repeats per cm
};

struct UbCityTimes {
  uint32_t pictures;     // how many have been evaluated so far
  float draw, rays, enlarge, whole; // card, ms
  float record;          // command thread, ms
  float call;            // calling thread, ms
  float joinMs;          // last new top, spare core
  uint32_t parts, joining, cuts;
  uint64_t videoMemory;  // bytes held by the city
};

MIDL_INTERFACE("9b1f2c64-6f0e-4d0a-9c1c-5a5bd1c17c17")
IUbCity : public IUnknown {
  virtual uint32_t STDMETHODCALLTYPE GetVersion() = 0;

  // Textures and materials of a chapter. Removes everything of the one before.
  virtual HRESULT STDMETHODCALLTYPE Begin(
    const UbCityClass* classes, uint32_t classCount,
    const UbCityMaterial* materials, uint32_t materialCount,
    const UbCityEnvironment* environment) = 0;
  // From the largest size to the smallest, whole blocks for the packed formats.
  virtual HRESULT STDMETHODCALLTYPE SetTexture(
    uint32_t kind, uint32_t layer, uint32_t mip, const void* data, uint32_t bytes) = 0;

  // Room for so many elements of every stream at once, before the first part: all parts that can
  // be there together. Without it the buffers grow (and are copied) while parts arrive.
  virtual HRESULT STDMETHODCALLTYPE Reserve(const uint32_t* counts) = 0;

  // A level part may be written in small pieces over many pictures.
  virtual HRESULT STDMETHODCALLTYPE AddPart(const UbCityPart* part, uint32_t* id) = 0;
  virtual HRESULT STDMETHODCALLTYPE WritePart(
    uint32_t id, uint32_t stream, uint32_t first, uint32_t count, const void* data) = 0;
  virtual HRESULT STDMETHODCALLTYPE FinishPart(uint32_t id) = 0;
  virtual HRESULT STDMETHODCALLTYPE RemovePart(uint32_t id) = 0;

  // Fills the texture for this camera. S_FALSE: preparing the first picture.
  virtual HRESULT STDMETHODCALLTYPE Render(const UbCityView* view, IDirect3DTexture9* target) = 0;
  // measure: take the card's times from now on (four time stamps a picture). parts, joining, videoMemory are there without.
  virtual HRESULT STDMETHODCALLTYPE GetTimes(UbCityTimes* times, BOOL measure = TRUE) = 0;

  // Gives everything back.
  virtual void STDMETHODCALLTYPE Clear() = 0;
};

#ifndef _MSC_VER
__CRT_UUID_DECL(IUbCity, 0x9b1f2c64, 0x6f0e, 0x4d0a, 0x9c, 0x1c, 0x5a, 0x5b, 0xd1, 0xc1, 0x7c, 0x17);
#endif
