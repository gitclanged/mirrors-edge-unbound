// Run the real output loop one wake at a time. No device, window, COM or audio stream.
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
