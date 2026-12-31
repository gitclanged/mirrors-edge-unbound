// Direct DualSense input, and the game-to-controller side of force feedback.
// No engine pointers leave the game thread. Only the output worker uses COM.
#include "../core/script.h"
#include "../core/step_hooks.h"
#include "shortcuts.h"
#include "dualsense_io.h"
#include "pad_buttons.h"
#include "controller_audio.h"
#include "pad_sound.h"
#include <new>
#ifndef UB_RELEASE
#include "controller_probe.h"
#endif

namespace {
using namespace ub::controller;
using ub::At;
using ub::Global;

io::ControllerIo* pad; // process lifetime. Never join a device thread under the DLL loader lock.
io::Latest<Frame> published;
io::Latest<GUID> container[io::kMaxPads];
HANDLE wake, stop;
std::atomic<int> feel{ Full }, xboxSlot{ -1 }, wgiSlot{ -1 };
std::atomic<bool> touchpad{ true }, accepting{}, fault{};
std::atomic<int> speakerMode{ SpeakerBoth };
std::atomic<uint32_t> motors[io::kEndSlot]{};
Radio radio;
bool (*soundRadio)();
// Off, or a volume of 0, keeps every radio voice in the main mix only.
bool Speaking() { return speakerMode.load() != SpeakerOff && radio.volume.load() > 0; }

bool ReadDevice(int slot, InputReport& report, io::DeviceId& id) {
#ifndef UB_RELEASE
    if (probe::mode == 1) return false;
#endif
    auto* device = pad ? pad->ForSlot(slot) : nullptr;
    if (!device || !device->IsConnected()) return false;
    id = device->Id();
    return device->GameInput(report) && device->Session() == id.session;
}
bool Read(InputReport& report) {
    io::DeviceId id;
    return ReadDevice(kDirectSlot, report, id);
}
bool RumbleRequest(int slot, WORD left, WORD right) {
#ifndef UB_RELEASE
    if (probe::mode && slot != kDirectSlot) return true;
#endif
    const bool xbox = slot >= 0 && slot == xboxSlot.load();
    if (!io::DirectSlot(slot) && !xbox) return false;
    const uint32_t value = left | (uint32_t(right) << 16);
    motors[slot].store(value, std::memory_order_relaxed);
    if (!value && (slot != ub::Shared().active || !ub::Shared().padLast) && wake) SetEvent(wake);
    return io::DirectSlot(slot) || slot == wgiSlot.load();
}
uint8_t GunTrigger(int slot, const InputReport& input);
std::atomic<ub::pad::ButtonMap> bindings{};
uint32_t MapButtons(uint8_t extras) { return bindings.load(std::memory_order_relaxed).Map(extras); }
PadServices services{ Read, RumbleRequest, [](int slot) { xboxSlot = slot; }, [] { return feel == Off; },
                      [] { return pad ? pad->Notices() : 0u; }, GunTrigger };

bool Foreground();
bool RadioBlock(const short* pcm, unsigned frames, unsigned channels, unsigned rate, float gain, unsigned line = 1) {
    if (!pcm) {
        radio.Discard();
        return false;
    }
    const bool enabled = Speaking() && io::DirectSlot(ub::Shared().active) && accepting;
    const bool ok = enabled && radio.Push(pcm, frames, channels, rate, gain, line);
#ifndef UB_RELEASE
    static unsigned previous;
    static bool accepted;
    if (previous != line || accepted != ok) {
        const auto* device = pad ? pad->ForSlot(ub::Shared().active) : nullptr;
        ub::Log("radio %u: pad slot=%ld last=%ld connected=%d BT=%d speaker=%d feel=%d focus=%d ready=%d queued=%d",
                line, ub::Shared().active, ub::Shared().padLast, device && device->IsConnected(), device && device->IsBluetooth(),
                speakerMode.load(), feel.load(), Foreground(), int(accepting.load()), ok);
        previous = line;
        accepted = ok;
    }
#endif
    return ok;
}
// Asked by the sound module on the game thread before a line starts and every 5 ms while it plays:
// 0 = the pad does not take radio now, 1 = Both, 2 = Controller only. The main mix may be silent only for 2,
// and only while the selected DualSense is still the leading device and answered within the last 50 ms.
int RadioRoute() {
    const int mode = speakerMode.load();
    if (!pad || !Speaking() || !accepting) return SpeakerOff;
    const int slot = ub::Shared().active;
    if (!io::DirectSlot(slot)) return SpeakerOff;
    InputReport input{};
    const auto* device = pad->ForSlot(slot);
    if (!device || !device->LatestInput(input, 50)) return SpeakerOff;
    return mode;
}
bool HasSpeaker() {
    // Menu visibility depends on capability, even when output is parked.
    InputReport input{};
    io::DeviceId id;
    if (!soundRadio || !soundRadio()) return false;
    const int slot = ub::Shared().active;
    for (int i = kDirectSlot; i < io::kEndSlot; ++i) {
        if (io::DirectSlot(slot) && slot != i) continue;
        if (ReadDevice(i, input, id) && (input.bluetooth || container[i-kDirectSlot].Load() != GUID_NULL)) return true;
    }
    return false;
}

void Finish() {
    if (stop) SetEvent(stop);
    if (pad) pad->ShutdownAtProcessExit();
}

// CrashLog uses vectored exceptions and has no callback API. Signal the same
// worker on its fatal codes. Let CrashLog and the game handle the exception.
LONG CALLBACK Fault(EXCEPTION_POINTERS* e) {
    switch (e->ExceptionRecord->ExceptionCode) {
    case EXCEPTION_ACCESS_VIOLATION: case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_INT_DIVIDE_BY_ZERO: case EXCEPTION_STACK_OVERFLOW:
    case 0xC0000409: case 0xC0000374:
        fault = true;
        SetEvent(wake);
        break;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

bool Foreground() {
    DWORD pid{};
    HWND w = GetForegroundWindow();
    if (w) GetWindowThreadProcessId(w, &pid);
    return pid == GetCurrentProcessId();
}

// Written before starting a stream and only changed after joining it.
int wirelessSlot = -1;
bool FillWireless(float* mono, int8_t* haptics, double time) {
    const auto currentFrame = published.Load();
    if (currentFrame.slot != wirelessSlot || wirelessSlot != ub::Shared().active) return false;
    bool any = accepting && !radio.Empty();
    if (any) {
        for (size_t i = 0; i < kBtSoundFrames; ++i) mono[i] = radio.Next(kBtSoundRate);
        const unsigned line = radio.TakeStart();
        if (auto* device = pad->ForSlot(wirelessSlot)) device->MarkRadio(line);
#ifndef UB_RELEASE
        // A cutscene track can begin with silence. Report the first signal too.
        static unsigned waiting;
        if (line) waiting = line;
        if (waiting) {
            float peak = 0;
            for (size_t i = 0; i < kBtSoundFrames; ++i) peak = std::max(peak, std::fabs(mono[i]));
            if (line || peak > .001f)
                ub::Log("radio %u: wireless %u at %d Hz peak=%.4f", waiting, unsigned(kBtSoundFrames), kBtSoundRate, peak);
            if (peak > .001f) waiting = 0;
        }
#endif
    }
#ifndef UB_RELEASE
    if (probe::mode) probe::Heard(mono, kBtSoundFrames);
#endif
    static ReportWaves waves;
    const Frame frame = waves.Align(currentFrame, time);
    if (!io::DirectSlot(frame.slot) || !ub::Shared().padLast || feel != Full) return any;
    const uint32_t base = motors[frame.slot].load(std::memory_order_relaxed);
    for (size_t i = 0; i < kBtHapticsFrames; ++i) {
        const auto v = Audio(frame, time + double(i) / kBtHapticsRate, base);
        haptics[2 * i] = QuantizeS8(v.left);
        haptics[2 * i + 1] = QuantizeS8(v.right);
        any |= haptics[2 * i] || haptics[2 * i + 1];
    }
    return any;
}

DWORD WINAPI Output(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    const HANDLE waits[] = {stop, wake};
    const HRESULT com = RoInitialize(RO_INIT_MULTITHREADED);
    Cable cable;
    PadSound wireless;
    Xbox xbox;
    io::ControllerIo* target = nullptr;
    unsigned session = 0;
    double retry = 0;
    OutputState last = MakeGoodbyeState();
    bool sent = false, speakerOn = false;
    double faultedAt = -1;
    DWORD delay = INFINITE;
    while (WaitForMultipleObjects(2, waits, FALSE, delay) != WAIT_OBJECT_0) {
        Frame frame = published.Load();
        const double now = io::SteadyNowSec();
        const int slot = frame.slot;
        // A first-chance fault can be handled by the game. Park effects
        // immediately, but leave input available if the game continues.
        const bool park = fault.exchange(false);
        if (park) faultedAt = frame.updated;
        const bool fresh = slot >= 0 && now - frame.updated <= .2;
        const bool selected = fresh && frame.updated > faultedAt && slot == ub::Shared().active && Foreground();
        const bool effects = selected && ub::Shared().padLast && feel != Off && frame.feel != Off;
        auto* device = pad->ForSlot(slot);
        const bool voice = selected && device && Speaking();
        const bool ds = (voice || effects) && device && device->IsConnected() && frame.session == device->Session();
        const bool usb = ds && !device->IsBluetooth();
        const bool fine = effects && frame.feel == Full;
        const bool wantXbox = fine && slot == xboxSlot;
        const uint32_t base = effects ? motors[slot].load(std::memory_order_relaxed) : 0;
        delay = fresh ? 4 : INFINITE;

        const bool changed = target != device || session != frame.session;
        if (changed || !ds || (!fine && !voice) || (speakerOn && !voice)) {
            accepting = false;
            wireless.Stop();
            if (speakerOn && target) target->DiscardSound();
            radio.Clear();
            if (changed || !ds || !fine) cable.Close();
        }
        if ((changed || !ds) && sent) {
            if (target && target->IsConnected() && session == target->Session()) {
                OutputState bye = MakeGoodbyeState();
                ApplySpeaker(bye, false, false, speakerOn);
                target->SetState(bye, true, session);
            }
            sent = false;
            speakerOn = false;
        }
        if (changed) {
            session = frame.session;
            target = device;
            wirelessSlot = slot;
            retry = 0;
        }
        if (!wantXbox || slot != wgiSlot) {
            wgiSlot = -1;
            xbox.Close();
        }
        if (!effects) frame.feel = Off;
        if (wantXbox && SUCCEEDED(com)) {
            if (!xbox.pad && now >= retry) {
                if (xbox.Open()) wgiSlot = slot;
                else retry = now + 2;
            }
            if (xbox.pad && !xbox.Send(Evaluate(frame, now, base, false), base)) {
                wgiSlot = -1;
                xbox.Close();
                retry = now + 2;
            }
        }
        if (!ds) continue;
        if (usb && (fine || voice) && SUCCEEDED(com) && now >= retry && !cable.client) {
            cable.Open(container[slot-kDirectSlot].Load());
            retry = now + 3;
            // Opening a shared endpoint can block. Refresh the player and
            // session before sending any effects to it.
            continue;
        }
        if (cable.client) {
            accepting = voice;
            if (!cable.Pump(frame, now, base, accepting ? &radio : nullptr)) {
                accepting = false;
                cable.Close();
                retry = now + 3;
            }
        }
        const bool waves = !usb && fine && device->TakesSound(); // otherwise rumble
        const Mix mix = Evaluate(frame, now, base, cable.started || waves);
        const bool speakerNow = usb ? accepting.load() : voice && device->TakesSound();
        if (!speakerNow && !wireless.Playing()) radio.Clear();
        InputReport latestInput{};
        const bool headphones = speakerNow && device->LatestInput(latestInput) && latestInput.headphones;
        radio.headphones = headphones;
        OutputState steady = mix.output;
        ApplySpeaker(steady, speakerNow, headphones);
        OutputState wire = mix.output;
        ApplySpeaker(wire, speakerNow, headphones, speakerOn);
        speakerOn = speakerNow;
        if (!sent || !(wire == last)) {
            device->SetState(wire, false, session);
            last = steady;
            sent = true;
        }
        // Publish readiness only once the writer has the desired audio route.
        if (!usb) accepting = speakerNow;
        if (!usb && ((speakerNow && !radio.Empty()) || (waves && (mix.playing || base || WaveDue(frame, now))))) {
            if (!wireless.Play(*device, FillWireless)) {
                static bool warned;
                if (!warned) ub::Log("DualSense: wireless sound worker unavailable");
                warned = true;
            }
        }
    }
    accepting = false;
    wireless.Stop();
    if (sent && target && target->IsConnected() && session == target->Session()) {
        OutputState bye = MakeGoodbyeState();
        ApplySpeaker(bye, false, false, speakerOn);
        target->SetState(bye, true, session);
    }
    cable.Close();
    wgiSlot = -1;
    xbox.Close();
    xbox.api.Reset();
    if (SUCCEEDED(com)) RoUninitialize();
    return 0;
}

// Only the local pawn's script calls contribute. The existing force feedback
// waveforms still reach GameSetState, including events outside this list.
Frame current;
void* player;
void* weaponClass;
void* held;
bool layout, soundLayout;
Touch touch;
uint8_t previousMove;
double lastAmbient;

void Landed(ub::ScriptCall& c) {
    if (player && c.self == player) {
        const float height = c.field<float>(0x72C) - c.field<float>(0xF0);
        if (std::isfinite(height)) current.voices[Frame::Impact] = Landing(io::SteadyNowSec(), height);
#ifndef UB_RELEASE
        probe::Land(height);
#endif
    }
    c.original();
}
void Foot(ub::ScriptCall& c) {
    if (player && c.self == player && c.f.locals) {
        const int foot = c.local<int>(0);
        if (foot && foot >= -20 && foot <= 20)
            current.voices[Frame::Step] = { Event::Foot, io::SteadyNowSec(), foot < 0 ? .06f : .02f,
                                          foot > 0 ? .06f : .02f, HapticKind::LedgeTick };
    }
    c.original();
}
void Hit(ub::ScriptCall& c) {
    if (player && c.self == player && c.f.locals && c.local<int>(0) > 0)
        current.voices[Frame::Impact] = { Event::Hit, io::SteadyNowSec(), .55f, .48f, HapticKind::LandingMedium };
    c.original();
}
void Shot(ub::ScriptCall& c) {
    if (player && c.self == held)
        current.voices[Frame::Recoil] = Recoil(io::SteadyNowSec(), current.weapon);
    c.original();
}

// Asked every tick, looked up only when the class in the hand changes. Names keep their number for the session.
int WeaponInHand(void* weapon) {
    static unsigned known;
    static bool sniper;
    if (!weapon || !ub::IsA(weapon, weaponClass)) return NoWeapon;
    auto cls = ub::ClassOf(weapon);
    if (const unsigned id = At<unsigned>(cls, 0x2C); id != known) {
        char name[160];
        ub::ObjectPath(cls, name, sizeof name);
        known = id;
        sniper = ClassifyWeapon(name, Heavy) == Sniper;
        ub::Log("Controller: %s in hand%s", name, sniper ? ", heavy trigger" : "");
    }
    const int type = At<BYTE>(weapon, 0x460);
    return sniper && (type == Heavy || type == Light) ? Sniper : type <= Light ? type : NoWeapon;
}

struct Position { float x, y, z; };
float DistanceSquared(Position a, Position b) {
    const float x = a.x-b.x, y = a.y-b.y, z = a.z-b.z;
    return x*x + y*y + z*z;
}

// Object names live for the session. Cache by FName and outer identity,
// never keeping a pointer to a component or following a cached pointer.
Event CueEvent(void* cue) {
    struct Entry { unsigned name, outer; Event event; };
    static Entry cache[512]{};
    const unsigned id = At<unsigned>(cue, 0x2C), outer = At<unsigned>(cue, 0x28);
    const unsigned bucket = (id ^ (outer >> 5)) & 511;
    Entry* entry = &cache[bucket];
    for (unsigned i = 0; i < 4; ++i) {
        auto& e = cache[(bucket + i) & 511];
        if (id == e.name && outer == e.outer) return e.event;
        if (!e.name) { entry = &e; break; }
    }
    char name[160];
    ub::ObjectPath(cue, name, sizeof name);
    *entry = { id, outer, ClassifyCue(name) };
    return entry->event;
}

// Only already-playing, spatial game sounds are eligible. Don't scan the
// actor list or give the player advance warning of an unseen enemy.
void Surround(double now) {
    if (!soundLayout || now - lastAmbient < .05) return;
    lastAmbient = now;
    auto engine = Global<void*>(0x1FF8B20);
    auto client = engine ? At<void*>(engine, 0x2B8) : nullptr;
    if (!client || ub::VT(client, 0x12C) != 0x41B250) return;
    auto device = At<void*>(client, 0x194);
    if (!device) return;
    struct Components { void** items; int n, max; };
    const auto list = At<Components>(device, 0x48);
    if (!list.items || list.n < 1 || list.n > list.max || list.n > 1024) return;
    const auto pos = At<Position>(player, 0xE8);
    for (int i = 0; i < list.n; ++i) {
        auto c = list.items[i];
        if (!c || (At<unsigned>(c, 0x6C) & 0x8880) != 0x880) continue;
        auto cue = At<void*>(c, 0x58);
        const float d = DistanceSquared(pos, At<Position>(c, 0x118));
        if (!cue || !(d < 4000.f * 4000.f)) continue;
        const auto event = CueEvent(cue);
        if (event == Event::None) continue;
        if (event == Event::Glass) {
            if (d < 800.f * 800.f && At<float>(c, 0x104) < .08f)
                current.voices[Frame::Shatter] = { event, now, .09f, .4f, HapticKind::LandingLight };
            continue;
        }
        const float gain = .16f * (1 - std::sqrt(d) / 4000.f);
        auto& v = current.voices[Frame::Surround];
        if (v.Age(now) < 0)
            v = { event, now, gain, gain * .75f,
                  event == Event::Train ? HapticKind::TrainRumble : HapticKind::WallRun };
    }
}

void Idle(int direct) { // the selected DualSense, -1 for another device
    // A cutscene, keyboard prompt or disabled rumble can park the pawn
    // while an OpenAL voice is still playing on the selected pad.
    const auto* device = pad->ForSlot(direct);
    const bool listen = device && Speaking() && device->IsConnected();
    const int slot = listen ? direct : -1;
    const unsigned session = listen ? device->Session() : 0;
    const double now = io::SteadyNowSec();
    const bool changed = current.slot != slot || current.feel != Off || current.session != session ||
                         (listen && now - current.updated > .2);
    if (!listen && !changed) return;
    if (current.slot >= 0 && changed) motors[current.slot] = 0;
    current = {};
    current.slot = slot;
    current.session = session;
    current.updated = now;
    player = nullptr;
    published.Store(current);
    if (changed) SetEvent(wake);
}

// Called by the game's own controller poll, on the same thread as Update.
uint8_t GunTrigger(int slot, const InputReport& input) {
    static TriggerGate gate;
    static int gateSlot = -1, notes = 0;
    static uint8_t before = 0;
    if (gateSlot != slot) { gate = {}; gateSlot = slot; }
    const auto* device = pad ? pad->ForSlot(slot) : nullptr;
    // The Edge has switches that shorten the pull. Its guns could never reach the click.
    const bool gun = device && device->ProductId() != kProductDualSenseEdge && current.slot == slot && current.feel == Full &&
                     feel.load() == Full && io::SteadyNowSec() - current.updated <= .2;
    const int click = gun ? Click(current.weapon) : 0;
    const bool was = gate.down;
    const uint8_t given = gate.Pass(input.r2, click);
    // The first few pulls tell where the real pad clicks.
    if (const uint8_t state = input.r2State >> 4; click && notes < 12 && (gate.down != was || state != before)) {
        ++notes;
        ub::Log("Controller: trigger at %d of 255, click %d, %s, pad state %d stop %d", input.r2, click, gate.down ? "fires" : "waits",
                state, input.r2State & 15);
        before = state;
    }
    return given;
}

std::atomic<unsigned> motion{};
ub::pad::Spread spread;
float touchLook, gyroLook;
void (*adjustMouse)(float&, float&, bool);
bool (*exactLook)();
ub::pad::WantExtras wantExtras;

// Game thread, right in the viewport poll. Axis events with mouse names
// would clear bUsingGamepad and silence pad feedback.
void Camera(int slot, unsigned session, const ub::pad::Look& look, bool clicked) {
    if (slot < 0) { spread = {}; return; }
    const double now = ub::Now();
    auto move = spread.Poll(slot, session, look, clicked, now);
    if (!touchLook || !io::DirectSlot(slot)) move.touchX = move.touchY = 0;
    if (!gyroLook) move.yaw = move.pitch = 0;
    if (!move.Any()) return;
    void* in = ub::controllerLook();
    if (!in) { spread = {slot, session, look, now, now}; return; }
    float sx = 1, sy = 1;
    if (adjustMouse) adjustMouse(sx, sy, false);
    const unsigned flags = At<unsigned>(in,0xE4);
    const bool inverted = bool(flags & 2) != bool((flags & 1) && (At<unsigned>(in,0x170) & 4));
    const auto m = move.Mouse(touchLook, gyroLook, At<float>(in,0xF8), sx, sy, inverted);
    if (!m.x && !m.y) return;
    const bool exact = exactLook && exactLook();
    if (m.x) { At<float>(in,0x108) += m.x; if (!exact) ++At<uint8_t>(in,0x155); }
    if (m.y) { At<float>(in,0x10C) += m.y; if (!exact) ++At<uint8_t>(in,0x156); }
    if (!ub::Shared().padLast && spread.Active(move, now) && slot == ub::Shared().active)
        InterlockedExchange(&ub::Shared().padLast, 1);
}

void Demand() {
    // Always the buttons: with all of them off the menu must still know that this pad has them.
    if (wantExtras) wantExtras(gyroLook > 0, true);
}
void SetLook(float swipe, float rotation) {
    touchLook = std::clamp(swipe, 0.f, 400.f);
    gyroLook = std::clamp(rotation, 0.f, 10.f);
    const unsigned next = (touchLook ? unsigned(ub::pad::Finger) : 0) | (gyroLook ? unsigned(ub::pad::Rotation) : 0);
    if (motion.exchange(next) != next) spread = {};
    services.look = next ? Camera : nullptr;
    Demand();
}
void BindButton(unsigned i, const char* value) {
    auto b = bindings.load();
    if (!value || !b.Set(i,value)) b.Set(i,ub::pad::buttonDefaults[i]);
    bindings.store(b);
}
template<unsigned I> void ChangeButton(const char* value) { BindButton(I,value); Demand(); }
float LookValue(const char* s, float fallback) {
    char* end{};
    const float value = std::strtof(s,&end);
    return end != s && !*end && std::isfinite(value) ? value : fallback;
}
void Controls() {
    services.map = MapButtons;
    for (unsigned i = 0; i < std::size(ub::pad::buttonKeys); ++i) {
        char value[32];
        ub::CfgStr("Input",ub::pad::buttonKeys[i],ub::pad::buttonDefaults[i],value,sizeof value);
        BindButton(i,value);
    }
    ub::RegisterMenuSetting("Input","ButtonL4",ChangeButton<0>);
    ub::RegisterMenuSetting("Input","ButtonR4",ChangeButton<1>);
    ub::RegisterMenuSetting("Input","ButtonL5",ChangeButton<2>);
    ub::RegisterMenuSetting("Input","ButtonR5",ChangeButton<3>);

    auto in = ub::FindObject("Class","TdGame.TdPlayerInput");
    if (!ub::controllerLook || !in || ub::FieldOffset(in,"aMouseX") != 0x108 || ub::FieldOffset(in,"aMouseY") != 0x10C ||
        ub::FieldOffset(in,"bXAxis") != 0x155 || ub::FieldOffset(in,"bYAxis") != 0x156 ||
        ub::FieldOffset(in,"MouseSensitivity") != 0xF8 || ub::FieldOffset(in,"bUsingGamepad") != 0xE4 ||
        ub::FieldOffset(in,"bInvertMouse") != 0xE4 || ub::FieldOffset(in,"bInvertGamepadYAxis") != 0x170) {
        ub::Log("SKIP Controller look: missing player input or unexpected axis layout");
        Demand();
        return;
    }
    SetLook(ub::CfgFloat("Input","TouchLook",100), ub::CfgFloat("Input","GyroLook",0));
    ub::RegisterMenuSetting("Input","TouchLook",[](const char* s) { SetLook(LookValue(s,100), gyroLook); });
    ub::RegisterMenuSetting("Input","GyroLook",[](const char* s) { SetLook(touchLook, LookValue(s,0)); });
}

void Update() {
    const int slot = ub::Shared().active;
#ifndef UB_RELEASE
    if (probe::mode == 1) return;
#endif
    const bool ds = io::DirectSlot(slot);
    if ((!ds && (slot < 0 || slot != xboxSlot)) || !ub::Shared().padLast || !ub::controllerPlay) {
        touch = {};
        Idle(ds ? slot : -1);
        return;
    }
    InputReport input{};
    const double now = io::SteadyNowSec();
    io::DeviceId id{};
    const bool connected = ds && ReadDevice(slot, input, id);
    static int touchSlot = -1;
    static unsigned touchSession;
    if (touchSlot != slot || touchSession != id.session) touch = {};
    touchSlot = slot;
    touchSession = id.session;
    const bool useTouch = touchpad.load();
    void* pawn = ds && !connected ? nullptr : ub::controllerPlay(0, useTouch && input.touchpadClick);
    static void* touchPawn;
    if (touchPawn && touchPawn != pawn) touch.armed = false;
    touchPawn = pawn;
    if (!useTouch) touch = {};
    int action = useTouch ? touch.Update(input, pawn != nullptr, now) : 0;
    if (!pawn || action) {
        Idle(ds ? slot : -1);
        if (action) ub::controllerPlay(action, true);
        return;
    }
    const int mode = feel.load();
    if (mode == Off || (!ds && mode != Full)) { Idle(ds ? slot : -1); return; }
    const unsigned session = id.session;
    const bool changed = player != pawn || current.slot != slot || current.session != session ||
                         current.feel != mode || now - current.updated > .2;
    if (changed) {
        if (current.slot >= 0) motors[current.slot] = 0;
        current = {};
        current.slot = slot;
        current.session = session;
        current.feel = mode;
        player = pawn;
        previousMove = 0;
    }
    current.updated = now;
    if (layout && mode == Full) {
        current.health = std::clamp(At<int>(pawn, 0x2B8), 0, 100);
        auto weapon = held = At<void*>(pawn, 0x398);
        current.weapon = WeaponInHand(weapon);
        const auto movement = At<BYTE>(pawn, 0x4FE);
        if (movement != previousMove) {
            current.voices[Frame::Motion] = Movement(movement, now);
            previousMove = movement;
        }
        Surround(now);
    }
    published.Store(current);
    if (changed) SetEvent(wake);
}

void Post(float) {
    if (!pad) return;
    if (Global<int>(0x2020780)) { Finish(); return; }
#ifndef UB_RELEASE
    if (probe::mode) {
        const double start = io::SteadyNowSec();
        Update();
        probe::Tick(io::SteadyNowSec() - start, player);
        return;
    }
#endif
    Update();
}

void Events() {
    auto pawn = ub::FindObject("Class", "TdGame.TdPlayerPawn");
    weaponClass = ub::FindObject("Class", "TdGame.TdWeapon");
    layout = pawn && weaponClass && ub::FieldOffset(pawn, "Location") == 0xE8 &&
             ub::FieldOffset(pawn, "EnterFallingHeight") == 0x72C &&
             ub::FieldOffset(pawn, "Weapon") == 0x398 && ub::FieldOffset(weaponClass, "WeaponType") == 0x460;
    if (!layout) { ub::Log("SKIP Controller: unknown player layout"); return; }
    ub::HookScript("TdGame.TdPlayerPawn.Landed", Landed);
    ub::HookScript("TdGame.TdWeapon.PlayFireEffects", Shot);
    auto foot = ub::FindObject("Function", "TdGame.TdPawn.PlayFootStepSound");
    if (foot && ub::FieldOffset(foot, "FootDown") == 0)
        ub::HookScript("TdGame.TdPawn.PlayFootStepSound", Foot);
    else ub::Log("SKIP Controller: unknown footstep layout");
    auto hit = ub::FindObject("Function", "TdGame.TdPlayerPawn.TakeDamage");
    if (hit && ub::FieldOffset(hit, "Damage") == 0)
        ub::HookScript("TdGame.TdPlayerPawn.TakeDamage", Hit);
    else ub::Log("SKIP Controller: unknown hit layout");
    auto component = ub::FindObject("Class", "Engine.AudioComponent");
    auto device = ub::FindObject("Class", "Engine.AudioDevice");
    auto engine = ub::FindObject("Class", "Engine.Engine");
    soundLayout = component && device && engine && ub::FieldOffset(engine, "Client") == 0x2B8 &&
                  ub::FieldOffset(device, "AudioComponents") == 0x48 &&
                  ub::FieldOffset(component, "SoundCue") == 0x58 && ub::FieldOffset(component, "bWasPlaying") == 0x6C &&
                  ub::FieldOffset(component, "PlaybackTime") == 0x104 && ub::FieldOffset(component, "ComponentLocation") == 0x118 &&
                  ub::Same(0x41B250, "\x8B\x81\x94\x01\x00\x00\xC3", 7, "Windows audio device");
    if (!soundLayout) ub::Log("SKIP Controller: unknown audio layout");
}

bool Early() {
    return ub::CfgBool("Modules", "Input", true) &&
           ub::Offer("Controller.Pad", (void*)&services) &&
           ub::Offer("Controller.ReadDevice", (void*)ReadDevice) &&
#ifndef UB_RELEASE
           ub::Offer("Harness.Pad", (void*)probe::Hold) &&
#endif
           ub::Offer("Controller.HasSpeaker", (void*)HasSpeaker) &&
           ub::Offer("Controller.RadioRoute", (void*)RadioRoute) &&
           ub::Offer("Controller.Radio", (void*)RadioBlock);
}
void Ready() {
    if (!ub::steps::Find("XInput")) return;
    wantExtras = (ub::pad::WantExtras)ub::Want("GameSir.Want");
    adjustMouse = (decltype(adjustMouse))ub::Want("AdjustMouse");
    exactLook = (decltype(exactLook))ub::Want("ExactLook");
    Controls();
    soundRadio = reinterpret_cast<bool(*)()>(ub::Want("Sound.Radio"));
    feel = std::clamp(ub::CfgInt("Input", "ControllerFeel", Full), 0, 2);
    touchpad = ub::CfgBool("Input", "Touchpad", true);
    speakerMode = ParseSpeakerMode(long(ub::CfgInt("Input", "ControllerSpeaker", SpeakerBoth)));
    radio.volume = ParseRadioVolume(long(ub::CfgInt("Input", "ControllerVolume", 100)));
    ub::RegisterMenuSetting("Input", "ControllerFeel", [](const char* s) {
        feel = s && *s == '0' ? Off : s && *s == '1' ? Rumble : Full;
    });
    ub::RegisterMenuSetting("Input", "Touchpad", [](const char* s) { touchpad = s && *s != '0'; });
    ub::RegisterMenuSetting("Input", "ControllerSpeaker", [](const char* s) { speakerMode = ParseSpeakerMode(s); });
    ub::RegisterMenuSetting("Input", "ControllerVolume", [](const char* s) { radio.volume = ParseRadioVolume(s); });
    Events();
    io::ControllerOptions options{};
    options.motion = &motion;
    options.log = [](const char* s) { ub::Log("%s", s); };
    options.multiple = true;
    options.cablePath = [](int i, const wchar_t* path) { container[i].Store(DeviceContainer(path)); };
#ifndef UB_RELEASE
    probe::Start(options);
    if (probe::mode) services.observe = probe::Observe;
#endif
    wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    pad = new(std::nothrow) io::ControllerIo;
    if (wake && stop && pad && pad->Start(options)) {
        if (HANDLE thread = CreateThread(nullptr, 0, Output, nullptr, 0, nullptr)) {
            CloseHandle(thread);
            AddVectoredExceptionHandler(0, Fault);
            return;
        }
        pad->ShutdownAtProcessExit();
    }
    ub::Log("SKIP Controller: worker unavailable");
    pad = nullptr;
}
} // namespace
UB_MODULE(controller, "Controller", Early, Ready, nullptr, Post);
