// link: user32.lib gdi32.lib
// Offline panel test. All example readings (including build/counter.bmp) are synthetic.
#include "../src/ui/counter.cpp"
#include "../tools/cards/flight.h"
#include <chrono>
#include <cmath>
#include <vector>

static double real;
static float testClock;
static const char *recordPath = "", *note = "";
static bool enabled, detail;
namespace ub {
int DebrisPieces() { return 73; }
static bool glass = true;
void* Want(const char* name) { return glass && !strcmp(name, "DebrisPieces") ? (void*)DebrisPieces : nullptr; }
double Now() {
    if (real) return real;
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool CfgBool(const char*, const char* key, bool) { return !strcmp(key, "Detail") ? detail : enabled; }
void CfgStr(const char* section, const char* key, const char* def, char* out, size_t cap) {
    if (!strcmp(section, "Harness") && !strcmp(key, "CounterLog")) def = recordPath;
    if (!strcmp(section, "Overlay") && !strcmp(key, "Note")) def = note;
    strcpy_s(out, cap, def);
}
}
using namespace panel;
static int checks, fails;
static void Check(bool ok, const char* name) {
    ++checks;
    if (!ok) { ++fails; printf("FAIL %s\n", name); }
}
static void Near(double got, double want, const char* name) {
    if (std::abs(got - want) > .0001) printf("got %.7f expected %.7f\n", got, want);
    Check(std::abs(got - want) <= .0001, name);
}

// No D3D runtime or window. Only the IUnknown prefix is used to release cached surfaces.
static int releases;
struct MockResource : IUnknown {
    HRESULT WINAPI QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    ULONG WINAPI AddRef() override { return 1; }
    ULONG WINAPI Release() override { ++releases; return 0; }
};
static HRESULT WINAPI PreviousReset(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*) {
    Check(releases == 3 && !g_cache.device, "both targets and staging released before reset");
    return D3DERR_DEVICELOST;
}
static HRESULT WINAPI OtherReset(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*) { return S_OK; }
static void ResetTest() {
    MockResource resource;
    uintptr_t vt1[17]{}, vt2[17]{};
    uintptr_t a = (uintptr_t)vt1, b = (uintptr_t)vt2;
    g_chains[0] = {a, PreviousReset};
    g_chains[1] = {b, OtherReset};
    g_cache.device = (IDirect3DDevice9*)&a;
    g_cache.system = g_cache.front = g_cache.back = (IDirect3DSurface9*)&resource;
    Check(Reset((IDirect3DDevice9*)&b, nullptr) == S_OK && !releases, "other device keeps its own chain");
    Check(Reset((IDirect3DDevice9*)&a, nullptr) == D3DERR_DEVICELOST, "reset result propagated");
    Check(Reset((IDirect3DDevice9*)&a, nullptr) == D3DERR_DEVICELOST && releases == 3, "no double release");
    g_chains[0] = g_chains[1] = {};
}

static void Stats() {
    static History h;
    Reading r{};
    h.Start(10, UINT_MAX - 2);
    Check(!h.Sample(10.125, 0, 0, r), "wait a quarter second");
    Check(h.Sample(10.25, 13, 73, r), "sample at boundary");
    Near(r.fps, 8, "average FPS");
    Near(r.frame, 125, "average frame interval");
    Near(r.steps, 64, "tick counter independent of presents, unsigned wrap");
    Check(r.pieces == 73, "piece snapshot");
    Near(r.low, 8, "short history low");
    Near(r.rare, 8, "short history rare");

    float list[2000];
    std::fill_n(list, 2000, 1.f);
    list[2] = 16; list[34] = 4; list[100] = 2;
    Near(Low(list, 2000, 100), 20000. / 39, "worst twenty mean");
    Near(Low(list, 2000, 1000), 100, "worst two mean");

    // Exact binary intervals. 10 seconds at 1024 Hz except for one early 11/1024 s hitch.
    h.Start(0, 0);
    for (int i = 11; i <= 10 * 1024; ++i) h.Sample(i / 1024., i, 0, r);
    Near(r.low, 1024, "hitch left two second window");
    Near(r.rare, 512, "ten second low still includes hitch");
    Near(r.slowest, 11000. / 1024, "slowest over ten seconds");
    for (int i = 10 * 1024 + 1; i <= 11 * 1024; ++i) h.Sample(i / 1024., i, 0, r);
    Near(r.rare, 1024, "hitch expired");
    Near(r.slowest, 1000. / 1024, "slowest expired");
    h.Start(0, 0);
    h.Sample(.0625, 4, 0, r); h.Sample(.25, 14, 0, r);
    Near(r.graph[Samples-1], 187.5, "graph newest right");
    Near(r.graph[Samples-2], 62.5, "graph order");
    Near(r.graph[Samples-3], 0, "reset clears old graph");

    g_switch.store(1);
    testClock = .5f; g_clock = [] { return testClock; };
    CountTick(0); Check(g_game.load() < kLevelStart, "the first second of a level is not counted"); testClock = 1.5f;
    CountTick(0); Check(g_game.load() >= kLevelStart, "after it everything is");
    Check(g_steps.n == 2 && g_pieces == 73, "PreTick samples game data");
    g_switch.store(0);
    CountTick(0);
    Check(g_steps.n == 2, "nothing counted when disabled");

    h.Start(0, 0);
    double now = 0, elapsed = 0, peak = 0;
    int runs = 0;
    unsigned random = 17;
    for (int i = 0; i < 13000; ++i) {
        random = random * 1664525 + 1013904223;
        now += (.9 + (random >> 16) / 327680.) / 650;
        double begin = ub::Now();
        if (h.Sample(now, i, 0, r) && now > 10) {
            double dt = ub::Now() - begin;
            peak = std::max(peak, dt);
            elapsed += dt;
            ++runs;
        }
    }
    printf("650 Hz stats: %.2f us/refresh, %.2f us peak (%d samples)\n", elapsed * 1e6 / runs, peak * 1e6, runs);
}

static void Packing() {
    for (auto f : {D3DFMT_X8R8G8B8, D3DFMT_A8R8G8B8}) {
        Check(PixelSize(f) == 4 && Pack(f, 0x123456) == 0xFF123456, "opaque BGRA8");
    }
    Check(Pack(D3DFMT_A2B10G10R10, 0xFF8000) == (3u << 30 | 514u << 10 | 1023u), "RGB10A2");
    Check(Pack(D3DFMT_A2R10G10B10, 0xFF8000) == (3u << 30 | 1023u << 20 | 514u << 10), "BGR10A2");
    Check(Pack(D3DFMT_A16B16G16R16F, 0xFF8000) == 0x3C00000038043C00ull, "FP16 channel order, normalized red green alpha");
    Check(Pack(D3DFMT_A16B16G16R16F, 0x0000FF) == 0x3C003C0000000000ull, "FP16 blue");
    Check(PixelSize(D3DFMT_UNKNOWN) == 0, "unsupported format");
    for (unsigned c = 1; c <= 255; ++c) {
        int half = Half(c);
        double v = ldexp(1. + (half & 1023) / 1024., (half >> 10) - 15);
        Check(v <= 1 && std::abs(v - c / 255.) <= 1. / 4096, "bounded normalized half");
    }
}

static Reading Example() {
    Reading r{651.7, 1.534, 484.6, 208.8, 9.476, 652, 3782};
    for (int i = 0; i < Samples; ++i) r.graph[i] = 1.2f + (i * 7 % 13) * .06f;
    r.graph[22] = 6; r.graph[69] = 9.476f; r.graph[162] = 4;
    return r;
}
static void Formatting() {
    Reading r = Example();
    Numbers n;
    n.Format(r);
    const char* expected[] = {"652", "485", "209", "1.53", "9.48", "652", "(10.5x)", "3782"};
    for (int i = 0; i < Fields; ++i) Check(!strcmp(n.value[i], expected[i]), "rounded values");
    r.steps = 62; r.fps = 12345; r.frame = 10; r.pieces = -1;
    n.Format(r);
    Check(!strcmp(n.value[Multiple], "(1.0x)") && !strcmp(n.value[Frame], "10.00"), "trailing zeros");
    Check(!strcmp(n.value[Fps], "12345") && !strcmp(n.value[Pieces], "--"), "no clamp or fabricated count");
}

static void LayoutTest(int w, int h, bool center, bool title, bool wide = false, bool footer = false) {
    Layout l;
    l.Set(w, h, center, title, wide, footer);
    Check(l.x >= 0 && l.y >= 0 && l.x + l.w <= w && l.y + l.h <= h, "on screen");
    Check(center ? l.x * 2 + l.w == w : l.x + l.w == w - l.y, "position");
    std::vector<RECT> boxes{l.plot};
    for (RECT b : l.field) boxes.push_back(b);
    for (int i = title ? Title : Picture; i < (footer ? Labels : Note); ++i) boxes.push_back(l.label[i]);
    for (RECT b : l.rules) boxes.push_back(b);
    for (size_t i = 0; i < boxes.size(); ++i) {
        RECT b = boxes[i];
        Check(!IsRectEmpty(&b) && b.left >= 0 && b.top >= 0 && b.right <= l.w && b.bottom <= l.h, "within panel");
        for (size_t j = 0; j < i; ++j) {
            RECT overlap;
            Check(!IntersectRect(&overlap, &b, &boxes[j]), "no overlap");
        }
    }
}

// A long title gets its own line and is never cut off. The unused field stays empty.
static void LongTitle(int w, int h) {
    LayoutTest(w, h, true, true, true);
    Atlas shortOne, longOne;
    const char* title = "FRAMERATE INDEPENDENCE + UNHOBBLEX";
    Check(shortOne.Make(w, h, true, "UNBOUND", false, D3DFMT_A8R8G8B8) && longOne.Make(w, h, true, title, false, D3DFMT_A8R8G8B8, false), "titles");
    Check(longOne.l.h > shortOne.l.h && longOne.l.w == shortOne.l.w, "long title on its own line");
    auto accent = [](const Atlas& a, RECT r) { int n = 0; for (int y = r.top; y < r.bottom; ++y) for (int x = r.left; x < r.right; ++x) n += ((unsigned*)a.data.get())[y * a.stride + x] != Pack(D3DFMT_A8R8G8B8, Background); return n; };
    RECT t = longOne.l.label[Title], edge{t.right - 4, t.top, t.right, t.bottom};
    Check(accent(longOne, t) > 500 && accent(longOne, edge) == 0, "long title fits");
    Check(accent(longOne, longOne.l.label[Debris]) == 0 && accent(shortOne, shortOne.l.label[Debris]) > 0, "no label for a number that is not there");
}

static void Save(int w, int h, const Layout& l, const unsigned char* pixels, int pitch) {
    std::vector<unsigned> picture(w * h, 0xFF81909E);
    for (int y = 0; y < l.h; ++y)
        memcpy(&picture[(l.y + y) * w + l.x], pixels + y * pitch, l.w * 4);
    BITMAPINFOHEADER info{sizeof info, w, -h, 1, 32, BI_RGB};
    BITMAPFILEHEADER file{};
    file.bfType = 0x4D42;
    file.bfOffBits = sizeof file + sizeof info;
    file.bfSize = file.bfOffBits + w * h * 4;
    FILE* out = fopen("build/counter.bmp", "wb");
    Check(out != nullptr, "open preview");
    if (!out) return;
    fwrite(&file, sizeof file, 1, out);
    fwrite(&info, sizeof info, 1, out);
    Check(fwrite(picture.data(), 4, w*h, out) == picture.size(), "write preview");
    fclose(out);
}

static void Render(int w, int h, D3DFORMAT f) {
    Atlas atlas{};
    double start = ub::Now();
    bool ok = atlas.Make(w, h, true, "UNBOUND", true, f);
    double init = ub::Now() - start;
    Check(ok, "make atlas");
    if (!ok) return;
    auto& l = atlas.l;
    Numbers n; Reading r = Example(); n.Format(r);
    for (int i = 0; i < Fields; ++i) {
        const Face& a = atlas.face[atlas.Fit(i, n.value[i])];
        Check(a.Width(n.value[i]) <= l.field[i].right - l.field[i].left, "digits fit");
        Check(a.Width("1111") == a.Width("8902"), "tabular");
    }
    int pitch = l.w * atlas.bytes + 16;
    std::vector<unsigned char> all(pitch * l.h, 0xCC), bands(all);
    atlas.Compose(all.data(), pitch, 0, l.h, n, r);
    if (h == 1440 && f == D3DFMT_X8R8G8B8) Save(w, h, l, all.data(), pitch);
    int band = 128 * 1024 / (l.w * atlas.bytes);
    auto compose = [&]() {
        for (int y = 0; y < l.h; y += band)
            atlas.Compose(&bands[y * pitch], pitch, y, std::min(y + band, l.h), n, r);
    };
    compose();
    Check(bands == all, "bands equal whole rendering");
    bool intact = true;
    for (int y = 0; y < l.h; ++y) for (int i = pitch - 16; i < pitch; ++i)
        intact &= all[y * pitch + i] == 0xCC;
    Check(intact, "pitch padding intact");
    auto pixel = [&](int x, int y) {
        uint64_t v = 0;
        memcpy(&v, &all[y * pitch + x * atlas.bytes], atlas.bytes);
        return v;
    };
    Check(pixel(l.plot.left, (l.plot.top + l.plot.bottom) / 2) == Pack(f, 0x698699), "16 ms line");
    int tallest = l.plot.left + 69 * (l.plot.right - l.plot.left) / Samples;
    Check(pixel(tallest, l.plot.bottom - 1) == Pack(f, 0x1C656F), "bar below the peak");
    Check(pixel(tallest, l.plot.bottom - (int)std::lround((l.plot.bottom - l.plot.top) * 9.476 / 32)) == Pack(f, Accent), "peak height");
    Check(pixel(l.w / 2, 0) == Pack(f, Accent), "packed accent");
    for (int i = 0; i < Samples; ++i) r.graph[i] = (float)(i % 42);
    double elapsed = 0;
    constexpr int runs = 48;
    std::vector<double> times;
    times.reserve(runs * ((l.h + band - 1) / band));
    for (int k = 0; k < runs; ++k) {
        r.fps += 7;
        double t = ub::Now();
        n.Format(r);
        for (int y = 0; y < l.h; y += band) {
            double begin = ub::Now();
            atlas.Compose(&bands[y * pitch], pitch, y, std::min(y + band, l.h), n, r);
            times.push_back(ub::Now() - begin);
        }
        elapsed += ub::Now() - t;
    }
    std::sort(times.begin(), times.end());
    printf("%dp format %d, %dx%d: %.2f ms setup, %.2f us/update, band p99 %.2f us, peak %.2f us\n",
           h, f, l.w, l.h, init * 1e3, elapsed * 1e6 / runs, times[times.size()*99/100] * 1e6, times.back() * 1e6);
}

static void Footer(int h) {
    int w = h * 16 / 9;
    LayoutTest(w, h, true, true, true, true);
    Atlas plain, empty, marked;
    constexpr auto f = D3DFMT_X8R8G8B8;
    if (!plain.Make(w, h, true, "UNBOUND", true, f) || !empty.Make(w, h, true, "UNBOUND", true, f, true, "")
        || !marked.Make(w, h, true, "UNBOUND", true, f, true, g_note)) { Check(false, "note atlas"); return; }
    const auto& l = plain.l;
    Check(l.h == MulDiv(332, h, 1440) && IsRectEmpty(&l.label[Note]), "no footer space by default");
    Check(l.w == empty.l.w && l.h == empty.l.h && l.w == marked.l.w && l.h < marked.l.h, "only the note adds height");
    Numbers n; Reading r = Example(); n.Format(r);
    std::vector<unsigned> original(l.w * l.h), blank(original), withNote(l.w * marked.l.h);
    plain.Compose(original.data(), l.w * 4, 0, l.h, n, r);
    empty.Compose(blank.data(), l.w * 4, 0, l.h, n, r);
    marked.Compose(withNote.data(), l.w * 4, 0, marked.l.h, n, r);
    Check(original == blank, "empty note preserves every pixel");
    RECT b = marked.l.label[Note];
    int ink = 0, lines = 0;
    for (int y = b.top; y < b.bottom; ++y) {
        int before = ink;
        for (int x = b.left; x < b.right; ++x) ink += withNote[y * l.w + x] != Pack(f, Background);
        lines += ink > before;
    }
    Check(ink > 300 && lines >= 12, "readable note under the graph");
    printf("%dp note: %d ink rows, %d pixels\n", h, lines, ink);
}

static void Flight() {
    ub::glass = false;
    Early(); Ready();
    Check(!g_countsPieces && !g_countPieces, "no piece count without Glass");
    ub::glass = true;
    Early(); Ready();
    Check(g_countsPieces && g_countPieces() == 73, "piece count with Glass");
    Check(!g_recorder && !ub::Shared().onPresent && !counter_module.preTick, "no harness work by default");
    static int callbacks;
    ub::Shared().onPresent = [](IDirect3DDevice9*, bool) { ++callbacks; };
    recordPath = "build/counter_test.csv";
    Early();
    Check(!g_recorder && counter_module.preTick && !ub::WantsCounter(), "hidden logging configured before Ready");
    Ready();
    if (!g_recorder) { Check(false, "start recording"); return; }
    std::vector<FlightRow> original;
    for (int i = 0; i <= 3120; ++i) {
        if (i == 1560) {
            g_detail = true;
            g_switch.store(1);
        }
        testClock = i / 240.f;
        real = 123456.7891234567 + i / 240. + (i % 7) * .000031;
        if (i % 11 == 0) CountTick(0);
        CountTick(0);
        g_pieces = i % 83;
        ub::Shared().onPresent(nullptr, false);
        ub::Shared().onPresent(nullptr, true);
        original.push_back({real, testClock, g_steps.n.load(), i % 83});
    }
    Check(callbacks == 2 * (int)original.size(), "chain before and after Present");
    // No explicit flush or shutdown. The worker must publish the partial last block while idle.
    std::vector<FlightRow> disk;
    for (int attempt = 0; attempt < 40; ++attempt) {
        Sleep(10);
        disk.clear();
        if (ReadFlight(recordPath, disk) && disk.size() == original.size()) break;
    }
    Check(disk.size() == original.size(), "all rows flushed including partial block");
    for (size_t i = 0; i < std::min(disk.size(), original.size()); ++i) {
        auto a = disk[i], b = original[i];
        Check(a.at == b.at && a.game == b.game && a.steps == b.steps && a.pieces == b.pieces, "round trip every field exactly");
    }
    printf("Flight: %zu rows, %d Present callbacks\n", disk.size(), callbacks);
    real = 0;
    note = "same flight, measured without recording";
    detail = true; Early();
    Footer(1080); Footer(1440);
}

static void Cards() {
    for (unsigned hz : {62u, 600u}) {
        std::vector<FlightRow> rows;
        // Exactly four seconds of game time. Insert two hitches in the faster run.
        for (unsigned i = 0; i <= hz*4; ++i) {
            double delay = hz == 62 ? 0 : (i >= 100 ? .016 : 0) + (i >= 1900 ? .008 : 0);
            rows.push_back({10. + double(i)/hz + delay, 1 + float(i)/hz, 2*i, int(i)});
        }
        Timeline live{rows};
        Check(!live.Advance(1.23) && live.reading.fps < 0, "no future refresh before the cut");
        if (hz == 62) {
            live.Advance(2);
            Near(live.reading.fps, 62, "stock FPS");
            Near(live.reading.steps, 124, "stock double steps");
            Near(live.reading.low, 62, "stock low");
            Near(live.reading.rare, 62, "stock rare");
            Near(live.reading.slowest, 1000./62, "stock slowest");
        } else {
            // First quarter-second refresh is at row 141 (141/600 + .016).
            Check(live.Advance(1.25), "cut includes first refresh");
            Near(live.reading.fps, 141 / .251, "cut FPS");
            Near(live.reading.steps, 282 / .251, "cut steps");
            Near(live.reading.frame, 251./141, "cut frame time");
            Near(live.reading.low, 1000 / (16 + 1000./hz), "cut 1% low");
            Near(live.reading.graph[Samples-42], 16 + 1000./hz, "cut graph hitch");
            Check(live.reading.pieces == 141 && live.next == 151, "cut pieces and last consumed row");
            live.Advance(5);
            Near(live.reading.slowest, 16 + 1000./hz, "10s still includes first hitch");
            Near(live.reading.low, 1000 / (1000./hz + 8./11), "2s only includes second hitch");
        }
        auto r = Results(rows, "test", 1, 5);
        Check(r.frames == 4*hz, "complete intervals only");
        Near(r.seconds, hz == 62 ? 4. : 4.024, "total length");
        Near(r.fps, hz == 62 ? 62. : 2400/4.024, "whole average");
        Near(r.low, hz == 62 ? 62. : 1000 / (1000./hz + 24./24), "whole low");
        Near(r.rare, hz == 62 ? 62. : 1000 / (1000./hz + 24./2), "whole rare");
        Near(r.slowest, 1000./hz + (hz == 62 ? 0 : 16), "whole slowest");
        printf("Cards %u Hz: %.3f FPS, %.3f / %.3f lows, %.3f ms slowest, %zu frames, %.3f s\n",
               hz, r.fps, r.low, r.rare, r.slowest, r.frames, r.seconds);
    }
}

int main() {
    Early(); Ready();
    g_last = g_since = 1;
    ub::resumeCounter();
    Check(!g_last && !g_since, "photo time excluded from next counter sample");

    // panels 1: RestartClock clears compact counter sample history, frame count, and stale FPS/1% low.
    {
        RestartClock();
        double t = 10.0;
        Check(!SampleCompact(t), "compact waits for first quarter-second sample");
        // Record 40 frames at 100 FPS plus one 100 ms hitch before pause -> low drops to 10 FPS.
        for (int i = 0; i < 40; ++i) {
            t += (i == 10) ? 0.100 : 0.010;
            SampleCompact(t);
        }
        Check(g_compactReady && g_fps > 0 && g_low <= 15, "pre-pause hitch lowers compact 1% low");
        ub::resumeCounter();
        Check(!g_last && !g_since && !g_n && !g_frames && !g_fps && !g_low && !g_compactReady,
              "resume resets compact samples and stale readings");
        // Resume at steady 200 FPS (5 ms frames): old 100 ms hitch must not carry over into 1% low.
        t = 50.0;
        Check(!SampleCompact(t), "first post-resume frame starts fresh window");
        for (int i = 0; i < 60; ++i) {
            t += 0.005;
            SampleCompact(t);
        }
        Check(g_compactReady && g_fps == 200 && g_low == 200, "post-resume compact 1% low excludes pre-pause hitch");
        RestartClock();
    }

    Stats(); Packing(); Formatting(); ResetTest();

    // panels 2 & 3: 640x480 detailed counter layout, Make/MakeGame rendering, and >=257-char caption truncation.
    for (bool center : {false, true})
        for (bool title : {false, true})
            for (bool wide : {false, title})
                for (bool footer : {false, true})
                    LayoutTest(640, 480, center, title, wide, footer);
    Render(640, 480, D3DFMT_X8R8G8B8);
    {
        Atlas game480{};
        Check(game480.MakeGame(640, 480, false, "UNBOUND", false, true, "480p", panel::game::Typeface(), D3DFMT_X8R8G8B8),
              "640x480 MakeGame succeeds");
        Check(game480.l.w == 220, "640x480 panel width is 220");
        Numbers n; Reading r = Example(); n.Format(r);
        std::vector<unsigned> pixels(game480.l.w * game480.l.h);
        game480.Compose(pixels.data(), game480.l.w * 4, 0, game480.l.h, n, r);

        // 400 narrow '.' chars exceed span at 400 chars while 258 '.' + "..." fit inside span (previously overflowed shortened[260]).
        std::string longDots(400, '.');
        Atlas longCap{};
        Check(longCap.MakeGame(2560, 1440, false, longDots.c_str(), true, true, longDots.c_str(),
                               panel::game::Typeface(), D3DFMT_X8R8G8B8),
              "long >=257-char title and note truncate safely with ellipsis");
    }

    for (int h : {720, 1080, 1440, 2160}) {
        int w = h * 16 / 9;
        for (bool center : {false, true}) for (bool title : {false, true}) LayoutTest(w, h, center, title);
        LongTitle(w, h);
        Render(w, h, D3DFMT_X8R8G8B8);
        Render(w, h, D3DFMT_A16B16G16R16F);
    }
    Render(2560, 1440, D3DFMT_A2B10G10R10);
    Render(2560, 1440, D3DFMT_A2R10G10B10);
    Render(2560, 1440, D3DFMT_A8R8G8B8);
    Flight(); Cards();
    printf("%d checks, %d failures\n", checks, fails);
    return fails != 0;
}
