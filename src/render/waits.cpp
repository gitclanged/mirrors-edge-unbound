// The render thread must not stand still.
//
// 1. Visibility. Each frame the game asks the graphics card which objects were hidden behind others in the previous frame, and waits, spinning,
//    until every answer is there. When the card is a moment late, the whole frame is. Here a late answer is replaced by the object's answer from
//    one frame earlier, and never in two frames in a row, so an object can show up at most one frame later than in the original. Waiting then
//    clears all late answers at once. Drawing those objects instead cost 3 % (up to 200000 hidden objects in 5 s, where 4000 waits do).
// 2. The game asks "is the graphics device still there?" before every single draw call (ParanoidDeviceLostChecking, on by default). The end of
//    each frame checks that too, which is enough.
#include "../core/core.h"

namespace {
struct Seen { void* object; void* query; float lastVisible, lastChecked, share; };          // FPrimitiveOcclusionHistory
bool g_paranoid;
ub::Counter g_late, g_waited;

// Rule for reusing answers, kept apart for the test.
struct Reuse {
    // A new time stamp or a finished picture is a new frame. The stamp alone is not enough: after hours of play two short frames share one.
    // This is asked only when an answer is late, so the last late frame may be long ago. Only the one right before counts.
    float frame = -1; unsigned pictures = 0; bool now = false, before = false;
    bool Allowed(float f, unsigned p) { if (f != frame || p != pictures) { before = now && p - pictures <= 1; now = false; frame = f; pictures = p; } return !before; }
    void Used() { now = true; }
} g_reuse;

// A new object starts with share 0 and lastVisible 0, exactly like one that was measured and always hidden. A tiny lastVisible marks the
// measured one, so that a new object is drawn while its first answer is late. The game compares that time in whole seconds.
void Remember(Seen& s, uint32_t pixels) { if (!pixels && s.lastVisible == 0) s.lastVisible = 1e-6f; }
bool WasHidden(const Seen& s) { return s.share == 0 && s.lastVisible > 0; }

// This separate event limits frames in flight. Measure it without
// changing how often the game asks or when it may proceed.
using EventFn = void(__fastcall*)(void*, void*);
EventFn eventOriginal;
void __fastcall FrameEvent(void* rhi, void* edx) {
    auto& watch = ub::Shared().watch;
    if (watch.pictures.id.load(std::memory_order_relaxed) != GetCurrentThreadId()) return eventOriginal(rhi, edx);
    ub::slow::Scope step(watch.render, "D3D9 frame event");
    const double start = ub::Now();
    eventOriginal(rhi, edx);
    watch.eventUs.store(watch.eventUs.load(std::memory_order_relaxed) + unsigned((ub::Now() - start) * 1e6),
                        std::memory_order_relaxed);
}

using Result_t = int(__fastcall*)(void*, void*, void*, uint32_t*, int);
// `pixels` is the caller's own stack slot, the next one holds the time stamp of this frame.
int __fastcall Answer(void* rhi, Seen* s, void* query, uint32_t* pixels, int wait) {
    auto get = (Result_t)ub::VT(rhi, 0x94);
    if (get(rhi, nullptr, query, pixels, 0)) { Remember(*s, *pixels); return 1; }
    if (g_reuse.Allowed(*(float*)(pixels + 1), ub::Shared().presents)) { g_reuse.Used(); g_late += 1; *pixels = WasHidden(*s) ? 0 : 1000; return 1; }
    // In the menu a second late result can cost more than drawing the
    // entire skyline. Draw conservatively and let depth testing hide it.
    if (ub::Shared().cityMirrorFrame == ub::Shared().presents) { g_late += 1; *pixels = 1000; return 1; }
    g_waited += 1;
    ub::slow::Scope step(ub::Shared().watch.render, "visibility wait");
    const double started = ub::Now();
    int ok = get(rhi, nullptr, query, pixels, wait);
    auto& us = ub::Shared().visibilityUs;
    us.store(us.load(std::memory_order_relaxed) + unsigned((ub::Now() - started) * 1e6), std::memory_order_relaxed);
    if (ok) Remember(*s, *pixels);
    return ok;
}
// In place of "mov edx,[eax+94h] / call edx" in FSceneViewState::UpdateOcclusion. EDI = the object's record, the callee cleans the stack.
__declspec(naked) void AnswerThunk() { __asm { mov edx, edi } __asm { jmp Answer } }

void Ready() { if (g_paranoid) ub::Global<int>(0x1F7250C) = 0; }
void PostTick(float) {
    static double said; double now = ub::Now();
    if (now - said > 5) {
        static unsigned lastLate, lastWaited;
        const auto late = g_late.Since(lastLate), waited = g_waited.Since(lastWaited);
        if (late || waited) ub::Log("visibility: %u late answers replaced, %u waited for", late, waited);
        said = now;
    }
}
bool Early() {
    g_paranoid = ub::CfgBool("Render", "CheckDeviceOncePerFrame", true);
    ub::HookFn(0x18B4AA0, (void*)FrameEvent, (void**)&eventOriginal, "\x51\x56\x8B\xF1\x83\x7E\x18\x00\x74\x28", 10, "D3D9 frame event");
    if (!ub::CfgBool("Render", "NeverWaitForVisibility", true)) return true;
    uint8_t call[8] = { 0xE8, 0, 0, 0, 0, 0x90, 0x90, 0x90 }; uint32_t rel = (uint32_t)AnswerThunk - (0x103B6D6 + 5); memcpy(call + 1, &rel, 4);
    return ub::PatchBytes(0x103B6D6, call, "\x8B\x90\x94\x00\x00\x00\xFF\xD2", 8, "late visibility answers");
}
} // namespace
UB_MODULE(waits, "RenderWaits", Early, Ready, nullptr, PostTick);
