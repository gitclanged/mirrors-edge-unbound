#pragma once

// On disk (installer records) and in the loader. Keep these bits stable.
namespace ub::parts {
enum Part : unsigned {
    Rate = 1, Speed = 2, Graphics = 4, Glass = 8, Interface = 16, Sound = 32,
    Players = Rate | Speed | Graphics | Glass | Interface | Sound, Core = 64, Harness = 128
};
inline constexpr unsigned RendererHosts = Rate | Speed | Graphics | Interface;
struct Choice { Part bit; const char* key; const char* label; };
inline constexpr Choice choices[] = {
    {Rate,      "FrameRate",   "frame rate"},
    {Speed,     "Performance", "performance"},
    {Graphics,  "Graphics",    "graphics"},
    {Glass,     "Glass",       "glass"},
    {Interface, "Interface",   "interface"},
    {Sound,     "Sound",       "sound"},
};
} // namespace ub::parts
