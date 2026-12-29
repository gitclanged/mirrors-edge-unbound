// Sharp text above 1080p.
// Every game font has three pages, drawn for screens 480, 720 and 1080 lines high. The game picks the nearest page that is not smaller
// than the screen. On a larger screen none qualifies and it falls back to the first one, so 480-line text is stretched three times at
// 1440p. Here the largest page is used instead; the engine's own scaling does the rest.
#include "../core/core.h"

namespace {
using Pick_t = int(__fastcall*)(void*, void*, float);
Pick_t oPick;
int __fastcall Pick(void* font, void* edx, float height) {
    const float* t = ub::At<float*>(font, 0x150); int n = ub::At<int>(font, 0x154), top = 0;     // ResolutionTestTable
    for (int i = 1; i < n; ++i) if (t[i] > t[top]) top = i;
    if (n > 0 && height > t[top]) return top;
    return oPick(font, edx, height);
}
bool Early() { return ub::HookFn(0xE75A50, (void*)Pick, (void**)&oPick, "\x83\xEC\x10\xD9\x44\x24\x14\x53", 8, "font page choice"); }
} // namespace
UB_MODULE(fonts, "SharpFonts", Early, nullptr, nullptr, nullptr);
