// Test runs only, called by the tour: what the game's dynamic shadows are made of.
//   @lights   every attached light: class, direction or place, colour, flags, channels
//   @cs <name> <value>  tunes the module (mode, soft, reach, ...) and logs the game time and the time spent
//   @shadows  the projected shadows of the next pictures (until 60 lines are written): subject, light, size, strength, matrices
#include "../core/paths.h"
#include "../core/script.h"
#include <atomic>
#include <cstring>
#include <cwchar>

namespace ub { bool ShadowTune(const char*, float); }
namespace {
std::atomic<int> g_wanted;
void* g_lightClass; void* g_directional;

void Light(void* o, void*) {
    if (!ub::IsA(o, g_lightClass) || !(ub::At<unsigned>(o, 0x50) & 1)) return;
    char path[200]; ub::ObjectPath(o, path, sizeof path);
    const float* w = &ub::At<float>(o, 0x60); const float* l = &ub::At<float>(o, 0xA0);
    const unsigned flags = ub::At<unsigned>(o, 0x10C); const auto col = ub::At<unsigned>(o, 0x104);
    if (!(flags & 1)) return;
    ub::Log("light: %s %s dir %.3f %.3f %.3f at %.0f %.0f %.0f bright %.2f col %08X flags %03X channels %08X affects %d mode %d radius %.0f env %d", ub::IsA(o, g_directional) ? "SUN" : "lamp", path,
        w[2], w[6], w[10], l[12], l[13], l[14], ub::At<float>(o, 0x100), col, flags, ub::At<unsigned>(o, 0x120), ub::At<uint8_t>(o, 0x158), ub::At<uint8_t>(o, 0x159),
        ub::IsA(o, g_directional) ? 0.f : ub::At<float>(o, 0x19C), ub::At<void*>(o, 0x110) != nullptr);
}

void Name(void* prim, char* out, size_t cap) {
    void* c = prim ? ub::At<void*>(prim, 0xC) : nullptr;
    __try { if (c) ub::ObjectPath(c, out, cap); } __except (1) { strcpy_s(out, cap, "?"); }
}
void Row(const char* what, const float* m) {
    ub::Log("shadow:   %s %.5g %.5g %.5g %.5g / %.5g %.5g %.5g %.5g / %.5g %.5g %.5g %.5g / %.5g %.5g %.5g %.5g", what, m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11], m[12], m[13], m[14], m[15]);
}
void Project(void* s, void* view, unsigned dpg) {
    if (g_wanted.load() > 0) {
        g_wanted.fetch_sub(1);
        char subject[200] = "?"; void* prim = ub::At<void*>(s, 4); void* light = ub::At<void*>(s, 0); Name(prim, subject, sizeof subject);
        const float* p = &ub::At<float>(light, 0xB0); const float* c = &ub::At<float>(light, 0x150); const float* b = &ub::At<float>(prim, 0x2C);
        ub::Log("shadow: dpg %u %s | light vt %08X mode %d tech %d quality %d at %.0f %.0f %.0f radius %.0f fall %.2f col %.3f %.3f %.3f | bounds %.0f %.0f %.0f box %.0f %.0f %.0f r %.0f | res %d fade %.2f flags %X depth %.1f subjects %d+%d | view %p",
            dpg, subject, ub::At<unsigned>(light, 0), ub::At<uint8_t>(light, 0x119), ub::At<uint8_t>(light, 0x11A), ub::At<uint8_t>(light, 0x11B), p[0], p[1], p[2],
            ub::At<float>(light, 0x204), ub::At<float>(light, 0x210), c[0], c[1], c[2], b[0], b[1], b[2], b[3], b[4], b[5], b[6], ub::At<int>(s, 0x14C), ub::At<float>(s, 0x150), ub::At<unsigned>(s, 0x154),
            ub::At<float>(s, 0x110), ub::At<int>(s, 0x15C), ub::At<int>(s, 0x168), view);
        Row("receiver", &ub::At<float>(s, 0x90)); Row("subject ", &ub::At<float>(s, 0x10));
    }
}
bool Early() {
    ub::paths::Path t, c; ub::paths::Diagnostic(t, "Tour"); ub::paths::Diagnostic(c, "TourControl");
    if (!t[0] && !c[0]) return false;
    ub::Shared().shadowWatch = Project; return true;
}
void Ready() { g_lightClass = ub::FindObject("Class", "Engine.LightComponent"); g_directional = ub::FindObject("Class", "Engine.DirectionalLightComponent"); }
} // namespace

namespace ub {
bool ShadowCommand(const wchar_t* c) {
    if (!wcscmp(c, L"@lights")) { if (g_lightClass) EachObject(Light, nullptr); return true; }
    if (!wcscmp(c, L"@shadows")) { g_wanted.store(20); return true; }
    char k[32]; float v; if (swscanf_s(c, L"@cs %31hs %f", k, 32u, &v) == 2) {
        if (!ShadowTune(k, v)) Log("shadow: no %s", k);
        // game time, for the rows of gpu_time.cpp; pictures and seconds spent so far, for the cost of the threads
        void* w = Global<void*>(0x1FFBCA4); void* l = w ? At<void*>(w, 0x50) : nullptr; void** a = l ? At<void**>(l, 0x3C) : nullptr;
        Log("shadow: %s %g at %.3f pictures %u game %.6f render %.6f", k, v, a && a[0] ? At<float>(a[0], 0xC34) : -1.f, ub::Shared().presents, ub::Shared().shadowSpent[0], ub::Shared().shadowSpent[1]); return true;
    }
    return false;
}
}
UB_MODULE(shadowLook, "ShadowLook", Early, Ready, nullptr, nullptr);
