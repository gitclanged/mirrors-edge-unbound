// A polling pass and the game's calls, with four synthetic devices and no thread.
#include "../src/core/core.h"
static DWORD tick;
#define GetTickCount() tick
#include "../src/input/dualsense_io.h"
#undef GetTickCount
// Even a synthetic arrival would otherwise enumerate the host's Raw Input devices.
static UINT EmptyRawInputList() { return 0; }
#define GetRawInputDeviceList(...) EmptyRawInputList()
#include "../src/input/sony.h"
#undef GetRawInputDeviceList
#include <cstdio>
#include <initializer_list>
#include <cstring>
static void Stop(DWORD);
static FARPROC WINAPI Export(HMODULE, LPCSTR);
#define Sleep Stop
#define GetModuleHandleA(x) ((HMODULE)1)
#define GetProcAddress Export
#define LoadLibraryA(x) ((HMODULE)0)
#define CreateThread(...) ((HANDLE)0)
#include "../src/input/xinput.cpp"
#undef CreateThread
#undef LoadLibraryA
#undef GetModuleHandleA
#undef GetProcAddress
#undef Sleep

namespace ub::dualsense::io {
struct TestPads {
    static void Publish(ControllerIo& pad, const InputReport& report, DeviceId id) {
        pad.m_connected = true;
        pad.m_serial = id.serial;
        pad.m_session = id.session;
        pad.m_input.Store({report, tick, id.session});
    }
};
}

static int fails, refuse;
#define CHECK(x) do { if (!(x)) { ++fails; printf("FAIL %d %s\n", __LINE__, #x); } } while (0)
static State states[4];
static bool connected[] = {true, true, true, false};
static bool switchDuringRumble, finishPollDuringRumble;
static int keyboard = 0;
static void Pass();
static WORD vibrate[4];
static int reads[4];
static WORD vendor[4], product[4];
static DWORD WINAPI Get(DWORD i, State* s) {
    ++reads[i]; *s = states[i];
    return connected[i] ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED;
}
static DWORD WINAPI Set(DWORD i, Vib* v) {
    if (switchDuringRumble && v->l) InterlockedExchange(&ub::Shared().active, 0);
    if (finishPollDuringRumble && v->l) { finishPollDuringRumble = false; Pass(); }
    vibrate[i] = v->l | v->r; return ERROR_SUCCESS;
}
static FARPROC WINAPI Export(HMODULE, LPCSTR n) { return !strcmp(n,"XInputGetState") ? (FARPROC)Get : (FARPROC)Set; }
static DWORD WINAPI Caps(DWORD, DWORD i, DWORD, CapsEx* c) {
    c->vid = vendor[i] ? vendor[i] : int(i) == keyboard ? 0x31e3 : i == 1 ? 0x054C : 0x045E;
    c->pid = product[i];
    return ERROR_SUCCESS;
}
namespace ub {
// Every action in the matrix occurs within the same clock sample.
double clock = 7;
double Now() { return clock; }
bool HookImport(const char*, const char* n, void*, void** old, HMODULE) {
    if (int(n) == refuse) return false;
    if (old) *old = int(n) == 2 ? (void*)Get : (void*)Set;
    return true;
}
}
static void Stop(DWORD) { g_running = 0; }
static void Pass() { Poll(nullptr); g_running = 1; }
static void Reset(int keys) {
    keyboard = keys;
    switchDuringRumble = false;
    g_running = 0;
    direct = nullptr;
    readDevice = nullptr;
    analogRead = nullptr;
    g_hadPad = false;
    g_rescan = false;
    g_arrivedAt = -10;
    g_arrivals = 0;
    for (auto& slot : g_slot) slot = {};
    for (int i = 0; i < 4; ++i) {
        connected[i] = true; states[i] = {}; vibrate[i] = 0;
        reads[i] = vendor[i] = product[i] = 0;
    }
    auto& shared = ub::Shared();
    shared.active = -1; shared.padLast = shared.unplug = 0;
}
static void Press(Pad& pad, int kind) {
    if (kind == 0) pad.buttons = 1;
    if (kind == 1) pad.lx = 25000;
    if (kind == 2) pad.lt = 130;
}
static void Matrix() {
    auto& shared = ub::Shared();
    for (int first : {0,1}) {
        const int second = 1-first;
        Reset(second);
        Vib start{23,0};
        for (int i = 0; i < 4; ++i) CHECK(GameSetState(i,&start) == ERROR_SUCCESS);
        Pass();
        CHECK(shared.active == first);
        for (int i = 0; i < 4; ++i) CHECK(vibrate[i] == (i == first ? 23 : 0));
        Reset(second);
        for (int i = 0; i < 4; ++i) connected[i] = i == second;
        Vib right{0,42};
        CHECK(GameSetState(second,&right) == ERROR_SUCCESS);
        Pass(); CHECK(shared.active == second && !vibrate[second]);
        Reset(second);
        finishPollDuringRumble = true;
        CHECK(GameSetState(second,&start) == ERROR_SUCCESS && !vibrate[second]);
        // Same poll and same timestamp. Exercise both slot orders, every
        // input pair, and both possible previous winners (or neither).
        for (int keys : {-1,second}) for (int last : {-1,0,1})
        for (int a : {0,1,2}) for (int b : {0,1,2}) {
            Reset(keys); Pass();
            if (last >= 0) {
                states[last].pad.buttons = 8;
                Pass(); CHECK(shared.active == last);
                states[last].pad = {}; Pass();
            }
            Press(states[first].pad,a);
            Press(states[second].pad,b);
            const int tie = last < 0 ? 0 : last;
            // Pad beats keyboard, then button beats motion, then recency.
            const int winner = keys >= 0 ? first : !a && b ? first : a && !b ? second : tie;
            const int loser = 1-winner;
            Pass(); CHECK(shared.active == winner && bool(shared.padLast) == (winner != keys));
            Pass(); CHECK(shared.active == loser && bool(shared.padLast) == (loser != keys));
            Pass(); CHECK(shared.active == loser); // no flip back on an equal timestamp
            states[winner].pad.ry = 22000;
            Pass(); CHECK(shared.active == winner && bool(shared.padLast) == (winner != keys));
            Pass(); CHECK(shared.active == winner); // old deflection was already used
        }
        for (int keys : {-1,second}) {
            Reset(keys); Pass();
            auto& other = states[second].pad;
            states[first].pad.buttons = 16;
            Pass(); CHECK(shared.active == first);
            // Releasing a losing control before it wins cancels it.
            states[first].pad.buttons = 32;
            other.buttons = 4; other.rx = 30000;
            Pass(); CHECK(shared.active == first);
            other = {}; Pass(); CHECK(shared.active == first);
            other.buttons = 4; Pass(); CHECK(shared.active == second);
            // Re-arm the button even when the same pad loses a stick change.
            other.buttons = 0; other.rx = 30000; states[first].pad.buttons = 64;
            Pass(); CHECK(shared.active == first);
            other.rx = 0; other.buttons = 4; Pass(); CHECK(shared.active == second);
        }
        Reset(second); Pass();
        states[second].pad.buttons = 1;
        states[first].pad.lt = 80;
        Pass(); CHECK(shared.active == first && shared.padLast);
        states[first].pad.lt = 90; Pass(); CHECK(shared.active == first);
        Pass(); CHECK(shared.active == second && !shared.padLast);
    }
}
static bool readable;
static unsigned arrivals;
static ub::dualsense::InputReport latest;
static WORD directMotor;
static void Direct() {
    using namespace ub::dualsense;
    Reset(0);
    static const PadServices svc {
        [](InputReport& report) { report = latest; return readable; },
        [](int slot, WORD l, WORD) {
            if (slot != kDirectSlot) return false;
            directMotor = l;
            return true;
        },
        [](int) {}, nullptr, [] { return arrivals; },
        [](int slot, const InputReport& r) { return uint8_t(slot == kDirectSlot && r.r2 >= 128 ? r.r2 : r.r2 ? 30 : 0); }
    };
    direct = &svc;
    latest.buttons[0] = 8;
    readable = true;
    product[2] = ub::sony::kViGEm360;
    Pass();
    latest.buttons[0] = 0x28;
    states[2].pad.buttons = 0x1000;
    Pass();
    CHECK(ub::Shared().active == kDirectSlot && PadSony(kDirectSlot) && PadVendor(kDirectSlot) == 0x054C);
    latest.buttons[0] = 0x18;
    latest.ry = 0;
    g_sticks.store(ub::sticks::Pack({-1,100,100,true}));
    State s{};
    CHECK(!GameGetState(0,&s) && s.pad.buttons == 0x4000 && s.pad.ry == -32767);
    // the gun's click decides what the game hears of the right trigger, the left one passes
    latest.r2 = latest.l2 = 100;
    CHECK(!GameGetState(0,&s) && s.pad.rt == 30 && s.pad.lt == 100);
    latest.r2 = 128;
    CHECK(!GameGetState(0,&s) && s.pad.rt == 128);
    latest.r2 = latest.l2 = 0;
    CHECK(!GameGetState(0,&s) && !s.pad.rt && !s.pad.lt);
    CHECK(GameGetState(1,&s) == ERROR_DEVICE_NOT_CONNECTED);
    g_sticks.store(ub::sticks::kDefaultPacked);
    states[2].pad.buttons = 0x4000;
    Pass(); Pass(); // delayed mirror
    CHECK(ub::Shared().active == kDirectSlot);
    Vib v{4321,10};
    GameSetState(0,&v);
    CHECK(!vibrate[2] && directMotor == 4321);
    states[3].pad.lt = 180;
    Pass();
    CHECK(ub::Shared().active == 3 && directMotor == 0);
    latest.touchpadClick = true;
    Pass();
    CHECK(ub::Shared().active == kDirectSlot);
    readable = false;
    states[2].pad.buttons = 0x8000;
    Pass();
    CHECK(ub::Shared().active == 2 && ub::Shared().unplug);
    GameSetState(0,&v);
    CHECK(vibrate[2] && !directMotor);
    // A hotplug notification overrides even a very recent failed probe.
    connected[3] = false; states[3] = {}; Pass(); Pass();
    connected[3] = true; ub::clock += .001; Pass();
    CHECK(!g_slot[3].connected);
    ++arrivals; Pass();
    CHECK(g_slot[3].connected && ub::Shared().active == 2);      // connected, but nobody uses it yet
    states[3].pad = {}; Pass(); states[3].pad.buttons = 0x1000; Pass();
    CHECK(ub::Shared().active == 3 && ub::Shared().padLast);
    // XInput can be later than the word from Windows
    connected[1] = false; ub::clock += 5; Pass();
    ++arrivals; Pass(); connected[1] = true; ub::clock += .11; Pass();
    CHECK(g_slot[1].connected);
}

// Exercise the real polling pass with independently clocked reports.
static struct Device {
    ub::dualsense::InputReport report;
    io::DeviceId id;
    bool online;
    WORD motor;
} devices[io::kMaxPads];
static short depth;
static int xbox;
static void Setup() {
    using namespace ub::dualsense;
    Reset(1);
    static const PadServices svc{
        [](InputReport&) { return false; },
        [](int slot, WORD l, WORD r) {
            if (!io::DirectSlot(slot)) return false;
            devices[slot-kDirectSlot].motor = l|r;
            return true;
        }, [](int slot) { xbox = slot; }, nullptr, [] { return arrivals; }
    };
    arrivals = 1; // listener registered
    direct = &svc;
    readDevice = [](int slot, InputReport& r, io::DeviceId& id) {
        const auto& d = devices[slot-kDirectSlot];
        r = d.report; id = d.id;
        return d.online;
    };
    for (int i = 0; i < io::kMaxPads; ++i) {
        devices[i] = {};
        devices[i].id = {1000u+i, 1};
        devices[i].report.buttons[0] = 8;
        devices[i].report.bluetooth = !(i&1);
    }
    for (auto& c : connected) c = false;
}
static void Tick(double ms = 1) {
    ub::clock += ms*.001;
    Pass();
}
static void Mixed() {
    Setup();
    auto& shared = ub::Shared();
    auto& ds = devices[0];
    ds.online = true;
    ds.report.buttons[1] = 0x10; // Create
    vendor[0] = 0x3537; product[0] = 0x0575;
    connected[1] = true;
    Tick();
    State out{};
    CHECK(shared.active == kDirectSlot && !GameGetState(0,&out) && out.pad.buttons == 0x20);
    ds.report.buttons[1] = 0;
    Tick();
    CHECK(!GameGetState(0,&out) && !out.pad.buttons);
    Vib v{100,3};
    GameSetState(0,&v);
    CHECK(ds.motor && !vibrate[1]);
    // Empty slots are asked rarely, but asked: not every receiver announces its pad to Windows.
    Tick(3100);
    const int idle = reads[0]+reads[2]+reads[3];
    for (int i=0; i<20; ++i) { Tick(1000); GameGetState(0,&out); }
    const int asked = reads[0]+reads[2]+reads[3] - idle;
    CHECK(asked >= 9 && asked <= 21);
    connected[2] = true;
    states[2].pad.buttons = 0x1000;
    for (int i=0; i<4; ++i) Tick(1000);
    CHECK(shared.active == 2 && shared.padLast);
    connected[2] = false;
    states[2] = {};
    Tick();
    CHECK(shared.active == kDirectSlot && shared.unplug);
    shared.unplug = 0;
    ds.report.l2 = 100; Tick(); ds.report.l2 = 0; Tick();
    Tick(3100);
    ++arrivals;
    Tick();
    connected[0] = true;
    states[0].pad.buttons = 0x1000;
    Tick(26);
    CHECK(shared.active == 0 && shared.padLast && !PadSony(0) && !ds.motor);
    CHECK(!GameGetState(0,&out) && out.pad.buttons == 0x1000);
    GameSetState(0,&v);
    CHECK(vibrate[0] && !ds.motor);
    // A keyboard key or mouse can change padLast without changing slots.
    shared.padLast = 0; Tick(); GameSetState(0,&v);
    CHECK(!vibrate[0] && !shared.padLast);
    ds.report.l2 = 100;
    Tick(); CHECK(shared.active == kDirectSlot && shared.padLast);
    connected[0] = false; Tick(); CHECK(!shared.unplug);
    vendor[3] = 0x3537; product[3] = 0x0575;
    connected[3] = true;
    states[3].pad.rx = -24000;
    ++arrivals; Tick();
    CHECK(shared.active == 3 && !PadSony(3));
    connected[3] = false; Tick();
    CHECK(shared.unplug && !shared.padLast);
    connected[2] = true; product[2] = 0x0b12;
    states[2].pad.lt = 31; ++arrivals; Tick();
    CHECK(shared.active == 2 && xbox == 2 && !PadSony(2));
    connected[0] = true; states[0] = {}; ++arrivals; Tick();
    CHECK(shared.active == 2 && xbox == -1);
    states[0].pad.lx = 10000; Tick(); CHECK(shared.active == 0);
    states[2].pad.buttons = 2; Tick(); CHECK(shared.active == 2);
    for (int offset : {9700,10010,9820,9990,9720}) {
        states[0].pad.lx = SHORT(offset); Tick(); CHECK(shared.active == 2);
    }
    states[0].pad.lx = 0; Tick();
    states[0].pad.lx = -20000; Tick(); CHECK(shared.active == 0);
    states[2].pad.buttons = 4; Tick(); CHECK(shared.active == 2);
    states[0].pad.lx = -12000; Tick(); CHECK(shared.active == 2);
    states[0].pad.lx = 0; Tick();
    g_sticks.store(ub::sticks::Pack({10,100,100,false}));
    states[0].pad.lx = 4500; Tick(); CHECK(shared.active == 0);
    g_sticks.store(ub::sticks::kDefaultPacked);
    // Wooting and its XInput profile describe one left stick.
    analogRead = [](short* x, short* y) { *x = depth; *y = 0; return true; };
    states[1].pad.lx = -30000;
    depth = 0; Tick(); CHECK(shared.active == 0);
    depth = 20000; Tick();
    CHECK(shared.active == 1 && !shared.padLast && !g_slot[kVirtualKbSlot].connected);
    CHECK(!GameGetState(0,&out) && out.pad.lx == depth);
    GameSetState(0,&v); CHECK(!vibrate[1]);
    vendor[3] = 0x31e3; product[3] = 0x1337;
    connected[3] = true; states[3].pad = {}; ++arrivals; Tick();
    states[3].pad.lx = -25000; Tick();
    CHECK(shared.active == 3 && !shared.padLast);
    CHECK(!GameGetState(0,&out) && out.pad.lx == -25000);
    connected[3] = false;
    connected[1] = false; Tick();
    CHECK(shared.active == kVirtualKbSlot && !shared.padLast);
    CHECK(!GameGetState(0,&out) && out.pad.lx == depth);
    ds.report.r2 = 120; Tick(); CHECK(shared.active == kDirectSlot && shared.padLast);
}
static void Gaps() {
    using namespace ub::dualsense;
    auto& shared = ub::Shared();
    Setup();
    static io::ControllerIo pad;
    auto& bt = devices[0];
    auto& usb = devices[1];
    readDevice = [](int slot, InputReport& r, io::DeviceId& id) {
        if (slot == kDirectSlot) {
            id = pad.Id();
            return pad.GameInput(r);
        }
        auto& d = devices[slot-kDirectSlot];
        r = d.report; id = d.id;
        return d.online;
    };
    tick = 0xffffff00u; // also cross GetTickCount wrap
    auto publish = [&] { io::TestPads::Publish(pad, bt.report, bt.id); Tick(); };
    bt.report.buttons[0] = 0x28;
    bt.report.touchpadClick = true;
    bt.report.look = {7,8,9,10,11};
    bt.report.lx = bt.report.rx = bt.report.l2 = 240;
    bt.report.ly = bt.report.ry = bt.report.r2 = 12;
    publish();
    auto order = g_order;
    InputReport r{};
    State out{};
    CHECK(shared.active == kDirectSlot && shared.padLast);
    for (DWORD gap : {300u, 2000u}) {
        tick += 50;
        CHECK(pad.LatestInput(r, 50));
        ++tick;
        CHECK(!pad.LatestInput(r, 50));
        tick += 199;
        CHECK(!GameGetState(0,&out) && out.pad.buttons && out.pad.lx && out.pad.lt);
        tick += gap - 250;
        Tick();
        CHECK(!pad.LatestInput(r) && pad.GameInput(r) && r.silent && !r.touchpadClick);
        CHECK(r.look.touchX == 7 && r.look.touchY == 8 && r.look.yaw == 9 && r.look.pitch == 10 && r.look.reports == 11);
        CHECK(shared.active == kDirectSlot && shared.padLast && !shared.unplug && PadSony(shared.active));
        CHECK(!GameGetState(0,&out) && out.packet != r.counter);
        CHECK(!out.pad.buttons && !out.pad.lx && !out.pad.ly && !out.pad.rx && !out.pad.ry && !out.pad.lt && !out.pad.rt);
        publish();
        CHECK(!GameGetState(0,&out) && out.pad.buttons == 0x1000 && out.pad.lx && out.pad.lt);
        CHECK(shared.active == kDirectSlot && shared.padLast && !shared.unplug && g_order == order);
    }
    tick += 300;
    usb.online = true;
    usb.report.buttons[0] = 0x18;
    Tick();
    CHECK(shared.active == kDirectSlot+1 && !shared.unplug);
    order = g_order;
    publish(); // held through silence, no takeover from the second pad
    CHECK(shared.active == kDirectSlot+1 && !shared.unplug && g_order == order);
    bt.report.buttons[0] = 8;
    publish();
    bt.report.buttons[0] = 0x28;
    publish();
    CHECK(shared.active == kDirectSlot && !shared.unplug);
    order = g_order;
    tick += 300;
    usb.id = bt.id;
    ++usb.id.session;
    usb.report = bt.report;
    usb.report.bluetooth = false;
    Tick(); // same pad over the cable
    CHECK(shared.active == kDirectSlot+1 && !shared.unplug && g_order == order);
    usb.online = false;
    publish();
    CHECK(shared.active == kDirectSlot && !shared.unplug && g_order == order);
    ++bt.id.session;
    publish();
    CHECK(!shared.unplug && g_order == order);
    ++bt.id.session;
    ++bt.id.serial;
    publish();
    CHECK(shared.unplug);
    shared.unplug = 0;
    tick += 4999;
    Tick();
    CHECK(!shared.unplug && !GameGetState(0,&out) && !out.pad.buttons);
    ++tick;
    Tick();
    CHECK(shared.unplug && GameGetState(0,&out) == ERROR_DEVICE_NOT_CONNECTED);
    shared.unplug = 0;
    tick += 1000;
    Tick();
    CHECK(!shared.unplug && shared.active == -1 && !shared.padLast);
}
static void MovieButtons() {
    using namespace ub::dualsense;
    for (bool wireless : {false,true}) {
        Setup();
        auto& d = devices[1];
        d.online = true;
        BYTE packet[kBtInputBytes]{};
        packet[0] = wireless ? kBtReportId : kUsbInputReportId;
        auto* common = packet + (wireless ? 2 : 1);
        memset(common,128,4);
        constexpr struct { BYTE faces, menu; WORD expected; } keys[] = {
            {8,0x10,0x20}, {8,0x20,0x10}, {0x28,0,0x1000}, {0x48,0,0x2000}
        };
        for (const auto& key : keys) for (bool down : {true,false}) {
            common[7] = down ? key.faces : 8;
            common[8] = down ? key.menu : 0;
            if (wireless) WriteLe32(packet+74,Crc32WithSeed(kCrcSeedInput,packet,74));
            CHECK(DecodeInput(packet,wireless ? kBtInputBytes : kUsbInputBytes,wireless,d.report));
            Tick();
            State out{};
            CHECK(ub::Shared().active == kDirectSlot+1 && ub::Shared().padLast);
            CHECK(!GameGetState(0,&out) && out.pad.buttons == (down ? key.expected : 0));
        }
    }
}
static void Steam() {
    Setup();
    auto& shared = ub::Shared();
    auto& ds = devices[0];
    ds.online = connected[0] = connected[2] = true;
    vendor[0] = 0x28de; product[0] = 0x11ff;
    product[2] = 0x028e;
    Tick();
    State out{};
    int presses = 0;
    WORD last = 0;
    for (int i = 0; i < 32; ++i) {
        ds.report.buttons[0] = (i >= 3 && i < 9) ? 0x28 : 8;
        states[0].pad.buttons = (i >= 13 && i < 24) ? 0x1000 : 0;
        states[2].pad.buttons = (i >= 19 && i < 26) ? 0x1000 : 0;
        Tick();
        CHECK(!GameGetState(0,&out));
        if (out.pad.buttons & ~last) ++presses;
        last = out.pad.buttons;
        if (i >= 3) CHECK(shared.active == kDirectSlot);
    }
    CHECK(presses == 1);
    // A real wired Xbox 360 can have the ViGEm VID/PID.
    states[2].pad.buttons = 0x1000; Tick(60);
    CHECK(shared.active == 2 && !PadSony(2));
    ds.online = false; states[0].pad.buttons = 0x2000; Tick();
    CHECK(shared.active == 0);
}
static void Several() {
    auto& shared = ub::Shared();
    for (int first : {0,1}) {
        Setup();
        auto& a = devices[first];
        auto& b = devices[1-first];
        const int one = kDirectSlot+first, two = kDirectSlot+1-first;
        a.online = b.online = true;
        a.report.buttons[0] = 0x28;
        Tick(); CHECK(shared.active == one && PadSony(one));
        Vib v{5,6};
        GameSetState(0,&v);
        CHECK(a.motor && !b.motor);
        b.report.rx = 20;
        Tick(); CHECK(shared.active == two && !a.motor && PadSony(two));
        State out{};
        CHECK(!GameGetState(0,&out) && !out.pad.buttons && out.pad.rx < 0);
        GameSetState(0,&v); CHECK(b.motor && !a.motor);
        a.report.touchpadClick = true;
        Tick(); CHECK(shared.active == one && !b.motor);
        b.report.buttons[1] = 0x10;
        Tick(); CHECK(shared.active == two && !GameGetState(0,&out) && out.pad.buttons == 0x20);
        b.online = false; Tick(); CHECK(shared.unplug && shared.active == one);
        b.online = true; ++b.id.session; Tick();
        CHECK(shared.active == two && shared.padLast);
    }
    Setup();
    auto& bt = devices[0];
    auto& usb = devices[1];
    bt.online = true;
    bt.report.buttons[1] = 0x10;
    Tick();
    const auto order = g_order;
    usb.id = bt.id;
    usb.online = true;
    usb.report.buttons[1] = 0x10;
    Tick(); CHECK(shared.active == kDirectSlot+1 && !shared.unplug && order == g_order);
    bt.report.buttons[1] = 0; Tick();
    bt.report.buttons[1] = 0x10; Tick();
    CHECK(shared.active == kDirectSlot+1 && g_order == order);
    usb.online = false;
    Tick(); CHECK(shared.active == kDirectSlot && !shared.unplug && g_order == order);
    // Missing serial numbers do not merge two real pads.
    Setup();
    bt.online = usb.online = true;
    bt.id.serial = usb.id.serial = 0;
    Tick();
    usb.report.r2 = 180; Tick(); CHECK(shared.active == kDirectSlot+1);
    bt.report.l2 = 200; Tick(); CHECK(shared.active == kDirectSlot);
}
static void ExtraControls() {
    using namespace ub::dualsense;
    Setup();
    static PadServices svc = *direct;
    static int source = -1;
    static unsigned session;
    static uint32_t seen;
    static bool live;
    static uint8_t trigger;
    static ub::pad::Extras data;
    svc.map = [](uint8_t b) -> uint32_t {
        return (b & ub::pad::L4 ? 0x4000u : 0u) | (b & ub::pad::R4 ? ub::pad::RT : 0u) |
               (b & ub::pad::Share ? 0x10u : 0u);
    };
    svc.look = [](int slot, unsigned id, const ub::pad::Look& l, bool) { source = slot; session = id; seen = l.yaw; };
    svc.trigger = [](int, const InputReport& r) { trigger = r.r2; return r.r2; };
    direct = &svc;
    readExtras = [](ub::pad::Extras& out) { out = data; return live; };
    auto& shared = ub::Shared();
    auto& ds = devices[0];
    ds.online = true;
    ds.id.product = kProductDualSenseEdge;
    ds.report.look.yaw = 42;
    connected[0] = connected[2] = true;
    states[2].pad.buttons = 1;
    Tick();
    CHECK(shared.active == 2 && !HasExtras());
    ds.report.buttons[2] = 0x10; // unmapped L5
    Tick();
    CHECK(shared.active == 2);
    ds.report.buttons[2] = 0xc0;
    Tick();
    State out{};
    CHECK(shared.active == kDirectSlot && shared.padLast && HasExtras());
    CHECK(!GameGetState(0,&out) && out.pad.buttons == 0x4000 && out.pad.rt == 255 && trigger == 255);
    CHECK(source == kDirectSlot && session == ds.id.session && seen == 42);
    CHECK(GameGetState(1,&out) == ERROR_DEVICE_NOT_CONNECTED && source == kDirectSlot);
    ds.id.product = kProductDualSense;
    CHECK(!HasExtras() && !GameGetState(0,&out) && !out.pad.buttons && !out.pad.rt);
    ds.report.buttons[2] = 0;
    states[2].pad.buttons = 2;
    live = true;
    data.buttons = ub::pad::L4 | ub::pad::Share;
    data.look.yaw = 1234;
    Tick(); // neither of two XInput pads identified
    CHECK(shared.active == 2 && !HasExtras());
    CHECK(!GameGetState(0,&out) && out.pad.buttons == 2 && source == -1);
    vendor[0] = 0x3537; ++arrivals;
    Tick();
    CHECK(shared.active == 0 && HasExtras());
    CHECK(!GameGetState(0,&out) && out.pad.buttons == 0x4010 && source == 0 && seen == 1234);
    const unsigned first = session;
    states[2].pad.buttons = 4;
    Tick();
    CHECK(shared.active == 2 && !HasExtras() && !GameGetState(0,&out) && out.pad.buttons == 4 && source == -1);
    live = false;
    Tick();
    vendor[0] = 0;
    connected[2] = false;
    ++arrivals;
    Tick();
    live = true; // only one XInput pad, even with a separate direct pad
    data.buttons = ub::pad::R4;
    states[0].pad.buttons = 0x2000;
    Tick();
    CHECK(shared.active == 0 && HasExtras() && !GameGetState(0,&out));
    CHECK(out.pad.buttons == 0x2000 && out.pad.rt == 255 && source == 0 && session != first);
    live = false;
    CHECK(!GameGetState(0,&out) && out.pad.buttons == 0x2000 && !out.pad.rt && source == -1);
    live = true; // a pad that is clearly another one
    product[0] = ub::sony::kViGEm360;
    ++arrivals;
    Tick();
    CHECK(shared.active == 0 && !HasExtras() && !GameGetState(0,&out) && !out.pad.rt && source == -1);
    // The same button on another pad is no echo of a mapped paddle.
    live = false;
    states[0].pad.buttons = 0;
    ds.id.product = kProductDualSenseEdge;
    Tick();
    ds.report.buttons[2] = 0x40;
    Tick();
    CHECK(shared.active == kDirectSlot);
    states[0].pad.buttons = 0x4000;
    Tick();
    CHECK(shared.active == 0);
    readExtras = nullptr;
}

static void CableCalibrationFailure() {
    using namespace ub::dualsense;
    ub::pad::Calibration c;
    c.gyro[0].bias = 42;
    bool logged = false;
    static int calls;
    auto fail = [](HANDLE, PVOID p, ULONG n) -> BOOLEAN {
        ++calls;
        CHECK(*(uint8_t*)p == 5 && n == 64);
        return FALSE;
    };
    CHECK(!io::RequestBtFeature05(nullptr,64,fail,logged,nullptr,&c,false));
    CHECK(!logged && calls == 1 && c.gyro[0].bias == 0 && c.gyro[0].scale == 1./16);
}

int main() {
    State s{}; Vib v{17,0};
    for (int site : {2, 3, 0}) {
        refuse = site;
        CHECK(Early() == (refuse == 0));
        if (!refuse) Ready(); // thread creation refused
        if (refuse != 2) CHECK(GameGetState(1, &s) == ERROR_SUCCESS);
        if (!refuse) CHECK(GameSetState(2, &v) == ERROR_SUCCESS && vibrate[2] == 17);
    }
    xCaps = Caps;
    auto& shared = ub::Shared();
    states[0].pad.lx = 12000; Pass();
    CHECK(!PadVendor(-1) && !PadVendor(4) && !PadVendor(0)); // analog keyboard
    CHECK(PadVendor(1) == 0x054C && PadVendor(2) == 0x045E);
    states[1].pad.buttons = 1; Pass();
    CHECK(shared.active == 1 && shared.padLast && !GameGetState(0, &s) && s.pad.buttons == 1);
    connected[2] = false; Pass();
    CHECK(!PadVendor(2) && PadVendor(shared.active) == 0x054C);
    CHECK(shared.active == 1 && shared.padLast && !shared.unplug);
    shared.unplug = 0;
    states[0].pad.lx += 50; Pass(); CHECK(shared.active == 1);
    for (int i = 0; i < 10; ++i) { states[0].pad.lx += 100; Pass(); }
    CHECK(shared.active == 0 && !shared.padLast);
    states[0].pad.buttons = states[1].pad.buttons = 2; Pass();
    CHECK(shared.active == 1 && shared.padLast);
    states[0].pad.lt = 60; Pass(); CHECK(!shared.padLast && shared.active == 0);
    states[1].pad.rt = 60; Pass(); CHECK(shared.padLast && shared.active == 1);
    switchDuringRumble = true;
    GameSetState(0, &v); CHECK(!vibrate[1]);
    shared.active = 1; connected[1] = false; Pass();
    CHECK(!PadVendor(1) && !PadVendor(shared.active));
    CHECK(shared.unplug && !shared.padLast && shared.active == 0);
    g_sticks.store(ub::sticks::Pack({10,100,100,true}));
    states[0].pad.ry = 14000;
    CHECK(!GameGetState(0,&s) && s.pad.ry == 14000); // analog keyboard
    connected[1] = true; states[1].pad.ry = 14000; Pass();
    shared.active = 1;
    CHECK(!GameGetState(0,&s) && s.pad.ry < 0 && states[1].pad.ry == 14000);
    g_sticks.store(ub::sticks::kDefaultPacked);
    Matrix();
    Direct();
    Mixed();
    Steam();
    Several();
    Gaps();
    MovieButtons();
    ExtraControls();
    CableCalibrationFailure();
    printf("controller failures %d\n", fails);
    return fails != 0;
}
