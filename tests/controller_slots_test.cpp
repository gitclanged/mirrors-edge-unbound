// Run the real output loop one wake at a time. No device, window, COM or audio stream.
#undef NDEBUG
#include "../src/input/dualsense_io.h"
#include "../src/input/controller_audio.h"
#include "../src/input/pad_sound.h"
#include <cassert>

namespace ub::dualsense::io {
double time;
double SimulatedTime() { return time; }
struct TestPads {
    static void Connect(ControllerIo& pad, bool wireless) {
        pad.m_session = 1; // deliberately equal across both controllers
        pad.m_connected = true;
        pad.m_bluetooth = wireless;
    }
    static void Attach(ControllerIo& root) {
        root.m_extra[0] = new ControllerIo;
        Connect(root, true);
        Connect(*root.m_extra[0], false);
    }
    static void Product(ControllerIo& pad, uint16_t id) { pad.m_pid = id; }
    static OutputState State(const ControllerIo& pad) { return pad.m_desired; }
    static int Pending(const ControllerIo& pad) { return pad.m_soundCount; }
    static void Report(ControllerIo& pad, DWORD age) {
        InputReport in{};
        in.bluetooth = true;
        pad.m_input.Store({in, GetTickCount() - age, pad.Session()});
    }
};
}
static DWORD Step();
static HRESULT NoCom() { return E_FAIL; }
#define WaitForMultipleObjects(n,h,all,delay) Step()
#define GetForegroundWindow() ((HWND)1)
#define GetWindowThreadProcessId(w,pid) (*(pid)=GetCurrentProcessId())
#define SteadyNowSec SimulatedTime
#define RoInitialize(mode) NoCom()
#include "../src/input/controller.cpp"
#undef RoInitialize
#undef SteadyNowSec
#undef GetWindowThreadProcessId
#undef GetForegroundWindow
#undef WaitForMultipleObjects

void ub::ScriptCall::original() {}
double ub::Now() { return io::time; }
bool ub::HookScript(const char*, void (*)(ScriptCall&)) { return false; }
ub::Module* ub::steps::Find(const char*) { return nullptr; }
bool ub::dualsense::PadOpus::Open() { assert(false); return false; }
bool ub::dualsense::PadOpus::Encode(const float*, uint8_t*) { assert(false); return false; }

static DWORD Step() {
    static int step = 0;
    using io::TestPads;
    auto* usb = pad->ForSlot(kDirectSlot+1);
    auto wired = TestPads::State(*usb), wireless = TestPads::State(*pad);
    auto off = [](const OutputState& s) {
        assert(s.rightTrigger == TriggerOff() && s.leftTrigger == TriggerOff());
        assert(!s.motorLeft && !s.motorRight && !s.speakerVolume && !s.audioFlags);
    };
    Frame f{};
    f.updated = io::time += .004;
    f.feel = Full;
    f.weapon = 1;
    f.session = 1;
    f.slot = kDirectSlot;
    switch (step++) {
    case 0:
        off(wired); off(wireless);
        break;
    case 1:
        assert(wireless.speakerVolume && wireless.rightTrigger != TriggerOff());
        assert(accepting && pad->QueueSound(BtSound{}));
        off(wired);
        f.slot = kDirectSlot+1;
        assert(RumbleRequest(f.slot, 0xa000, 0x7000));
        break;
    case 2:
        off(wireless);
        assert(!TestPads::Pending(*pad) && !accepting);
        assert(wired.motorLeft == 0xa0 && wired.motorRight == 0x70 && wired.rightTrigger != TriggerOff());
        break;
    case 3:
        off(wired);
        assert(accepting && wireless.speakerVolume && wireless.rightTrigger != TriggerOff());
        // The poller changed devices before the game published another frame.
        ub::Shared().active = 0;
        return WAIT_OBJECT_0+1;
    default:
        off(wired); off(wireless);
        assert(!accepting);
        return WAIT_OBJECT_0;
    }
    ub::Shared().active = f.slot;
    ub::Shared().padLast = 1;
    published.Store(f);
    return WAIT_OBJECT_0+1;
}

// What the game hears of the right trigger, through the service the input poll calls.
static void GunTriggers(io::ControllerIo& root) {
    auto given = [](int slot, int raw) { InputReport in{}; in.r2 = uint8_t(raw); return int(services.trigger(slot, in)); };
    auto rest = [&] { given(kDirectSlot, 0); };
    io::time = 50;
    current = {};
    current.slot = kDirectSlot;
    current.updated = 50;
    current.feel = Full;
    feel = Full;
    for (int weapon : {Heavy, Light, Sniper}) {
        current.weapon = weapon;
        rest();
        assert(given(kDirectSlot, 40) <= 30 && given(kDirectSlot, Click(weapon)-1) <= 30);
        assert(given(kDirectSlot, Click(weapon)) == Click(weapon));
    }
    current.weapon = NoWeapon;
    rest(); assert(given(kDirectSlot, 40) == 40);
    current.weapon = Heavy;
    rest(); feel = Rumble; assert(given(kDirectSlot, 40) == 40); // no resistance, no click
    rest(); feel = Full; assert(given(kDirectSlot, 40) == 30);
    rest(); io::time = 50.3; assert(given(kDirectSlot, 40) == 40); // the resistance is parked as well
    io::time = 50;
    rest(); io::TestPads::Product(root, kProductDualSenseEdge); assert(given(kDirectSlot, 40) == 40);
    rest(); io::TestPads::Product(root, kProductDualSense); assert(given(kDirectSlot, 40) == 30);
    assert(given(kDirectSlot+1, 40) == 40); // another pad than the one that feels the gun
    current = {};
}

// The service adds to any mouse counts already present. No key or axis
// event is needed, and neither checks nor prompts run for an idle frame.
static void CameraInput() {
    alignas(4) static unsigned char input[0x180]{};
    static int checks;
    static bool allowed;
    ub::controllerLook = []() -> void* { ++checks; return allowed ? input : nullptr; };
    adjustMouse = [](float& x, float& y, bool steep) { assert(!steep); x *= 2; y *= 2/1.78f; };
    ub::Shared().active = kDirectSlot;
    ub::Shared().padLast = 0;
    ub::pad::Look value{};
    auto poll = [&] {
        io::time += .01;
        ++value.reports;
        services.look(kDirectSlot,1,value,false);
    };
    auto& x = At<float>(input,0x108);
    auto& y = At<float>(input,0x10C);
    x = 7;
    y = 8;
    At<float>(input,0xF8) = .5f;
    At<uint8_t>(input,0x155) = 255;
    SetLook(100,1);
    poll(); poll();
    assert(!checks);
    value.touchX = 65536;
    poll();
    assert(checks == 1 && x == 7 && !ub::Shared().padLast);
    allowed = true;
    poll();
    assert(checks == 1 && x == 7);
    value.touchX += 32768;
    poll();
    assert(x == 7 + 16384 && y == 8 && ub::Shared().padLast);
    assert(At<uint8_t>(input,0x155) == 0 && At<uint8_t>(input,0x156) == 0);
    ub::Shared().padLast = 0;
    SetLook(0,0);
    assert(!services.look);
    value.pitch += 123456;
    SetLook(0,1);
    poll();
    assert(y == 8);
    for (unsigned flags : {0u,1u,2u,3u}) {
        At<unsigned>(input,0xE4) = flags;
        At<unsigned>(input,0x170) = 4;
        y = 8;
        value.pitch += 45*65536;
        poll();
        float expected = flags == 1 || flags == 2 ? -8192.f : 8192.f;
        assert(std::abs(y-8-expected) < .002f && At<unsigned>(input,0xE4) == flags);
    }
    assert(At<uint8_t>(input,0x156) == 4 && ub::Shared().padLast);
    // With the mouse module there, this movement skips the original's smoothing and must not look like mouse events.
    static int skips;
    exactLook = [] { ++skips; return true; };
    y = 8;
    value.pitch += 45*65536;
    poll();
    assert(y != 8 && skips == 1 && At<uint8_t>(input,0x155) == 0 && At<uint8_t>(input,0x156) == 4);
    poll();
    assert(skips == 1);
    exactLook = nullptr;
    SetLook(0,0);
    adjustMouse = nullptr;
    ub::controllerLook = nullptr;
}

static BOOLEAN WINAPI Address(HANDLE, PVOID data, ULONG size) {
    auto* p = static_cast<BYTE*>(data);
    assert(size == 64 && *p == 9);
    for (int i=1; i<=6; ++i) p[i] = BYTE(i);
    return TRUE;
}
int main() {
    io::EnumResult a{L"usb1"}, b{L"bt"}, c{L"USB2"};
    auto list = io::AssignPaths({}, {a,b,b});
    assert(list[0].path == a.path && list[1].path == b.path && list[2].path.empty());
    list = io::AssignPaths(list, {b,c,a});
    assert(list[0].path == a.path && list[1].path == b.path && list[2].path == c.path);
    list = io::AssignPaths(list, {c,b});
    assert(list[0].path.empty() && list[1].path == b.path && list[2].path == c.path);
    list = io::AssignPaths(list, {c,a});
    assert(list[0].path == a.path && list[1].path.empty() && list[2].path == c.path);
    assert(io::Serial(nullptr,64,Address) == 0x060504030201ULL);
    assert(!io::Serial(nullptr,4,Address) && !io::Serial(nullptr,64,nullptr));
    io::ControllerIo root;
    pad = &root;
    io::TestPads::Attach(root);
    assert(!root.ForSlot(4) && !root.ForSlot(io::kEndSlot) && !root.ForSlot(kDirectSlot+2));
    GunTriggers(root);
    CameraInput();
    ub::Shared().active = kDirectSlot;
    accepting = true;
    speakerMode = SpeakerOnly;
    assert(RadioRoute() == SpeakerOff); // no first report
    io::TestPads::Report(root, 0);
    assert(RadioRoute() == SpeakerOnly);
    for (DWORD age : {80u, 300u, 2000u}) {
        io::TestPads::Report(root, age);
        InputReport in{};
        io::DeviceId id{};
        assert(RadioRoute() == SpeakerOff && ReadDevice(kDirectSlot, in, id));
        assert(in.silent == (age > 250));
    }
    accepting = false;
    speakerMode = SpeakerBoth;
    assert(Output(nullptr) == 0);
    pad = nullptr;
}
