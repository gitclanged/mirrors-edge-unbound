// The component's CachedCullDistance (+F0) goes to FPrimitiveSceneInfo +48
// at 101E914. Zero becomes the engine's world limit at 101EA30. Leave that
// copy alone. Only the compact list feeds both visibility tests (visible.cpp
// and CE3A98). Rebuild distances from the full records, never by undoing a
// multiplication or by reading game-thread components.
#include "../core/core.h"
#include "effects.h"
#include <intrin.h>

namespace {
using ub::At;
struct Bits { const unsigned* heap; int count, capacity; unsigned local[4]; };
struct Compact { void* info; char rest[0x28]; float farthest; unsigned flags[2]; };
static_assert(sizeof(Compact) == 0x38 && offsetof(Compact, farthest) == 0x2C);
constexpr float world = 524288.f;
std::atomic<int> requested;
// Only the render thread touches the scene or the applied setting.
void* currentScene;
int applied;

float Distance(float original, int mode) {
    if (!(original > 0 && original < world)) return original;
    if (mode == 2) return world;
    return mode == 1 ? original * 2 : original;
}

// The two persistent copies, on insertion and transform update. Leave the
// temporary compacts made for light interactions alone.
Compact* __fastcall Make(Compact* out, void*, void* info) {
    using Constructor = Compact*(__thiscall*)(Compact*, void*);
    ((Constructor)0xBBFBB0)(out, info);
    if (applied && At<void*>(info, 4) == currentScene)
        out->farthest = Distance(out->farthest, applied);
    return out;
}

void __fastcall Prepare(void* renderer) {
    int mode = requested.load(std::memory_order_relaxed);
    if (!mode && !currentScene) return;
    void* scene = At<void*>(renderer, 0);
    if (!scene) return;
    // CE7AB0's last two arguments distinguish the downward light probes
    // and planar reflections. Glass can also render a nested cube face.
    if (At<int>(renderer, 0x104) || At<int>(renderer, 0x100) || renderer == ub::enlargedMirrorRenderer)
        mode = 0;
    if (scene == currentScene && mode == applied) return;
    currentScene = scene;
    applied = mode;
    const auto& used = At<Bits>(scene, 0xE30);
    const auto* words = used.heap ? used.heap : used.local;
    auto* objects = At<Compact*>(scene, 0xE18);
    for (int base = 0; base < used.count; base += 32) {
        for (unsigned left = words[base / 32]; left; left &= left - 1) {
            unsigned long bit;
            _BitScanForward(&bit, left);
            if (base + int(bit) >= used.count) break;
            auto& o = objects[base + bit];
            const float d = Distance(At<float>(o.info, 0x48), mode);
            if (d != o.farthest) o.farthest = d;
        }
    }
}

// EBP holds the renderer. Preserve ECX and both stack arguments of the
// render target setup immediately before the two InitViews paths.
__declspec(naked) void BeforeViews() {
    __asm {
        push ecx
        mov ecx, ebp
        call Prepare
        pop ecx
        mov eax, 0xCE8B20
        jmp eax
    }
}

bool Matches(uintptr_t at, unsigned length, unsigned expected) {
    unsigned h = 2166136261u;
    for (unsigned i = 0; i < length; ++i) h = (h ^ ub::Global<unsigned char>(at + i)) * 16777619u;
    if (h != expected) ub::Log("SKIP SceneryDistance: unexpected code at %08X", unsigned(at));
    return h == expected;
}
bool Early() {
    if (!Matches(0x101E914, 9, 0x1A6234C9) || !Matches(0x101EA22, 27, 0x6D5DA313) ||
        !Matches(0xBBFBB0, 225, 0x8466BF4D) || !Matches(0xBCADEC, 44, 0xDD6C28AB) ||
        !Matches(0xBC23FE, 32, 0xDFDD6FE2) || !Matches(0xCE7B51, 34, 0x43DD68F4) ||
        !Matches(0xCE6CAD, 47, 0x674B406A)) return false;
    return ub::PatchCall(0xBCAE13, 0xBBFBB0, (void*)Make, "scenery add") &&
           ub::PatchCall(0xBC2419, 0xBBFBB0, (void*)Make, "scenery transform") &&
           ub::PatchCall(0xCE6CCB, 0xCE8B20, (void*)BeforeViews, "scenery view");
}
void Ready() {
    const int mode = ub::CfgInt("Graphics", "SceneryDistance", 0);
    requested.store(mode == 1 || mode == 2 ? mode : 0, std::memory_order_relaxed);
    ub::RegisterMenuSetting("Graphics", "SceneryDistance", [](const char* v) {
        requested.store((*v == '1' || *v == '2') && !v[1] ? *v - '0' : 0, std::memory_order_relaxed);
    });
    ub::Log("SceneryDistance: %d", requested.load(std::memory_order_relaxed));
}
} // namespace
UB_MODULE(scenery, "SceneryDistance", Early, Ready, nullptr, nullptr);
