// Test builds only. Harness.Cleanup=1 times the engine, 2 also checks the dead
// set. No second walk of the reference graph: marking can clear references.
#include "../core/core.h"
#include <bitset>

namespace {
int mode;
using SearchFn = void(__fastcall*)(void*, void*);
using CollectFn = void(__cdecl*)(unsigned, unsigned, int);
using MarkFn = void(__fastcall*)(void*, void*, unsigned, unsigned);
SearchFn search;
CollectFn collect;
struct Sample {
    int slots, first, visited, reached, dead, permanent = -1, differences;
    double old, mark, begin, total, full;
    bool checked;
};
Sample sample;
bool periodic;
constexpr int capacity = 1 << 20;
std::bitset<capacity> expected;

// The work list records every visited object, including the roots. Compare
// its complement with RF_Unreachable and then with the objects actually
// passed to ConditionalBeginDestroy, by index. Only the engine makes decisions.
void Check(void* list) {
    auto& s = sample;
    auto objects = ub::Global<void**>(0x204A344);
    auto reached = ub::At<void**>(list, 0);
    if (s.first < 0 || s.first > s.slots || s.slots > capacity || s.reached < 0 || s.reached > s.slots) return;
    expected.reset();
    s.permanent = 0;
    for (int i = 0; i < s.first; ++i) s.permanent += objects[i] != nullptr;
    for (int i = s.first; i < s.slots; ++i) expected[i] = objects[i] != nullptr;
    for (int i = 0; i < s.reached; ++i) {
        int index = ub::At<int>(reached[i], 4);
        if (index < 0 || index >= s.slots || objects[index] != reached[i]) ++s.differences;
        else expected[index] = false;
    }
    for (int i = s.first; i < s.slots; ++i) {
        bool dead = objects[i] && (ub::At<unsigned>(objects[i], 0xC) & 2);
        s.differences += dead != expected[i];
    }
    s.checked = true;
}

void __fastcall Mark(void* list, void* edx, unsigned a, unsigned b) {
    double start = ub::Now();
    ((MarkFn)0x1130FC0)(list, edx, a, b);
    sample.mark = ub::Now() - start;
    sample.slots = ub::Global<int>(0x204A348);
    sample.first = ub::Global<int>(0x204A310);
    sample.visited = ub::Global<int>(0x20500AC);
    sample.reached = ub::At<int>(list, 4);
    if (mode == 2) Check(list);
    sample.begin = ub::Now();
}
void __fastcall Begin(void* object, void* edx) {
    ++sample.dead;
    if (sample.checked) {
        int i = ub::At<int>(object, 4);
        if (i < 0 || i >= sample.slots || !expected[i]) ++sample.differences;
        else expected[i] = false;
    }
    ((SearchFn)0x11020F0)(object, edx);
}
void __cdecl Drain(int limited, float budget) {
    double start = ub::Now();
    ((void(__cdecl*)(int, float))0x112F9D0)(limited, budget);
    (sample.begin ? sample.full : sample.old) = ub::Now() - start;
}
void Report(double actors, double start) {
    auto& s = sample;
    if (s.checked) s.differences += (int)expected.count();
    if (s.differences || (mode == 2 && !s.checked))
        ub::Log("ERROR cleanup: %d differences, checked %d, engine result retained", s.differences, s.checked);
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof mem;
    GlobalMemoryStatusEx(&mem);
    ub::Log("cleanup: %s slots %d first %d permanent %d visited %d reached %d dead %d free %u MB checked %d diff %d | us old %.1f mark %.1f begin %.1f actors %.1f full %.1f total %.1f qpc %.9f",
        periodic ? "timer" : "other", s.slots, s.first, s.permanent, s.visited, s.reached, s.dead, (unsigned)(mem.ullAvailVirtual >> 20),
        s.checked, s.differences, s.old*1e6, s.mark*1e6, s.begin*1e6, actors*1e6, s.full*1e6, (s.total+actors)*1e6, start);
}
void __cdecl Collect(unsigned a, unsigned b, int full) {
    sample = {};
    double start = ub::Now();
    collect(a, b, full);
    double end = ub::Now();
    sample.total = end - start;
    if (sample.begin) sample.begin = end - sample.begin - sample.full;
    if (!periodic) Report(0, start);
}
void __fastcall Search(void* world, void* edx) {
    periodic = true;
    sample = {};
    double start = ub::Now();
    search(world, edx);
    double end = ub::Now();
    if (sample.total) Report(end - start - sample.total, start);
    periodic = false;
}
bool Early() {
    mode = ub::CfgInt("Harness", "Cleanup", 0);
    if (!mode) return false;
    return ub::HookFn(0xB54D80, (void*)Search, (void**)&search, "\x51\x57\x8B\xF9\x89\x7C\x24\x04", 8, "cleanup: timer")
        && ub::HookFn(0x11317A0, (void*)Collect, (void**)&collect, "\x6A\xFF\x68\x16\xC3\x9C\x01", 7, "cleanup: collect")
        && ub::PatchCall(0x113181A, 0x112F9D0, (void*)Drain, "cleanup: old purge")
        && ub::PatchCall(0x11319A8, 0x112F9D0, (void*)Drain, "cleanup: full purge")
        && ub::PatchCall(0x11318D5, 0x1130FC0, (void*)Mark, "cleanup: mark")
        && ub::PatchCall(0x113194E, 0x11020F0, (void*)Begin, "cleanup: begin");
}
} // namespace
UB_MODULE(cleanup, "HarnessCleanup", Early, nullptr, nullptr, nullptr);
