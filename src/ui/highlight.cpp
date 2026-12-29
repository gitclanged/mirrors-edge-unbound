// The bar behind the selected menu entry is no brighter than white.
//
// TdMenuPostProcesWrapper gives its material SelectColor = (255, 255, 255), where 1 is white. The original draws the menu into an 8-bit picture, which
// stops at white, so nobody saw it. In a picture that can hold more (HDR, HighPrecision) the bar really is that bright: black text at 90 % coverage
// still leaves 10 % of it, which is white again, so only the middle of each letter was left, thin and jagged.
// The colour is set by a script while a menu opens. Values up to white stay as they are.
#include "../core/core.h"
#include "../core/script.h"
#include <algorithm>

namespace ub {
bool ClampToWhite(float (&c)[4]) {
    bool changed = false;
    for (float& v : c) { const float w = v > 0 ? std::min(v, 1.f) : 0.f; changed |= w != v; v = w; }   // not a number: 0, like in an 8-bit picture
    return changed;
}
}

#ifndef UB_HIGHLIGHT_TEST
namespace {
int g_color = -1;
void SetSelectionColor(ub::ScriptCall& c) {
    float (&color)[4] = c.local<float[4]>(g_color); const float was = color[0];
    if (static bool said; ub::ClampToWhite(color) && !said) { said = true; ub::Log("menu highlight: %.0f times white -> white", was); }
    c.original();
}
void Ready() {
    static const char kPath[] = "TdGame.TdMenuPostProcesWrapper.SetSelectionColor";
    void* fn = ub::FindObject("Function", kPath); g_color = fn ? ub::FieldOffset(fn, "SelColor") : -1;
    if (g_color < 0) { ub::Log("SKIP menu highlight: function not found"); return; }
    ub::HookScript(kPath, SetSelectionColor);
}
} // namespace
UB_MODULE(menu_highlight, "MenuHighlight", nullptr, Ready, nullptr, nullptr);
#endif
