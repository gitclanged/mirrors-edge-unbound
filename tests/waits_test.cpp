#include "../src/render/waits.cpp"
#include <cstdio>
namespace ub {
ModuleReg::ModuleReg(Module*) {}
bool PatchBytes(uintptr_t, const void*, const void*, size_t, const char*) { return true; }
void Log(const char*, ...) {}
bool CfgBool(const char*, const char*, bool def) { return def; }
double testClock;
double Now() { return testClock; }
}
int fails; void Check(const char* what, bool ok) { if (!ok) { ++fails; printf("FAIL %s\n", what); } }
int waited, polls;
bool ready;
int __fastcall Late(void*, void*, void*, uint32_t* pixels, int wait) {
    ++polls;
    waited += wait;
    if (ready) *pixels = 17;
    return ready;
}
void __fastcall EventWait(void*,void*) {
    Check("recorder sees original wait", !strcmp(ub::Shared().watch.render.load(),"D3D9 frame event"));
    ub::testClock += .125;
}
void Event() {
    eventOriginal = EventWait;
    auto& watch = ub::Shared().watch;
    watch.pictures.id = GetCurrentThreadId();
    auto prior = watch.render.load();
    FrameEvent(nullptr,nullptr);
    Check("event time and caller restored", watch.eventUs==125000 && watch.render.load()==prior);
}
void MenuVisibility() {
    uintptr_t table[0x94 / 4 + 1]{};
    table[0x94 / 4] = (uintptr_t) &Late;
    auto rhi = table;
    struct { uint32_t pixels; float frame; } result{0, 7};
    Seen hidden{nullptr, nullptr, 1, 1, 0};
    auto query = [&] { return Answer(&rhi, &hidden, nullptr, &result.pixels, 1); };
    ub::Shared().presents = 1;
    Check("first late answer uses history", query() && result.pixels == 0);
    ub::Shared().cityMirrorFrame = ++ub::Shared().presents;
    Check("late skyline object drawn without a wait", query() && result.pixels && !waited);
    ++ub::Shared().presents;
    Check("ordinary history restored", query() && result.pixels == 0);
    ++ub::Shared().presents;
    Check("outside the skyline the next late query waits", !query() && waited == 1 && g_waited.n == 1);
    ready = true;
    Check("a real answer needs one poll", query() && result.pixels == 17 && waited == 1);
}
int main() {
    MenuVisibility();
    Event();
    Reuse r; Check("first late frame", r.Allowed(1.0f, 0)); r.Used(); Check("same frame, next object", r.Allowed(1.0f, 0)); Check("not twice in a row", !r.Allowed(1.1f, 0)); Check("still not", !r.Allowed(1.1f, 0));
    Check("again after a real one", r.Allowed(1.2f, 0)); Check("nothing was reused before", r.Allowed(1.3f, 0)); r.Used(); Check("after that", !r.Allowed(1.4f, 0)); Check("later", r.Allowed(2.0f, 0));
    Reuse p; Check("pause: first picture", p.Allowed(7.0f, 1)); p.Used(); Check("pause: the time stands still, the next picture is a new frame", !p.Allowed(7.0f, 2)); Check("pause: and the one after", p.Allowed(7.0f, 3));
    Reuse q; Check("late", q.Allowed(1, 10)); q.Used(); Check("late again much later: no wait", q.Allowed(2, 50)); q.Used(); Check("but not in the next frame", !q.Allowed(2.1f, 51));
    Seen fresh{}; Check("new object counts as visible", !WasHidden(fresh)); Remember(fresh, 0); Check("measured hidden", WasHidden(fresh));
    Seen seen{ nullptr, nullptr, 5, 5, .2f }; Check("visible stays visible", !WasHidden(seen)); seen.share = 0; Check("visible, then hidden", WasHidden(seen)); Remember(seen, 0); Check("time kept", seen.lastVisible == 5);
    Check("record size", sizeof(Seen) == 0x14);
    printf("waits: %d failures\n", fails); return fails != 0;
}
