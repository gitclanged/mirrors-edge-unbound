// Flying and lying pieces are drawn from FDynamicMeshEmitterData (0xD9E120), which keeps
// the plain addresses of its mesh and materials. The search for unused objects
// (0x11317A0) does not know them. An effect that sleeps off screen keeps its last
// data for minutes, and the pool drops spare material instances meanwhile. After the
// next search the render thread called a deleted material (0xD95DD6).
// So whatever live data still names stays alive for that one search.
//
// Except what belongs to a level that is leaving. An object keeps everything it is part of: one material of one piece on its way down kept the complete
// old level through the change to the next chapter, and the leftovers without a player ended the game there (0xFFA706).
#include "../core/script.h"
#include <algorithm>
#include <vector>

namespace {
using ub::At;
using ub::Global;
constexpr unsigned rootSet = 0x4000;                         // low half of UObject.ObjectFlags at +8

struct Lock {
    static inline SRWLOCK l = SRWLOCK_INIT;
    Lock() { AcquireSRWLockExclusive(&l); }
    ~Lock() { ReleaseSRWLockExclusive(&l); }
};
// Made on the game or effects thread, deleted on the render thread too. Few hundred at most.
std::vector<void*> alive;
void Remember(void* data) { Lock l; alive.push_back(data); }
void Forget(void* data) {
    Lock l;
    if (auto i = std::find(alive.rbegin(), alive.rend(), data); i != alive.rend()) { *i = alive.back(); alive.pop_back(); }
}

// In the game's table, so not a deleted one.
bool Known(void* o) {
    void** all = Global<void**>(0x204A344);
    const int n = Global<int>(0x204A348);
    if (!o || !all) return false;
    const int i = At<int>(o, 4);
    return i >= 0 && i < n && all[i] == o;
}
template<class Use> void Named(void* data, Use use) {
    use(At<void*>(data, 0x8C));                              // UStaticMesh
    struct List { void** at; int n, max; };                  // one list of materials for each level of detail
    auto levels = At<List*>(data, 0x90);
    const int n = At<int>(data, 0x94);
    for (int i = 0; levels && i < n; ++i)
        for (int k = 0; levels[i].at && k < levels[i].n; ++k) use(levels[i].at[k]);
}
// The level an object is part of, nothing for one that belongs to a package.
void* levelClass;
void* LevelOf(void* o) {
    for (int i = 0; o && i < 16; ++i, o = At<void*>(o, 0x28)) if (At<void*>(o, 0x34) == levelClass) return o;
    return nullptr;
}
bool Stays(void* level) {                                    // the world's own level, or one that is streamed in. Without a world: the next one is loading
    auto world = Global<void*>(0x1FFBCA4);
    auto own = world ? At<void*>(world, 0x50) : nullptr;
    if (!own || level == own) return own;
    auto actors = At<void**>(own, 0x3C);
    auto info = actors && At<int>(own, 0x40) > 0 ? actors[0] : nullptr;
    auto streamed = info ? At<void**>(info, 0xBEC) : nullptr;
    for (int i = 0; streamed && i < At<int>(info, 0xBF0); ++i) if (streamed[i] && At<void*>(streamed[i], 0x44) == level) return true;
    return false;
}
std::vector<void*> held;
#ifndef UB_RELEASE
// [Harness] ParticleObjects=1: only say what would have been deleted
void Say() {
    Lock l; std::vector<void*> seen;
    for (void* data : alive) Named(data, [&](void* o) {
        if (!Known(o) || !(At<unsigned>(o, 12) & 2) || std::find(seen.begin(), seen.end(), o) != seen.end()) return;
        char path[256]; ub::ObjectPath(o, path, sizeof path); seen.push_back(o);
        ub::Log("ParticleObjects: deleted while drawn: %s", path);
    });
    static size_t most; if (alive.size() > most) { most = alive.size(); ub::Log("ParticleObjects: %u in use", (unsigned)most); }
}
#endif
void Hold() {
    Lock l;
    for (void* data : alive) Named(data, [](void* o) {
        // High half 2: condemned by the last search, whose deletions end before this one begins.
        if (!Known(o) || (At<unsigned>(o, 8) & rootSet) || (At<unsigned>(o, 12) & 2)) return;
        if (void* level = LevelOf(o); level && !Stays(level)) {
#ifndef UB_RELEASE
            char path[256]; ub::ObjectPath(o, path, sizeof path); ub::Log("ParticleObjects: %s goes with its level", path);
#endif
            return;
        }
        At<unsigned>(o, 8) |= rootSet; held.push_back(o);
    });
}
void LetGo() {
    for (void* o : held) At<unsigned>(o, 8) &= ~rootSet;
    held.clear();
}

using Make = void*(__fastcall*)(void*, void*, int, int, int, int, int, int, int, int, int, int, int);
using Delete = void(__fastcall*)(void*, void*);
Make oMake; Delete oDelete;
void* __fastcall OnMake(void* data, void* edx, int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k) {
    void* made = oMake(data, edx, a, b, c, d, e, f, g, h, i, j, k);
    Remember(data);
    return made;
}
void __fastcall OnDelete(void* data, void* edx) { Forget(data); oDelete(data, edx); }

// The search calls ten functions before it starts and ten when it is done. The game leaves the last ones empty.
constexpr uintptr_t before = 0x2050084 + 9 * 4, after = 0x205005C + 9 * 4;
bool Early() {
    alive.reserve(1024); held.reserve(1024);
    return ub::Same(0x11317E0, "\x8B\x86\x84\x00\x05\x02\x3B\xC5\x74\x02\xFF\xD0\x83\xC6\x04\x83\xFE\x28", 18, "before a search") &&
        ub::Same(0x11319C0, "\x8B\x86\x5C\x00\x05\x02\x3B\xC5\x74\x02\xFF\xD0\x83\xC6\x04\x83\xFE\x28", 18, "after a search") &&
        ub::HookFn(0xD9E3D0, (void*)OnDelete, (void**)&oDelete, "\x6A\xFF\x68\x64\x39\x99\x01", 7, "mesh particle data, end") &&
        ub::HookFn(0xD9E120, (void*)OnMake, (void**)&oMake, "\x6A\xFF\x68\x24\x39\x99\x01", 7, "mesh particle data");
}
void Ready() {
    if (auto world = Global<void*>(0x1FFBCA4)) if (auto level = At<void*>(world, 0x50)) levelClass = At<void*>(level, 0x34);
    if (!levelClass) { ub::Log("SKIP ParticleObjects: no level"); return; }
    if (Global<void*>(before) || Global<void*>(after)) { ub::Log("SKIP ParticleObjects: no free place in the search"); return; }
#ifndef UB_RELEASE
    if (ub::CfgBool("Harness", "ParticleObjects", false)) { Global<void(*)()>(after) = Say; return; }
#endif
    Global<void(*)()>(after) = LetGo;
    Global<void(*)()>(before) = Hold;
}
}
UB_MODULE(particleObjects, "ParticleObjects", Early, Ready, nullptr, nullptr);
