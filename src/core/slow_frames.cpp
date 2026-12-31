// Always on, including player builds without the test harness or the overlay.
// Game thread snapshots plain values. Only the sleeping writer formats and logs.
#include "script.h"
#include "slow_frames.h"

namespace {
using namespace ub::slow;
using ub::At;
using ub::Global;

History gameFrames;
Filter filter;
struct Report {
    double at;
    float ms, gap, present, visibility, event, emitters, collisions, dilation;
    Costs cost;
    Interval span;
    bool menu, paused, early, picture;
    int flying, sprites;
    char map[64];
};
Report reports[Filter::maxLines];
std::atomic<unsigned> published{};
HANDLE wake;
void* menuClass;
void (*counts)(int&, int&);

// Only the writer reads and remembers the step names. Sleep until a
// boundary could be 200 ms old, then check that it is still the same one.
// Millisecond subtraction also works across the 32-bit timestamp wrap.
struct Sample {
    unsigned start{}, age{};
    const char *game{}, *render{};
    unsigned Observe(const Watch& w, const Clock& clock, unsigned now) {
        const unsigned from = clock.began.load(std::memory_order_acquire);
        if (!from || from == start) return 200;
        const unsigned elapsed = now - from;
        if (elapsed > 0x7fffffff) return 200;  // boundary advanced after reading the clock
        if (elapsed < 200) return 200 - elapsed;
        const auto g = w.game.load(std::memory_order_relaxed);
        const auto r = w.render.load(std::memory_order_relaxed);
        if (clock.began.load(std::memory_order_acquire) == from)
            *this = {from, elapsed, g, r};
        return 200;
    }
};

void Write(const Report& r, const Sample& sample) {
    const auto& c = r.cost;
    const auto& s = r.span;
    const auto* message = MessageName(s.message);
    const bool seen = sample.age && sample.start == s.start;
    ub::Log("slow frame: %.2f ms between ticks, %s x%.3f at %.6f%s%s%s, "
            "%s CPU game %.2f render %.2f, peer lead %u, front %d->%d, messages %u last %s, sampled +%u ms game [%s] render [%s], "
            "game %.2f (physics %.2f, main wait %.2f, effects finish %.2f), "
            "effects updates %.2f, collisions %.2f, skipped %d, kept %d, flying %d, sprites %d, render wait %.2f, "
            "GPU wait %.2f, visibility %.2f, GPU queue %.2f, Present %.2f, driver present %.2f, long present gap %.2f, "
            "limit %.2f, late %.2f, input %.2f, flush %.2f, acquire front %.2f, Anti-Lag %.2f, marker %.2f, release %.2f, acquire %.2f, submit %.2f, "
            "submit idle %.2f, queue idle %.2f, presents %d, interval start %u, D3D9 event %.2f",
            r.ms, r.map, r.dilation, r.at, r.menu ? " menu" : "", r.paused ? " paused" : "", r.early ? " first 5s" : "",
            r.picture ? "picture" : "tick", s.gameCpu, s.renderCpu, s.peerLead, int(s.frontFrom), int(s.frontTo), s.count,
            message ? message : "-", seen ? sample.age : 0, seen ? sample.game : "-", seen ? sample.render : "-",
            c.engine, c.physics, c.mainWait, c.finishEffects, r.emitters, r.collisions,
            c.skipped, c.kept, r.flying, r.sprites, c.renderWait, c.gpuWait, r.visibility, c.gpuQueue, r.present,
            c.driverPresent, r.gap, c.limit, c.late, c.input, c.flush, c.acquireFront, c.antiLag, c.marker, c.release, c.acquire, c.submit,
            c.submitIdle, c.queueIdle, c.presents, s.start, r.event);
}

void Drain(unsigned limit) {
    Sample ticks, pictures;
    const auto& w = ub::Shared().watch;
    for (unsigned i = 0; i < limit;) {
        while (i < published.load(std::memory_order_acquire) && i < limit) {
            const auto& report = reports[i++];
            Write(report, report.picture ? pictures : ticks);
        }
        if (i == limit) break;
        const unsigned now = Stamp(ub::Now());
        const unsigned game = ticks.Observe(w, w.ticks, now);
        const unsigned render = pictures.Observe(w, w.pictures, now);
        if (WaitForSingleObject(wake, game < render ? game : render) == WAIT_FAILED) break;
    }
}

DWORD WINAPI Writer(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    Drain(Filter::maxLines);
    return 0;
}

// Keep menu and paused worlds distinguishable from loading and travel.
// The engine can replace the world inside a tick. Check both endpoints.
Level Playing() {
    auto w = Global<void*>(0x1FFBCA4), e = Global<void*>(0x1FF8B20);
    if (!w || !e || Global<int>(0x204A378) || Global<int>(0x1FFB250) || Global<int>(0x1FFBCA8) ||
        At<int>(w,0x188) || At<int>(e,0x448) > 1 || (At<unsigned>(e,0x454) & 1)) return {};
    auto l = At<void*>(w,0x50);
    auto a = l && At<int>(l,0x40) > 0 ? At<void**>(l,0x3C) : nullptr;
    auto info = a ? a[0] : nullptr;
    if (!info || (At<unsigned>(info,0x1D0) & 0x182300) != 0x200 ||
        At<int>(info,0xD00) > 1) return {}; // NextURL
    auto game = At<void*>(info,0xCC4);
    if (!game) return {};
    const bool menu = menuClass && ub::IsA(game, menuClass);
    const bool paused = At<void*>(info,0xC54) != nullptr;
    auto players = At<int>(e,0x2C0) > 0 ? At<void**>(e,0x2BC) : nullptr;
    auto pc = players && *players ? At<void*>(*players,0x40) : nullptr;
    auto pawn = pc ? At<void*>(pc,0x1C0) : nullptr;
    if (!pawn && !menu && !paused) return {};
    return {info, At<float>(info,0xC34), At<float>(info,0xC2C), pawn, menu, paused};
}

// Read just the package name, on the game thread. No object walk or
// formatting in the log thread, which may wake up in a different world.
void Map(char (&out)[64]) {
    auto world = Global<void*>(0x1FFBCA4);
    auto package = At<void*>(world,0x28);
    unsigned index = package ? At<unsigned>(package,0x2C) : ~0u;
    auto names = Global<char**>(0x204E7D8);
    auto entry = names && index < Global<unsigned>(0x204E7DC) ? names[index] : nullptr;
    auto name = entry ? reinterpret_cast<const wchar_t*>(entry + 16) : L"?";
    unsigned i = 0;
    for (; i + 1 < sizeof out && name[i]; ++i) out[i] = name[i] >= 32 && name[i] < 127 ? char(name[i]) : '?';
    out[i] = 0;
}

void Tick(float) {
    const double now = ub::Now();
    const float ms = gameFrames.Sample(now);
    auto& state = ub::Shared();
    auto& w = state.watch;
    const auto tick = w.ticks.Sample(w.pictures, w.window, now, ms, false);
    const Costs cost = state.frameCosts;
    state.frameCosts = {};
    static unsigned lastPresent, lastCollisions, lastVisibility, lastEmitters, lastEvent;
    const float present = Since(state.presentTimes.totalUs, lastPresent);
    const float visibility = Since(state.visibilityUs, lastVisibility);
    const float event = Since(w.eventUs, lastEvent);
    auto gap = state.presentTimes.TakeGap();
    const float emitters = Since(state.particleUs, lastEmitters);
    const float collisions = Since(state.collisionUs, lastCollisions);
    const Level current = Playing();
    const Level prior = filter.prior;
    // Present may report the same stall one tick later, or a gap that
    // began during travel. Do not count either as a new slow picture.
    static unsigned validFrom;
    if (!prior.info || prior.info != current.info || current.age < prior.age)
        validFrom = Stamp(now);
    if (gap.ms && int(gap.start - validFrom) < 0) gap = {};
    if (!wake || !filter.Accept(now, ms, gap.ms, current)) return;
    if (ms > 150) validFrom = Stamp(now);
    auto& r = reports[filter.lines - 1];
    const bool picture = gap.ms > ms;
    r = {now, ms, gap.ms, present, visibility, event, emitters, collisions, cost.dilation > 0 ? cost.dilation : current.dilation, cost,
         picture ? gap : tick, prior.menu || current.menu, prior.paused || current.paused, prior.age < 5, picture, -1, -1, {}};
    Map(r.map);
    if (counts) counts(r.flying, r.sprites);
    published.store(filter.lines, std::memory_order_release);
    SetEvent(wake);
}

void Ready() {
    menuClass = ub::FindObject("Class", "TdGame.TdMenuGameInfo");
    counts = reinterpret_cast<decltype(counts)>(ub::Want("FlyingPieces"));
    wake = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    HANDLE thread = wake ? CreateThread(nullptr, 0, Writer, nullptr, 0, nullptr) : nullptr;
    if (thread) CloseHandle(thread);
    else {
        if (wake) CloseHandle(wake);
        wake = nullptr;
        ub::Log("slow frames: could not start log writer");
    }
}
}
UB_MODULE(slow_frames, "SlowFrames", nullptr, Ready, Tick, nullptr);
