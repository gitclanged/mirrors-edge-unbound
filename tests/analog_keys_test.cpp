// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW user32.lib
// Unit tests for Wooting analog-key decoders (V2 FF53, V1 FF54), 0.06..0.75 shaping, binding pass counts & <250 ns Pre benchmark,
// WM_DEVICECHANGE list notification, 30 ms digital fallback, and lost-release recovery (unplug, sleep, focus loss & return).
#include "../src/core/script.h"
#include "../src/input/analog_keys.h"
#include "../src/input/sony.h"
#include <dbt.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <initializer_list>
#include <string>
#include <vector>

#pragma bss_seg(".game")
static char g_gameAddresses[0x2100000];
#pragma bss_seg()

static void StopXInputPoll(DWORD);
static FARPROC WINAPI FakeXInputExport(HMODULE, LPCSTR);
static double g_fakeNow = 10.0;

#define Early AkEarly
#define Ready AkReady
#define Pre AkPre
#define g_kbVid g_akKbVid
#define g_kbVids g_akKbVids
#include "../src/input/analog_keys.cpp"
#undef g_kbVids
#undef g_kbVid
#undef Pre
#undef Ready
#undef Early

#define Early XiEarly
#define Ready XiReady
#define Sleep StopXInputPoll
#define GetModuleHandleA(x) ((HMODULE)1)
#define GetProcAddress FakeXInputExport
#define LoadLibraryA(x) ((HMODULE)0)
#define CreateThread(...) ((HANDLE)0)
#include "../src/input/xinput.cpp"
#undef CreateThread
#undef LoadLibraryA
#undef GetProcAddress
#undef GetModuleHandleA
#undef Sleep
#undef Ready
#undef Early

static int g_fails = 0;
#define CHECK(x) do { if (!(x)) { ++g_fails; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
#define NEAR_EQ(a, b, eps) (std::fabs(double(a) - double(b)) <= (eps))

static State g_xStates[4]{};
static bool g_xConnected[4]{};
static WORD g_xVids[4]{};
static WORD g_xVibrate[4]{};
static bool g_physKeys[256]{};

static bool FakeVkDown(uint8_t vk) { return g_physKeys[vk]; }

static DWORD WINAPI FakeXGet(DWORD i, State* s) {
    if (i >= 4 || !g_xConnected[i]) return ERROR_DEVICE_NOT_CONNECTED;
    *s = g_xStates[i];
    return ERROR_SUCCESS;
}
static DWORD WINAPI FakeXSet(DWORD i, Vib* v) {
    if (i < 4 && v) g_xVibrate[i] = v->l | v->r;
    return ERROR_SUCCESS;
}
static FARPROC WINAPI FakeXInputExport(HMODULE, LPCSTR n) {
    return !std::strcmp(n, "XInputGetState") ? (FARPROC)FakeXGet : (FARPROC)FakeXSet;
}
static DWORD WINAPI FakeXCaps(DWORD, DWORD i, DWORD, CapsEx* c) {
    if (i >= 4 || !g_xConnected[i]) return ERROR_DEVICE_NOT_CONNECTED;
    c->vid = g_xVids[i];
    c->pid = 0x1310;
    return ERROR_SUCCESS;
}
static void StopXInputPoll(DWORD) { g_running = 0; }
static void RunPollPass() { Poll(nullptr); g_running = 1; }

static int __fastcall FakeOriginalInputKey(void* self, void*, int, ub::viewport::FName key, int ev, float, int pad) {
    if (!self || pad || key.number) return 1;
    auto& down = ub::At<TArray<ub::viewport::FName>>(self, 0x84);
    if (!down.Valid(128) || !down.data) return 1;
    if (ev == 0) {
        for (int i = 0; i < down.n; ++i)
            if (down.data[i].index == key.index && !down.data[i].number) return 1;
        if (down.n < down.max) down.data[down.n++] = key;
    } else if (ev == 1) {
        int w = 0;
        for (int i = 0; i < down.n; ++i) {
            if (down.data[i].index == key.index && !down.data[i].number) continue;
            down.data[w++] = down.data[i];
        }
        down.n = w;
    }
    return 1;
}

namespace ub {
double Now() { return g_fakeNow; }
bool HookImport(const char*, const char* n, void*, void** old, HMODULE) {
    if (old) *old = uintptr_t(n) == 2 ? (void*)FakeXGet : (void*)FakeXSet;
    return true;
}
void* Want(const char* name) {
    if (!std::strcmp(name, "AnalogKeys.Read")) return (void*)QueryAnalogStick;
    if (!std::strcmp(name, "AnalogKeys.DevicesChanged")) return (void*)NotifyDevicesChanged;
    if (!std::strcmp(name, "AnalogKeys.TakeListChanged")) return (void*)TakeHidListChanged;
    return nullptr;
}
void* FindObject(const char*, const char*) { return nullptr; }
int FieldOffset(void*, const char*) { return -1; }
bool IsA(const void* obj, const void* cls) { return obj && cls && ub::ClassOf(obj) == cls; }
} // namespace ub

namespace {

using namespace ub::analog_keys;

BoundUsages DefaultWasd() {
    BoundUsages b{};
    b.Add(Forward, 0x1A);  // W
    b.Add(Backward, 0x16); // S
    b.Add(Left, 0x04);     // A
    b.Add(Right, 0x07);    // D
    return b;
}

void WriteV2Group(uint8_t* report, size_t idx, uint8_t row, uint8_t col, uint8_t usage, uint16_t val10, bool pressed = true, uint8_t ns = 0) {
    uint8_t* g = report + 1 + idx * 4;
    g[0] = static_cast<uint8_t>(((row & 7u) << 5) | (col & 0x1Fu));
    g[1] = usage;
    g[2] = static_cast<uint8_t>((pressed ? 1u : 0u) | ((ns & 0x0Fu) << 2) | ((val10 & 3u) << 6));
    g[3] = static_cast<uint8_t>((val10 >> 2) & 0xFFu);
}

void WriteV1Group(uint8_t* report, size_t idx, uint16_t beCode, uint8_t val8) {
    uint8_t* g = report + 1 + idx * 3;
    g[0] = static_cast<uint8_t>((beCode >> 8) & 0xFFu);
    g[1] = static_cast<uint8_t>(beCode & 0xFFu);
    g[2] = val8;
}

void TestDecodersAndJunk() {
    const BoundUsages bound = DefaultWasd();
    uint8_t rpt2[65]{};
    Depths d{};
    CHECK(DecodeV2(rpt2, sizeof(rpt2), bound, d));
    CHECK(d.dir[Forward] == 0.0f);

    WriteV2Group(rpt2, 0, 1, 2, 0x1A, 512, true, 0);
    WriteV2Group(rpt2, 1, 1, 3, 0x08, 900, true, 0); // unbound E dropped
    WriteV2Group(rpt2, 2, 2, 3, 0x07, 1023, true, 0);
    CHECK(DecodeV2(rpt2, sizeof(rpt2), bound, d));
    CHECK(NEAR_EQ(d.dir[Forward], 512.0 / 1023.0, 1e-6) && NEAR_EQ(d.dir[Right], 1.0, 1e-6));

    uint8_t rpt1[49]{};
    WriteV1Group(rpt1, 0, 0x001A, 128);
    WriteV1Group(rpt1, 1, 0x0004, 255);
    CHECK(DecodeV1(rpt1, sizeof(rpt1), bound, d));
    CHECK(NEAR_EQ(d.dir[Forward], 128.0 / 255.0, 1e-6) && NEAR_EQ(d.dir[Left], 1.0, 1e-6));

    uint8_t ff[65];
    std::memset(ff, 0xFF, sizeof(ff));
    ProbeStats stats{};
    CHECK(!DecodeV2(rpt2, 64, bound, d) && !DecodeV1(rpt1, 48, bound, d));
    CHECK(!SummarizeReport(2, rpt2, 64, stats) && !SummarizeReport(1, rpt1, 48, stats));
    CHECK(!DecodeV2(ff, 65, bound, d) && !DecodeV1(ff, 49, bound, d));
    CHECK(!SummarizeReport(2, ff, 65, stats) && !SummarizeReport(1, ff, 49, stats));
    ff[0] = 0;
    CHECK(!DecodeV2(ff, 65, bound, d) && !DecodeV1(ff, 49, bound, d));
    CHECK(!SummarizeReport(2, ff, 65, stats) && !SummarizeReport(1, ff, 49, stats));

    // Duplicate slot rejection stays active for both V2 (same matrix row/col) and V1 (same 16-bit code).
    std::memset(rpt2, 0, sizeof(rpt2));
    WriteV2Group(rpt2, 0, 1, 2, 0x1A, 600, true, 0);
    WriteV2Group(rpt2, 1, 1, 2, 0x00, 400, true, 0);
    CHECK(!DecodeV2(rpt2, sizeof(rpt2), bound, d) && !SummarizeReport(2, rpt2, sizeof(rpt2), stats));

    std::memset(rpt1, 0, sizeof(rpt1));
    WriteV1Group(rpt1, 0, 0x01E9, 200);
    WriteV1Group(rpt1, 1, 0x01E9, 180);
    CHECK(!DecodeV1(rpt1, sizeof(rpt1), bound, d) && !SummarizeReport(1, rpt1, sizeof(rpt1), stats));

    // analog 3a: W held -> Fn pressed -> W released while Fn remains held -> W is released!
    // V2: Fn reports usage 0x00 in ns=0 (or vendor/fn namespace), distinct matrix coordinate.
    std::memset(rpt2, 0, sizeof(rpt2));
    WriteV2Group(rpt2, 0, 1, 2, 0x1A, 800, true, 0); // W held
    CHECK(DecodeV2(rpt2, sizeof(rpt2), bound, d) && NEAR_EQ(d.dir[Forward], 800.0 / 1023.0, 1e-6));
    CHECK(SummarizeReport(2, rpt2, sizeof(rpt2), stats) && stats.downCount == 1 && stats.maxRaw == 800);

    WriteV2Group(rpt2, 1, 5, 14, 0x00, 950, true, 0); // Fn pressed alongside W
    CHECK(DecodeV2(rpt2, sizeof(rpt2), bound, d) && NEAR_EQ(d.dir[Forward], 800.0 / 1023.0, 1e-6));
    CHECK(SummarizeReport(2, rpt2, sizeof(rpt2), stats) && stats.downCount == 1 && stats.maxRaw == 800);

    std::memset(rpt2, 0, sizeof(rpt2));
    WriteV2Group(rpt2, 0, 5, 14, 0x00, 950, true, 0); // W released, Fn still held
    CHECK(DecodeV2(rpt2, sizeof(rpt2), bound, d) && d.dir[Forward] == 0.0f);
    CHECK(SummarizeReport(2, rpt2, sizeof(rpt2), stats) && stats.downCount == 0 && stats.maxRaw == 0);

    // Also test end-to-end ProcessReportBytes so g_packedRawDepths clears W on release while Fn stays down.
    g_focusOverrideKnown.store(true, std::memory_order_relaxed);
    g_focusOverrideValue.store(true, std::memory_order_relaxed);
    AcquireSRWLockExclusive(&g_boundLock);
    g_bound = bound;
    ReleaseSRWLockExclusive(&g_boundLock);
    std::memset(rpt2, 0, sizeof(rpt2));
    WriteV2Group(rpt2, 0, 1, 2, 0x1A, 800, true, 0);
    ProcessReportBytes(2, rpt2, sizeof(rpt2));
    CHECK(UnpackDepths(g_packedRawDepths.load()).dir[Forward] > 0.7f);
    WriteV2Group(rpt2, 1, 5, 14, 0x00, 950, true, 0); // Fn pressed
    ProcessReportBytes(2, rpt2, sizeof(rpt2));
    CHECK(UnpackDepths(g_packedRawDepths.load()).dir[Forward] > 0.7f);
    std::memset(rpt2, 0, sizeof(rpt2));
    WriteV2Group(rpt2, 0, 5, 14, 0x00, 950, true, 0); // W released while Fn still held
    ProcessReportBytes(2, rpt2, sizeof(rpt2));
    CHECK(UnpackDepths(g_packedRawDepths.load()).dir[Forward] == 0.0f);

    // V1 equivalent: W held -> Fn (0x0301) pressed -> W released while Fn held -> W is released.
    std::memset(rpt1, 0, sizeof(rpt1));
    WriteV1Group(rpt1, 0, 0x001A, 200);
    WriteV1Group(rpt1, 1, 0x0301, 255);
    CHECK(DecodeV1(rpt1, sizeof(rpt1), bound, d) && NEAR_EQ(d.dir[Forward], 200.0 / 255.0, 1e-6));
    CHECK(SummarizeReport(1, rpt1, sizeof(rpt1), stats) && stats.downCount == 1 && stats.maxRaw == 200);
    std::memset(rpt1, 0, sizeof(rpt1));
    WriteV1Group(rpt1, 0, 0x0301, 255);
    CHECK(DecodeV1(rpt1, sizeof(rpt1), bound, d) && d.dir[Forward] == 0.0f);
    CHECK(SummarizeReport(1, rpt1, sizeof(rpt1), stats) && stats.downCount == 0 && stats.maxRaw == 0);

    // analog 3b: Media key (plus mouse / gamepad namespaces) held from the beginning.
    std::memset(rpt2, 0, sizeof(rpt2));
    WriteV2Group(rpt2, 0, 0, 15, 0xE9, 1000, true, 1); // media key (consumer ns=1) held from start
    WriteV2Group(rpt2, 1, 4, 10, 0x01, 700, true, 2);  // mouse key (ns=2)
    WriteV2Group(rpt2, 2, 4, 11, 0x02, 650, true, 3);  // gamepad key (ns=3)
    CHECK(DecodeV2(rpt2, sizeof(rpt2), bound, d) && d.dir[Forward] == 0.0f && d.dir[Right] == 0.0f);
    CHECK(SummarizeReport(2, rpt2, sizeof(rpt2), stats) && stats.downCount == 0 && stats.maxRaw == 0);

    WriteV2Group(rpt2, 3, 1, 2, 0x1A, 600, true, 0);   // W pressed while media/mouse/gamepad remain held
    CHECK(DecodeV2(rpt2, sizeof(rpt2), bound, d) && NEAR_EQ(d.dir[Forward], 600.0 / 1023.0, 1e-6));
    CHECK(SummarizeReport(2, rpt2, sizeof(rpt2), stats) && stats.downCount == 1 && stats.maxRaw == 600);

    WriteV2Group(rpt2, 3, 0, 0, 0x00, 0, false, 0);    // W released, media/mouse/gamepad still held
    CHECK(DecodeV2(rpt2, sizeof(rpt2), bound, d) && d.dir[Forward] == 0.0f);
    CHECK(SummarizeReport(2, rpt2, sizeof(rpt2), stats) && stats.downCount == 0 && stats.maxRaw == 0);

    CHECK(ProtocolForUsagePage(kUsagePageV2) == 2 && ProtocolForUsagePage(kUsagePageV1) == 1 && ProtocolForUsagePage(kUsagePageConfig) == 0);
}

void TestVectorShapingFullAt075() {
    // Repair 4: dead zone 0.06 at top, full speed at 0.75.
    static_assert(kDefaultDeadTop == 0.06f && kDefaultFullAt == 0.75f);
    CHECK(MakeVector({ { 0.06f, 0, 0, 0 } }).y == 0.0f);
    const float mid = 0.5f * (0.06f + 0.75f); // 0.405
    CHECK(NEAR_EQ(MakeVector({ { mid, 0, 0, 0 } }).y, 0.5, 1e-5));
    CHECK(NEAR_EQ(MakeVector({ { 0.75f, 0, 0, 0 } }).y, 1.0, 1e-6));
    CHECK(NEAR_EQ(MakeVector({ { 0.95f, 0, 0, 0 } }).y, 1.0, 1e-6));

    // Opposite keys cancel, diagonal clamped to 1.
    const Vec2 cancel = MakeVector({ { 0.75f, 0.75f, 0, 0 } });
    CHECK(NEAR_EQ(cancel.y, 0.0, 1e-6));
    const Vec2 diag = MakeVector({ { 0.80f, 0, 0, 0.80f } });
    CHECK(NEAR_EQ(std::hypot(diag.x, diag.y), 1.0, 1e-6));
}

struct FakeEngineEnv {
    static constexpr int kNameCount = 60000;
    std::vector<char*> nameTable;
    std::vector<std::array<char, 80>> namePool;
    unsigned char fakePcClass[0x60]{};
    unsigned char fakeInputClass[0x60]{};
    unsigned char fakeEngine[0x300]{};
    unsigned char fakeLocalPlayer[0x80]{};
    unsigned char fakePc[0x460]{};
    unsigned char fakeInput[0x120]{};
    void* localPlayers[1]{};
    KeyBind binds[72]{};
    ub::viewport::FName pressedBuf[16]{};

    int idxW = 54010, idxA = 54011, idxS = 54012, idxD = 54013, idxE = 54014, idxUp = 54015, idxSpace = 54016, idxMouse5 = 54017;

    void PutName(int idx, const wchar_t* text) {
        char* entry = namePool[idx].data();
        std::memset(entry, 0, 80);
        wcscpy_s(reinterpret_cast<wchar_t*>(entry + 0x10), 30, text);
        nameTable[idx] = entry;
    }

    static FString Lit(const wchar_t* s) {
        const int n = static_cast<int>(wcslen(s)) + 1;
        return { s, n, n };
    }

    void Init() {
        CHECK(reinterpret_cast<uintptr_t>(g_gameAddresses) < 0x400000);

        namePool.resize(kNameCount);
        nameTable.resize(kNameCount, nullptr);
        wchar_t filler[32];
        for (int i = 1; i < kNameCount; ++i) {
            swprintf_s(filler, L"ObjName_%d", i);
            PutName(i, filler);
        }
        // Place real Unreal key names near the end of the 60,000-entry table to stress-test lookup cost.
        int cursor = 53900;
        for (int vk = 1; vk < 256; ++vk) {
            if (const wchar_t* kn = VkToUnrealKeyName(static_cast<uint8_t>(vk))) {
                const int idx = (vk == 'W') ? idxW : (vk == 'A') ? idxA : (vk == 'S') ? idxS :
                                (vk == 'D') ? idxD : (vk == 'E') ? idxE : (vk == VK_UP) ? idxUp :
                                (vk == VK_SPACE) ? idxSpace : cursor++;
                PutName(idx, kn);
            }
        }
        PutName(idxMouse5, L"ThumbMouseButton2");

        ub::Global<int>(0x2020780) = 0;
        ub::Global<char**>(0x204E7D8) = nameTable.data();
        ub::Global<int>(0x204E7DC) = kNameCount;

        g_pcClass = fakePcClass;
        g_inputClass = fakeInputClass;
        g_layoutOk = true;

        ub::At<void*>(fakePc, 0x34) = fakePcClass;
        ub::At<void*>(fakeInput, 0x34) = fakeInputClass;
        ub::At<void*>(fakePc, 0x420) = fakeInput;
        ub::At<void*>(fakeLocalPlayer, 0x40) = fakePc;
        localPlayers[0] = fakeLocalPlayer;
        ub::At<void**>(fakeEngine, 0x2BC) = localPlayers;
        ub::At<int>(fakeEngine, 0x2C0) = 1;
        ub::Global<void*>(0x1FF8B20) = fakeEngine;

        // Populate 70 bindings like DefaultInput.ini + player keys at the end.
        for (int i = 0; i < 66; ++i) {
            binds[i] = { { 100 + i, 0 }, Lit(L"SomeOtherCommand"), 0 };
        }
        binds[66] = { { idxW, 0 }, Lit(L"GBA_MoveForward"), 0 };
        binds[67] = { { idxS, 0 }, Lit(L"GBA_MoveBackward"), 0 };
        binds[68] = { { idxA, 0 }, Lit(L"GBA_StrafeLeft"), 0 };
        binds[69] = { { idxD, 0 }, Lit(L"GBA_StrafeRight"), 0 };
        binds[70] = { { idxMouse5, 0 }, Lit(L"GBA_MoveForward"), 0 }; // Unknown analog key -> stays normal digital
        binds[71] = { { idxSpace, 0 }, Lit(L"GBA_Jump"), 0 };

        ub::At<TArray<KeyBind>>(fakeInput, 0x6C) = { binds, 72, 72 };
        ub::At<TArray<ub::viewport::FName>>(fakeInput, 0x84) = { pressedBuf, 0, 16 };
    }
};

void TestBindingPassesAndPreBenchmark(FakeEngineEnv& env) {
    // Reset module state.
    g_vkNamesResolved = false;
    g_bindingsValid = false;
    g_fullBindingPasses = 0;
    g_nameTableScans = 0;
    g_wasActiveOnGameThread = false;
    g_unplugReleaseUntil = 0.0;
    g_overlayWasOpen.store(false, std::memory_order_relaxed);
    g_focusOverrideKnown.store(false, std::memory_order_relaxed); // Benchmark real WindowFocusedAndOpen() too!
    PublishRest(false);

    // 1. Disconnected: 10,000 frames must do ZERO name scans and ZERO binding passes!
    for (int i = 0; i < 10000; ++i) {
        g_fakeNow += 0.016;
        AkPre(0.016f);
    }
    CHECK(g_nameTableScans == 0 && g_fullBindingPasses == 0);

    // Benchmark Pre() while disconnected (200,000 calls).
    constexpr int kBenchIters = 200000;
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kBenchIters; ++i) AkPre(0.001f);
    auto t1 = std::chrono::steady_clock::now();
    const double disconnectedNs = std::chrono::duration<double, std::nano>(t1 - t0).count() / kBenchIters;

    // 2. Connect Wooting: first Pre() resolves GNames ONCE and bindings ONCE.
    g_focusOverrideKnown.store(true, std::memory_order_relaxed);
    g_focusOverrideValue.store(true, std::memory_order_relaxed);
    PublishRest(true);
    AkPre(0.016f);
    CHECK(g_nameTableScans == 1 && g_fullBindingPasses == 1);

    // 3. Steady connected play across 5,000 frames and +60 seconds: ZERO timer re-scans!
    for (int i = 0; i < 5000; ++i) {
        g_fakeNow += 0.012;
        AkPre(0.012f);
    }
    CHECK(g_nameTableScans == 1 && g_fullBindingPasses == 1);

    // Benchmark Pre() while connected and idle with 60,000 names and 72 bindings (200,000 calls).
    auto t2 = std::chrono::steady_clock::now();
    for (int i = 0; i < kBenchIters; ++i) AkPre(0.001f);
    auto t3 = std::chrono::steady_clock::now();
    const double connectedIdleNs = std::chrono::duration<double, std::nano>(t3 - t2).count() / kBenchIters;

    std::printf("Pre idle cost (60000 names, 72 bindings): disconnected=%.2f ns, connected=%.2f ns\n",
                disconnectedNs, connectedIdleNs);
    // The counters above prove that nothing is scanned again. This bounds what is left of the frame:
    // about 70 ns on the PC the mod was made on, 102 ns on GitHub's build machine.
    CHECK(disconnectedNs < 250.0);
    CHECK(connectedIdleNs < 250.0);

    // 4. Binding change (remap W -> E in-place, same pointer & count -> caught by cheap entry hash): 1 pass, STILL 1 name scan!
    env.binds[66].key.index = env.idxE;
    AkPre(0.016f);
    CHECK(g_fullBindingPasses == 2 && g_nameTableScans == 1);
    AkPre(0.016f);
    CHECK(g_fullBindingPasses == 2);
    env.binds[66].key.index = env.idxW; // restore W
    AkPre(0.016f);
    CHECK(g_fullBindingPasses == 3 && g_nameTableScans == 1);

    // 5. Layout change & reconnect each trigger exactly 1 pass and 0 extra GNames scans.
    g_cachedHkl = reinterpret_cast<HKL>(uintptr_t(g_cachedHkl) ^ 0x040C);
    AkPre(0.016f);
    CHECK(g_fullBindingPasses == 4 && g_nameTableScans == 1);
    PublishRest(false);
    AkPre(0.016f);
    PublishRest(true);
    AkPre(0.016f);
    CHECK(g_fullBindingPasses == 5 && g_nameTableScans == 1);
}

void TestWmDeviceChangeNotifiesXInput() {
    CHECK(XiEarly());
    XiReady();
    xCaps = FakeXCaps;
    g_hidListChanged.store(false, std::memory_order_relaxed);
    CHECK(!TakeHidListChanged());

    // Simulate WM_DEVICECHANGE arriving on ReaderThread's notification window.
    NotifyWndProc(nullptr, WM_DEVICECHANGE, DBT_DEVNODES_CHANGED, 0);
    CHECK(g_hidListChanged.load(std::memory_order_relaxed));

    // Poll takes the atomic flag once and clears it (no periodic polling in xinput.cpp).
    g_running = 1;
    RunPollPass();
    CHECK(!g_hidListChanged.load(std::memory_order_relaxed));
}

void Test30msDigitalFallbackAndLostReleases(FakeEngineEnv& env) {
    oInputKey = FakeOriginalInputKey;
    g_testKeyPhysicallyDown = FakeVkDown;
    std::memset(g_physKeys, 0, sizeof(g_physKeys));

    CHECK(XiEarly());
    XiReady();
    xCaps = FakeXCaps;

    for (int i = 0; i < 4; ++i) { g_xConnected[i] = false; g_xStates[i] = {}; g_xVids[i] = 0; }
    for (int i = 0; i < kTotalSlots; ++i) { g_slot[i] = {}; g_kbSlot[i].store(false); }
    ub::Shared().active = -1;
    ub::Shared().padLast = 0;
    ub::Shared().blockInput = false;
    g_focusOverrideKnown.store(true, std::memory_order_relaxed);
    g_focusOverrideValue.store(true, std::memory_order_relaxed);

    g_fakeNow = 100.0;
    PublishRest(true);
    AkPre(0.016f);
    RunPollPass();

    auto& pressed = ub::At<TArray<ub::viewport::FName>>(env.fakeInput, 0x84);
    pressed.n = 0;

    // ---- 1. Repair 3: Second keyboard / remapper / lost HID report presses W (analog depth == 0).
    g_physKeys['W'] = true;
    HookInputKey(env.fakeInput, nullptr, 0, { env.idxW, 0 }, 0, 1.0f, 0); // IE_Pressed
    CHECK(pressed.n == 0); // Managed key kept out of PressedKeys while Wooting is active
    ub::AnalogWorldMode(true);
    AkPre(.016f);
    short x62 = 1, y62 = 1;
    CHECK(!QueryAnalogStick(&x62,&y62) && !x62 && !y62);
    CHECK(pressed.n == 1 && pressed.data[0].index == env.idxW);
    ub::AnalogWorldMode(false);
    AkPre(.016f);
    CHECK(pressed.n == 0);

    State out{};
    // At +20 ms (<= 30 ms): still waiting for possible analog report -> 0.
    g_fakeNow = 100.020;
    AkPre(0.020f);
    RunPollPass();
    CHECK(GameGetState(0, &out) == ERROR_SUCCESS && out.pad.ly == 0);

    // At +35 ms (> 30 ms without analog depth): digital fallback kicks in at FULL speed (1.0 -> 32767)!
    g_fakeNow = 100.035;
    AkPre(0.015f);
    RunPollPass();
    CHECK(ub::Shared().active == kVirtualKbSlot && ub::Shared().padLast == 0);
    CHECK(GameGetState(0, &out) == ERROR_SUCCESS && out.pad.ly == 32767);

    // When analog depth ALSO arrives (e.g. 0.405 = 50% walk speed), ONLY the analog value counts!
    uint8_t rpt[65]{};
    const uint16_t halfRaw = static_cast<uint16_t>(std::lround(0.405 * 1023.0));
    WriteV2Group(rpt, 0, 1, 2, 0x1A, halfRaw);
    ProcessReportBytes(2, rpt, sizeof(rpt));
    g_fakeNow = 100.050;
    AkPre(0.015f);
    CHECK(GameGetState(0, &out) == ERROR_SUCCESS);
    CHECK(NEAR_EQ(ub::sticks::GameCutAxis(out.pad.ly), 0.5, 2e-3)); // Analog 0.5 only, digital +1 does NOT add!

    // Unknown-analog key (Mouse5 bound to GBA_MoveForward) ALWAYS stays in PressedKeys immediately.
    HookInputKey(env.fakeInput, nullptr, 0, { env.idxMouse5, 0 }, 0, 1.0f, 0);
    CHECK(pressed.n == 1 && pressed.data[0].index == env.idxMouse5);
    HookInputKey(env.fakeInput, nullptr, 0, { env.idxMouse5, 0 }, 1, 0.0f, 0);
    CHECK(pressed.n == 0);

    // ---- 2. Repair 5a: Lost release across FOCUS LOSS & RETURN.
    // Case i: Key held before focus loss, RELEASED while unfocused (both HID release report & WM_KEYUP lost!).
    WriteV2Group(rpt, 0, 1, 2, 0x1A, 900);
    ProcessReportBytes(2, rpt, sizeof(rpt));
    g_focusOverrideValue.store(false, std::memory_order_relaxed); // Lose focus
    g_fakeNow += 0.016;
    AkPre(0.016f);
    CHECK(GameGetState(0, &out) == ERROR_SUCCESS && out.pad.ly == 0);

    g_physKeys['W'] = false; // Released physically while Alt-Tabbed (no WM_KEYUP, no HID 0 report sent!)
    g_focusOverrideValue.store(true, std::memory_order_relaxed); // Return focus
    g_fakeNow += 0.050;
    AkPre(0.016f);
    CHECK(GameGetState(0, &out) == ERROR_SUCCESS && out.pad.ly == 0); // Must NOT stick!

    // Case ii: Key HELD steady across focus loss & return (no new HID report arrives on return).
    g_physKeys['W'] = true;
    HookInputKey(env.fakeInput, nullptr, 0, { env.idxW, 0 }, 0, 1.0f, 0);
    WriteV2Group(rpt, 0, 1, 2, 0x1A, 900);
    ProcessReportBytes(2, rpt, sizeof(rpt));
    g_focusOverrideValue.store(false, std::memory_order_relaxed); // Lose focus
    g_fakeNow += 0.016;
    AkPre(0.016f);
    CHECK(GameGetState(0, &out) == ERROR_SUCCESS && out.pad.ly == 0);

    g_focusOverrideValue.store(true, std::memory_order_relaxed); // Return focus with W still physically held
    g_fakeNow += 0.010;
    AkPre(0.010f); // Reconciles physical key state
    g_fakeNow += 0.035;
    AkPre(0.035f); // > 30 ms without new HID report -> full movement, never stays dead!
    CHECK(GameGetState(0, &out) == ERROR_SUCCESS && out.pad.ly == 32767);

    // ---- 3. Repair 5b: Lost release across PC SLEEP (PBT_APMSUSPEND) & WAKE.
    // Case i: Key released during sleep (HID release report lost).
    WriteV2Group(rpt, 0, 1, 2, 0x1A, 900);
    ProcessReportBytes(2, rpt, sizeof(rpt));
    NotifyWndProc(nullptr, WM_POWERBROADCAST, PBT_APMSUSPEND, 0);
    g_physKeys['W'] = false;
    g_fakeNow += 1.0;
    AkPre(0.016f);
    CHECK(GameGetState(0, &out) == ERROR_SUCCESS && out.pad.ly == 0); // Must NOT stick!

    // Case ii: Key held across sleep/wake without a new HID report.
    g_physKeys['W'] = true;
    NotifyWndProc(nullptr, WM_POWERBROADCAST, PBT_APMSUSPEND, 0);
    g_fakeNow += 1.0;
    AkPre(0.016f); // Wakes and reconciles physical state
    g_fakeNow += 0.035;
    AkPre(0.035f);
    CHECK(GameGetState(0, &out) == ERROR_SUCCESS && out.pad.ly == 32767); // Never stays dead!

    // ---- 4. analog 2a: UNPLUG with key released vs key held on the unplugged keyboard.
    // Case i: Unplug when key is released -> neither analog stick nor PressedKeys sticks.
    g_physKeys['W'] = false;
    PublishRest(false); // Unplug
    g_fakeNow += 0.016;
    AkPre(0.016f);
    RunPollPass();
    CHECK(GameGetState(0, &out) == ERROR_DEVICE_NOT_CONNECTED);
    CHECK(pressed.n == 0); // Not stuck in PressedKeys!
    g_fakeNow += 0.120;
    AkPre(0.016f);

    // Case ii: Unplug while key is held (Windows leaves GetAsyncKeyState down and never sends WM_KEYUP)
    // -> key MUST be released at the latest after 100 ms!
    PublishRest(true);
    g_fakeNow += 0.016;
    AkPre(0.016f);
    g_physKeys['W'] = true;
    HookInputKey(env.fakeInput, nullptr, 0, { env.idxW, 0 }, 0, 1.0f, 0);
    WriteV2Group(rpt, 0, 1, 2, 0x1A, 900);
    ProcessReportBytes(2, rpt, sizeof(rpt));
    CHECK(pressed.n == 0); // Managed by analog while connected
    PublishRest(false);    // Unplug while W is still physically held (g_physKeys['W'] stays true!)
    g_fakeNow += 0.016;
    AkPre(0.016f);
    RunPollPass();
    CHECK(GameGetState(0, &out) == ERROR_DEVICE_NOT_CONNECTED);
    CHECK(pressed.n == 0); // Released, NOT pushed back into PressedKeys!
    // Even if a buffered WM_KEYDOWN from the dying composite USB device arrives at +30 ms without WM_KEYUP:
    g_fakeNow += 0.014;
    HookInputKey(env.fakeInput, nullptr, 0, { env.idxW, 0 }, 0, 1.0f, 0);
    g_fakeNow += 0.070; // +100 ms total since unplug
    AkPre(0.016f);
    CHECK(pressed.n == 0); // Key is released at the latest after 100 ms!
    g_physKeys['W'] = false;
    g_fakeNow += 0.020; // past 100 ms guard window: normal digital keyboard input works freely
    AkPre(0.016f);
    HookInputKey(env.fakeInput, nullptr, 0, { env.idxW, 0 }, 0, 1.0f, 0);
    CHECK(pressed.n == 1 && pressed.data[0].index == env.idxW);
    HookInputKey(env.fakeInput, nullptr, 0, { env.idxW, 0 }, 1, 0.0f, 0);
    CHECK(pressed.n == 0);

    // ---- 5. Both sources active simultaneously: Wooting gamepad profile in slot 0 + HID FF53.
    g_fakeNow += 2.0; // advance past empty-slot probe backoff
    g_xConnected[0] = true;
    g_xVids[0] = 0x31E3;
    g_xStates[0].pad.lx = -30000; // Profile left stick must be ignored so nothing counts twice
    g_xStates[0].pad.ly = -30000;
    g_xStates[0].pad.rx = 18500;  // Profile right stick and triggers stay live
    g_xStates[0].pad.rt = 200;
    PublishRest(true);
    std::memset(rpt, 0, sizeof(rpt));
    WriteV2Group(rpt, 0, 1, 2, 0x1A, halfRaw); // 0.405 -> 50% walk
    ProcessReportBytes(2, rpt, sizeof(rpt));
    AkPre(0.016f);
    RunPollPass();
    CHECK(ub::Shared().active == 0 && !g_slot[kVirtualKbSlot].connected && ub::Shared().padLast == 0);
    CHECK(GameGetState(0, &out) == ERROR_SUCCESS);
    CHECK(out.pad.lx == 0 && NEAR_EQ(ub::sticks::GameCutAxis(out.pad.ly), 0.5, 2e-3));
    CHECK(out.pad.rx == 18500 && out.pad.rt == 200);
}

void TestReconnectRetriesAndBackoff() {
    // analog 2b: After a failed open: up to 5 more tries, 500 ms apart, then wait for next device notification.
    ReconnectPolicy pol{};
    bool wasRetry = false;
    CHECK(pol.TakeScan(false, false, wasRetry) && !wasRetry); // Initial open attempt
    pol.OnOpenFailed(wasRetry);

    for (int i = 1; i <= 5; ++i) {
        CHECK(!pol.TakeScan(false, false, wasRetry));
        CHECK(pol.WaitTimeoutMs(false, false) == 500u);
        pol.OnRetryTimeout(false, false);
        CHECK(pol.TakeScan(false, false, wasRetry) && wasRetry);
        pol.OnOpenFailed(wasRetry);
    }
    // Exhausted all 5 retries -> waits INFINITE for the next device notification.
    CHECK(pol.WaitTimeoutMs(false, false) == 0xFFFFFFFFu);
    pol.OnRetryTimeout(false, false);
    CHECK(!pol.TakeScan(false, false, wasRetry));

    // Device notification wakes immediately and grants a fresh attempt + 5 retries if needed.
    pol.OnDeviceNotification(false, false);
    CHECK(pol.WaitTimeoutMs(false, false) == 0u);
    CHECK(pol.TakeScan(false, false, wasRetry) && !wasRetry);
    pol.OnOpenSucceeded(wasRetry);
    CHECK(pol.WaitTimeoutMs(true, false) == 0xFFFFFFFFu);

    // After a failed read: up to 5 more tries, 500 ms apart, then wait for next device notification.
    pol.OnReadFailed(); // disconnect() closed handle -> deviceOpen is now false
    for (int i = 1; i <= 5; ++i) {
        CHECK(!pol.TakeScan(false, false, wasRetry));
        CHECK(pol.WaitTimeoutMs(false, false) == 500u);
        pol.OnRetryTimeout(false, false);
        CHECK(pol.TakeScan(false, false, wasRetry) && wasRetry);
        // Even if open briefly succeeds and immediately fails its first read, it must NOT loop forever!
        if (i == 2) {
            pol.OnOpenSucceeded(wasRetry);
            pol.OnReadFailed();
        } else {
            pol.OnOpenFailed(wasRetry);
        }
    }
    CHECK(pol.WaitTimeoutMs(false, false) == 0xFFFFFFFFu);
    CHECK(!pol.TakeScan(false, false, wasRetry));
}

void TestCompoundBindingsAndOverlayClose(FakeEngineEnv& env) {
    oInputKey = FakeOriginalInputKey;
    g_testKeyPhysicallyDown = FakeVkDown;
    std::memset(g_physKeys, 0, sizeof(g_physKeys));
    for (int i = 0; i < 4; ++i) { g_xConnected[i] = false; g_xStates[i] = {}; g_xVids[i] = 0; }
    for (int i = 0; i < kTotalSlots; ++i) { g_slot[i] = {}; g_kbSlot[i].store(false); }
    ub::Shared().active = -1;
    ub::Shared().blockInput = false;
    g_focusOverrideKnown.store(true, std::memory_order_relaxed);
    g_focusOverrideValue.store(true, std::memory_order_relaxed);

    auto& pressed = ub::At<TArray<ub::viewport::FName>>(env.fakeInput, 0x84);
    pressed.n = 0;

    // analog 4a: Bindings containing OnRelease or a button/other command beside movement are NOT taken over.
    const KeyBind savedW = env.binds[66];
    const KeyBind savedS = env.binds[67];
    const KeyBind savedA = env.binds[68];
    const KeyBind savedAlias = env.binds[0];
    const int idxCustomAlias = 100;
    env.PutName(idxCustomAlias, L"CustomMoveMacro");

    env.binds[66] = { { env.idxW, 0 }, FakeEngineEnv::Lit(L"GBA_MoveForward | OnRelease StopSprint"), 0 };
    env.binds[67] = { { env.idxS, 0 }, FakeEngineEnv::Lit(L"GBA_MoveBackward | Button bDuck"), 0 };
    env.binds[0]  = { { idxCustomAlias, 0 }, FakeEngineEnv::Lit(L"Axis aStrafe Speed=-1.0 | GBA_Jump"), 0 };
    env.binds[68] = { { env.idxA, 0 }, FakeEngineEnv::Lit(L"CustomMoveMacro"), 0 };

    g_fakeNow += 1.0;
    PublishRest(true);
    g_bindingsValid = false;
    AkPre(0.016f);

    // W, S, and A must NOT be stripped from PressedKeys (so Unreal's OnRelease & Button commands work!),
    // while pure D (GBA_StrafeRight) IS still managed.
    for (int idx : { env.idxW, env.idxS, env.idxA }) {
        HookInputKey(env.fakeInput, nullptr, 0, { idx, 0 }, 0, 1.0f, 0);
        CHECK(pressed.n == 1 && pressed.data[0].index == idx);
        AkPre(0.016f);
        CHECK(pressed.n == 1 && pressed.data[0].index == idx);
        HookInputKey(env.fakeInput, nullptr, 0, { idx, 0 }, 1, 0.0f, 0);
        CHECK(pressed.n == 0);
    }
    g_physKeys['D'] = true;
    HookInputKey(env.fakeInput, nullptr, 0, { env.idxD, 0 }, 0, 1.0f, 0);
    CHECK(pressed.n == 0); // Pure movement key D is still managed
    g_physKeys['D'] = false;
    HookInputKey(env.fakeInput, nullptr, 0, { env.idxD, 0 }, 1, 0.0f, 0);

    // Restore standard WASD bindings.
    env.binds[66] = savedW;
    env.binds[67] = savedS;
    env.binds[68] = savedA;
    env.binds[0]  = savedAlias;
    g_bindingsValid = false;
    AkPre(0.016f);

    // analog 4b: A key held when an overlay closes works AT ONCE (0 ms wait).
    // Sub-case i: Analog depth > 0 held while overlay is open -> works at exact analog speed at once on close.
    uint8_t rpt[65]{};
    const uint16_t halfRaw = static_cast<uint16_t>(std::lround(0.405 * 1023.0));
    ub::Shared().blockInput = true;
    g_physKeys['W'] = true;
    WriteV2Group(rpt, 0, 1, 2, 0x1A, halfRaw);
    ProcessReportBytes(2, rpt, sizeof(rpt));
    AkPre(0.016f);
    RunPollPass();
    State out{};
    CHECK(GameGetState(0, &out) == ERROR_SUCCESS && out.pad.ly == 0); // Blocked while overlay open

    ub::Shared().blockInput = false;
    AkPre(0.001f); // Immediate first frame after overlay closes (no 30 ms elapsed!)
    RunPollPass();
    CHECK(GameGetState(0, &out) == ERROR_SUCCESS);
    CHECK(NEAR_EQ(ub::sticks::GameCutAxis(out.pad.ly), 0.5, 2e-3));

    // Sub-case ii: Digital key pressed & held while overlay swallowed WM_KEYDOWN (no HookInputKey call, analog depth == 0)
    // -> works at once on the very frame the overlay closes, without waiting 30 ms!
    std::memset(rpt, 0, sizeof(rpt));
    ProcessReportBytes(2, rpt, sizeof(rpt)); // analog depth = 0
    g_physKeys['W'] = false;
    AkPre(0.016f);
    ub::Shared().blockInput = true;
    AkPre(0.016f);
    g_physKeys['W'] = true; // Pressed while overlay blocked WndProc (HookInputKey never called!)
    ub::Shared().blockInput = false;
    AkPre(0.001f); // First frame after overlay closes, 0 ms delay
    RunPollPass();
    CHECK(pressed.n == 0);
    CHECK(GameGetState(0, &out) == ERROR_SUCCESS && out.pad.ly == 32767);
    g_physKeys['W'] = false;
    AkPre(0.016f);
}

} // namespace

int main() {
    TestDecodersAndJunk();
    TestVectorShapingFullAt075();
    FakeEngineEnv env;
    env.Init();
    TestBindingPassesAndPreBenchmark(env);
    TestWmDeviceChangeNotifiesXInput();
    Test30msDigitalFallbackAndLostReleases(env);
    TestReconnectRetriesAndBackoff();
    TestCompoundBindingsAndOverlayClose(env);
    if (g_fails) std::printf("analog_keys_test failures: %d\n", g_fails);
    return g_fails != 0;
}
