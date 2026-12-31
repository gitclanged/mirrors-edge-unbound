// Exercise the player recorder with a synthetic world. No engine or renderer required.
// link: user32.lib
#include "../src/core/core.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <initializer_list>

namespace ub {
alignas(8) static char data[0x60000];
template<class T> T& FakeGlobal(uintptr_t a) {
    assert(a >= 0x1FF0000 && a + sizeof(T) <= 0x2050000);
    return At<T>(data, a - 0x1FF0000);
}
static double clockTime;
double Now() {
    if (clockTime) return clockTime;
    LARGE_INTEGER q, f;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&q);
    return double(q.QuadPart) / f.QuadPart;
}
bool IsA(const void* object, const void* type) { return object && object == type; }
static unsigned logged;
static char first[1200];
void Log(const char* format, ...) {
    if (logged++) return;
    va_list args;
    va_start(args, format);
    vsnprintf(first, sizeof first, format, args);
    va_end(args);
}
}
#define Global FakeGlobal
#include "../src/core/slow_frames.cpp"
#include "../src/ui/close.cpp"
#undef Global

static HANDLE drawing, finish;
static DWORD WINAPI RenderMock(void*) {
    auto& w = ub::Shared().watch;
    w.pictures.Sample(w.ticks, w.window, ub::Now(), 0, true);
    Scope in(w.render, "D3D9 Present");
    SetEvent(drawing);
    WaitForSingleObject(finish, 5000);
    return 0;
}
static DWORD WINAPI OneReport(void*) { Drain(1); return 0; }
static LRESULT CALLBACK FakeWindow(HWND, UINT msg, WPARAM, LPARAM) {
    if (msg == WM_DEVICECHANGE) Sleep(500);
    return 17;
}

// Exercise the real procedure hook, sleeping writer and cycle counter.
// Use opaque handles here, without creating windows or sending messages.
static void LongMessage() {
    auto& w = ub::Shared().watch;
    const HWND window = reinterpret_cast<HWND>(1);
    w.window.game = window;
    drawing = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    finish = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    ub::clockTime = 0;
    HANDLE render = CreateThread(nullptr, 0, RenderMock, nullptr, 0, nullptr);
    assert(render && WaitForSingleObject(drawing, 3000) == WAIT_OBJECT_0);
    filter = {};
    ub::logged = published = 0;
    gameFrames.last = 0;
    Tick(0);
    w.ticks.front = true;
    oProc = FakeWindow;
    HANDLE writer = CreateThread(nullptr, 0, OneReport, nullptr, 0, nullptr);
    assert(writer);
    {
        Scope in(w.game, "message pump");
        assert(Proc(nullptr, WM_ACTIVATE, 0, 0) == 17); // different window
        assert(Proc(window, WM_MOUSEMOVE, 0, 0) == 17);
        assert(Proc(window, WM_KILLFOCUS, 0, 0) == 17);
        assert(Proc(window, WM_DISPLAYCHANGE, 0, 0) == 17);
        assert(Proc(window, WM_DEVICECHANGE, 0, 0) == 17);
        assert(!strcmp(w.game.load(), "message pump"));
    }
    Tick(0);
    SetEvent(finish);
    assert(WaitForSingleObject(render, 3000) == WAIT_OBJECT_0);
    assert(WaitForSingleObject(writer, 3000) == WAIT_OBJECT_0);
    for (HANDLE h : {writer, render, drawing, finish}) CloseHandle(h);
    const auto& span = reports[0].span;
    assert(published == 1 && ub::logged == 1 && span.ms >= 480);
    assert(span.gameCpu >= 0 && span.gameCpu < span.ms / 2);
    assert(span.renderCpu >= 0 && span.renderCpu < span.ms / 2);
    assert(!strstr(ub::first, "sampled +0 ms"));
    for (auto text : {"front 1->0", "messages 3 last WM_DEVICECHANGE", "game [WM_DEVICECHANGE]",
                      "render [D3D9 Present]", " menu", " paused", " first 5s"})
        assert(strstr(ub::first, text));
    puts(ub::first);
}

int main() {
    static History h;
    assert(!h.Sample(1));
    for (int i = 1; i <= 150000; ++i) h.Sample(1 + i * .0005);
    assert(h.next == 150000);
    double sum = 0;
    for (unsigned i = 0; i < 120000; ++i) sum += h.ms[(h.next - 1 - i) % _countof(h.ms)];
    assert(std::abs(sum - 60000) < .1);

    Filter gate;
    Level a{&h, 4.99f, 1}, b{&gate, 10, 1};
    assert(!gate.Accept(1, 60, 0, a));
    a.age = 5;
    assert(!gate.Accept(2, 60, 0, a));             // began before five seconds
    assert(!gate.Accept(3, 25, 25, a));
    assert(gate.Accept(4, 25.01f, 0, a));
    assert(!gate.Accept(4.999, 60, 0, a));
    assert(gate.Accept(5, 2, 60, a));             // render gap only
    assert(!gate.Accept(6, 60, 0, b));            // travel
    assert(!gate.Accept(7, 60, 0, {}));           // loading
    assert(!gate.Accept(8, 60, 0, b));
    b.age = 9;
    assert(!gate.Accept(9, 60, 0, b));            // reused address
    b.pawn = &h;
    assert(!gate.Accept(10, 60, 0, b));           // same world, respawn
    for (int context = 0; context < 3; ++context) {
        Level world{&h, context == 0 ? 1.f : 9.f, 1, nullptr, context == 1, context == 2};
        Filter separate;
        assert(!separate.Accept(1, 2, 0, world));
        assert(!separate.Accept(2, 150, 0, world));
        assert(separate.Accept(2.2, 150.1f, 0, world));
        assert(separate.Accept(2.4, 2, 507, world));
        assert(!separate.Accept(3, 500, 0, {}));
        assert(!separate.Accept(4, 500, 0, world));
    }
    assert(gate.Accept(11, 60, 0, b));
    assert(gate.Accept(11.5, 500, 0, b));
    assert(!gate.Accept(11.6, 60, 0, b));
    Interval measured{1, 500};
    Cycles begin{10, 20, 30}, end{1010, 520, 230};
    begin.Finish(end, measured, false);
    assert(measured.gameCpu == 250 && measured.renderCpu == 100);
    begin.Finish(end, measured, true);
    assert(measured.gameCpu == 100 && measured.renderCpu == 250);
    // Cache a recent reading, then force a fresh one when the opposite
    // thread has not published anything for four milliseconds.
    Watch clocks;
    clocks.window.game = reinterpret_cast<HWND>(1);
    clocks.pictures.Sample(clocks.ticks, clocks.window, 1, 0, true);
    clocks.ticks.Sample(clocks.pictures, clocks.window, 1.0025, 2, false);
    assert(clocks.ticks.lead == 2 && clocks.ticks.prior.other == clocks.pictures.cycles.load());
    assert(clocks.ticks.Sample(clocks.pictures, clocks.window, 1.505, 502.5f, false).peerLead == 2);
    assert(clocks.ticks.lead == 0);
    clocks.ticks.Sample(clocks.pictures, clocks.window, 1.506, 1, false);
    assert(clocks.ticks.lead == 0);
    CloseHandle(clocks.ticks.peer);
    CloseHandle(clocks.pictures.incoming.load());
    Watch watch;
    Sample sample;
    watch.ticks.began = ~0u - 99;
    assert(sample.Observe(watch, watch.ticks, 99) == 1 && !sample.age);
    assert(sample.Observe(watch, watch.ticks, 100) == 200 && sample.age == 200);
    for (unsigned msg : {WM_SETFOCUS, WM_KILLFOCUS, WM_ACTIVATEAPP, WM_ACTIVATE, WM_DEVICECHANGE,
                         WM_CAPTURECHANGED, WM_DISPLAYCHANGE, WM_SETTINGCHANGE, WM_SIZE}) assert(MessageName(msg));
    assert(!MessageName(WM_MOUSEMOVE));
    PresentTimes p;
    p.Begin({10,70}); p.Begin({80,2});
    assert(p.TakeGap().ms == 70 && !p.TakeGap().ms);
    unsigned prior = ~0u - 999;
    p.totalUs = prior;
    p.End(2000);
    assert(Since(p.totalUs, prior) == 2 && Since(p.totalUs, prior) == 0);

    using ub::At;
    using ub::FakeGlobal;
    static char world[0x190]{}, engine[0x460]{}, level[0x50]{}, info[0xD10]{}, package[0x40]{};
    static char pc[0x200]{}, lp[0x44]{}, entry[80]{};
    static void* actors[] = {info};
    static void* players[] = {lp};
    static char* names[] = {entry};
    memcpy(entry + 16, L"TestMap", sizeof L"TestMap");
    FakeGlobal<char**>(0x204E7D8) = names;
    FakeGlobal<unsigned>(0x204E7DC) = 1;
    FakeGlobal<void*>(0x1FFBCA4) = world;
    FakeGlobal<void*>(0x1FF8B20) = engine;
    At<void*>(world, 0x28) = package;
    At<void*>(world, 0x50) = level;
    At<void**>(level, 0x3C) = actors;
    At<int>(level, 0x40) = 1;
    At<unsigned>(info, 0x1D0) = 0x200;
    At<void*>(info, 0xCC4) = pc;
    At<float>(info, 0xC34) = 10;
    At<float>(info, 0xC2C) = 1;
    At<void**>(engine, 0x2BC) = players;
    At<int>(engine, 0x2C0) = 1;
    At<void*>(lp, 0x40) = pc;
    At<void*>(pc, 0x1C0) = pc;
    assert(Playing().info == info);
    FakeGlobal<int>(0x204A378) = 1; assert(!Playing().info); FakeGlobal<int>(0x204A378) = 0;
    At<void*>(info, 0xC54) = pc; assert(Playing().paused); At<void*>(info, 0xC54) = nullptr;
    At<int>(engine, 0x448) = 10; assert(!Playing().info); At<int>(engine, 0x448) = 0;
    At<int>(info, 0xD00) = 10; assert(!Playing().info); At<int>(info, 0xD00) = 0;

    wake = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    assert(wake);
    counts = [](int& flying, int& sprites) { flying = 12; sprites = 3456; };
    ub::Shared().watch.window.game = reinterpret_cast<HWND>(1);
    ub::clockTime = 1;
    Tick(0);
    auto& s = ub::Shared();
    s.frameCosts.dilation = .25f; s.frameCosts.engine = 50; s.frameCosts.mainWait = 35;
    s.frameCosts.gpuWait = 7; s.frameCosts.renderWait = 9;
    s.frameCosts.submitIdle = 23; s.frameCosts.queueIdle = 29; s.frameCosts.presents = 2;
    s.watch.eventUs = 19000;
    s.particleUs = 8000; s.collisionUs = 6000; s.visibilityUs = 4000;
    s.presentTimes.End(5000); s.presentTimes.Begin({1000,62});
    ub::clockTime = 1.06;
    Tick(0);
    assert(!s.frameCosts.engine && s.frameCosts.gpuWait == -1 && !s.presentTimes.TakeGap().ms);
    assert(s.frameCosts.queueIdle == -1 && s.frameCosts.submitIdle == -1 && s.frameCosts.presents == -1);
    assert(published == 1 && reports[0].ms == 60);
    for (int i = 1; i < 500; ++i) { ub::clockTime += 1; Tick(0); }
    assert(published == 200 && reports[1].collisions == 0 && reports[1].present == 0);
    // The writer was asleep through every event. One wake drains the entire batch.
    Drain(Filter::maxLines);
    assert(ub::logged == 200);
    for (auto field : {"60.00 ms", "TestMap x0.250", "game 50.00", "main wait 35.00", "updates 8.00", "collisions 6.00",
                       "flying 12", "sprites 3456", "render wait 9.00", "GPU wait 7.00", "visibility 4.00",
                       "Present 5.00", "gap 62.00", "submit idle 23.00, queue idle 29.00, presents 2, interval start 1000, D3D9 event 19.00"})
        assert(strstr(ub::first, field));
    puts(ub::first);
    menuClass = pc;
    At<void*>(pc, 0x1C0) = nullptr;
    At<void*>(info, 0xC54) = pc;
    At<float>(info, 0xC34) = 1;
    assert(Playing().info && Playing().menu && Playing().paused);
    LongMessage();
    menuClass = nullptr;
    At<void*>(pc, 0x1C0) = pc;
    At<void*>(info, 0xC54) = nullptr;
    At<float>(info, 0xC34) = 10;
    CloseHandle(wake);
    return 0;
}
