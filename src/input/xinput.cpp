// Controller polling and the active slot. Device prompts live in input.cpp.
//
// Stock game: polls XInput slots 0-3 on the game thread every frame, and only slot 0 can drive the player. Empty slots are slow
// to poll. Prompts show pad buttons whenever any pad sits in slot 0, whatever the player is really using. An analog keyboard
// that also presents itself as a pad (Wooting) takes slot 0, so a real pad is ignored and prompts are always pad buttons.
//
// Here: a background thread watches all slots. The pad that was used last drives the player, whichever slot it is in. Prompts follow the
// device used last, and a keyboard's own analog sticks count as the keyboard.
#include "../core/core.h"
#include "sony.h"
#include "dualsense_io.h"
#include "pad_buttons.h"
#include "sticks.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace {
using Pad = ub::dualsense::GamePad;
using ub::dualsense::kDirectSlot;
namespace io = ub::dualsense::io;
const ub::dualsense::PadServices* direct;
io::ReadSlot readDevice;
ub::pad::ReadExtras readExtras;
// Low four bits select eligible XInput slots. The rest distinguish sessions.
std::atomic<unsigned> extraRoute{};
struct State { DWORD packet; Pad pad; };
struct Vib { WORD l, r; };
struct CapsEx { BYTE type, subType; WORD flags; Pad pad; Vib vib; WORD vid, pid, version, unk1; DWORD unk2; };

using GetState_t = DWORD(WINAPI*)(DWORD, State*);
using SetState_t = DWORD(WINAPI*)(DWORD, Vib*);
using CapsEx_t = DWORD(WINAPI*)(DWORD, DWORD, DWORD, CapsEx*);
using AnalogRead_t = bool(*)(short*, short*);
using DevicesChanged_t = void(*)();
using TakeListChanged_t = bool(*)();
GetState_t xGet, originalGet; SetState_t xSet, originalSet; CapsEx_t xCaps;
AnalogRead_t analogRead;
DevicesChanged_t analogDevicesChanged;
TakeListChanged_t analogTakeListChanged;

constexpr int kVirtualKbSlot = 4, kTotalSlots = io::kEndSlot;
struct Slot {
    bool connected, keyboard, clicked;
    WORD vid, pid;
    State st;
    Pad reference;
    uint32_t extras, heldExtras;
    uint64_t order;
    double probeAt;
    io::DeviceId id;
    Pad native; // direct pads: without the extra buttons, which no mirror repeats
    WORD released;
    double releasedAt;
};
SRWLOCK g_lock = SRWLOCK_INIT;
Slot g_slot[kTotalSlots];               // 0..3 XInput, 4 direct analog keyboard, 5 onward direct DualSense
// Publish identification only on connection changes. The UI never polls XInput or waits for g_lock.
std::atomic<WORD> g_padVid[4];
std::atomic<bool> g_padSony[4];
ub::sony::State g_sony;                 // polling thread only
WORD PadVendor(int slot) {
    if (io::DirectSlot(slot)) return ub::sony::kSony;
    return unsigned(slot) < 4 ? g_padVid[slot].load(std::memory_order_relaxed) : 0;
}
bool PadSony(int slot) {
    if (io::DirectSlot(slot)) return true;
    return unsigned(slot) < 4 && g_padSony[slot].load(std::memory_order_relaxed);
}
volatile LONG g_running = 0;
volatile LONG g_virtualPacket = 0;
unsigned g_initialRumble;              // raw slots started before takeover, guarded by g_lock
uint64_t g_order;                      // polling thread only, distinct even at equal timestamps
unsigned g_arrivals;
double g_arrivedAt = -10;
bool g_hadPad, g_rescan;
WORD g_kbVid[16]; int g_kbVids;
std::atomic<bool> g_kbSlot[kTotalSlots]{};
std::atomic<int> g_directKeys{-1};
std::atomic<uint32_t> g_sticks{ ub::sticks::kDefaultPacked };
void ShapePad(Pad& p) {
    uint32_t w = g_sticks.load(std::memory_order_relaxed);
    if (w != ub::sticks::kDefaultPacked) ub::sticks::Shape(p.lx, p.ly, p.rx, p.ry, ub::sticks::Unpack(w));
}

constexpr BYTE kTriggerThreshold = 30; // FWindowsViewport::ProcessInput tests > 30
// Record meaningful movement, including slow travel over many polls. A little
// hysteresis keeps a resting stick on the edge from repeatedly taking over.
int InUse(const Pad& a, Pad& was) {
    auto trigger = [](BYTE x, BYTE& prev) {
        if (x <= kTriggerThreshold) { prev = 0; return false; }
        if (prev <= kTriggerThreshold) return true;
        if (x+4 <= prev) prev = x;
        return x >= prev + 4;
    };
    const int dead = ub::sticks::Unpack(g_sticks.load(std::memory_order_relaxed)).dead;
    auto stick = [dead](SHORT x, SHORT y, SHORT& px, SHORT& py) {
        const int peak = std::max(abs(x),abs(y));
        const double magnitude = dead < 0 ? double(peak)*peak : double(x)*x + double(y)*y;
        const double limit = dead < 0 ? ub::sticks::kMinActive : std::max(768., dead*327.68);
        if (magnitude < .64*limit*limit) { px = py = 0; return false; }
        if (abs(x-px) < 768 && abs(y-py) < 768) return false;
        // Letting go on the previous pad must not reclaim the player.
        if (int(x)*px >= 0 && int(y)*py >= 0 && abs(x) <= abs(px) && abs(y) <= abs(py)) {
            px = x; py = y;
            return false;
        }
        return magnitude >= limit*limit;
    };
    const bool press = (a.buttons & ~was.buttons) != 0;
    // All slots rearm on release. Only the winner commits a new press or
    // movement, so a held control that lost this poll can still win the next.
    was.buttons &= a.buttons;
    const bool left = trigger(a.lt, was.lt), right = trigger(a.rt, was.rt);
    const bool move = stick(a.lx, a.ly, was.lx, was.ly), look = stick(a.rx, a.ry, was.rx, was.ry);
    return press ? 2 : int(left || right || move || look);
}

// A wake-up press may already be down on the first successful read. Only
// take a baseline for modest stick offsets, which could be resting drift.
int FirstUse(const Pad& a, Pad& was) {
    was = {};
    if (std::max(abs(a.lx),abs(a.ly)) < 16384) { was.lx = a.lx; was.ly = a.ly; }
    if (std::max(abs(a.rx),abs(a.ry)) < 16384) { was.rx = a.rx; was.ry = a.ry; }
    return InUse(a, was);
}

void Identify(DWORD i, Slot& s) {
    CapsEx c{};
    if (xCaps && !(ub::Shared().testPad && i == 1) && xCaps(1, i, 0, &c) != ERROR_SUCCESS && s.connected) return;
    if (s.connected && s.vid == c.vid && s.pid == c.pid) return;
    s.vid = c.vid; s.pid = c.pid;
    s.keyboard = false;
    for (int k = 0; k < g_kbVids; ++k) if (s.vid && s.vid == g_kbVid[k]) s.keyboard = true;
    g_padVid[i].store(s.keyboard ? 0 : s.vid, std::memory_order_relaxed);
    g_kbSlot[i].store(s.keyboard, std::memory_order_relaxed);
    ub::Log("pad in slot %lu: %04X:%04X%s", i, s.vid, s.pid, s.keyboard ? " (analog keyboard)" : "");
}

// A real wired 360 and a virtual 360 can report the same IDs. Suppress a
// matching echo, but let an independent press on that slot take control.
bool Echo(const Slot& s, const Slot& hid, double now) {
    if (s.keyboard || (s.vid && !(s.vid == ub::sony::kMicrosoft && s.pid == ub::sony::kViGEm360))) return false;
    const auto& a = s.st.pad;
    const auto& pad = hid.native;
    // A short tap can be entirely over before the virtual driver reports it.
    const int recent = now - hid.releasedAt < .05 ? hid.released : 0;
    if (a.buttons) return (a.buttons & ~(pad.buttons | recent)) == 0;
    if (a.lt > kTriggerThreshold || a.rt > kTriggerThreshold)
        return (a.lt > kTriggerThreshold && pad.lt > kTriggerThreshold) ||
               (a.rt > kTriggerThreshold && pad.rt > kTriggerThreshold);
    auto same = [](SHORT x, SHORT y) { return abs(x) >= 9831 && abs(x-y) < 4096; };
    return same(a.lx,pad.lx) || same(a.ly,pad.ly) || same(a.rx,pad.rx) || same(a.ry,pad.ry);
}

bool Mirror(const Slot& s) {
    if (s.keyboard) return false;
    using namespace ub::sony;
    return (s.vid == kValve && s.pid == 0x11ff) ||
           (s.vid == kSony && (s.pid == kDualSense || s.pid == kDualSenseEdge));
}

bool DirectInput(int slot, ub::dualsense::InputReport& report, io::DeviceId& id) {
    if (readDevice) return readDevice(slot, report, id);
    return slot == kDirectSlot && direct && direct->read(report);
}

uint32_t Mapped(uint8_t buttons) {
    return buttons && direct && direct->map ? direct->map(buttons) : 0;
}
uint32_t Edge(const ub::dualsense::InputReport& report, const io::DeviceId& id) {
    return id.product == ub::dualsense::kProductDualSenseEdge ? Mapped(ub::pad::EdgeButtons(report)) : 0;
}
// A paddle is still a press if its ordinary button is already down.
// As in InUse, release immediately and commit a press only on takeover.
void ExtraUse(Slot& s, uint32_t buttons, int& activity) {
    s.extras = buttons;
    s.heldExtras &= buttons;
    if (buttons != s.heldExtras) activity = 2;
}
bool HasExtras() {
    const int slot = ub::Shared().active;
    if (io::DirectSlot(slot)) {
        ub::dualsense::InputReport r{};
        io::DeviceId id{};
        return DirectInput(slot,r,id) && id.product == ub::dualsense::kProductDualSenseEdge;
    }
    ub::pad::Extras e{};
    return unsigned(slot) < 4 && readExtras && (extraRoute.load() & (1u << slot)) && readExtras(e);
}

// Decide only after all four probes, including arrivals on this pass.
// Keep the fallback XInput state raw so releasing a paddle can't leave a
// synthetic press behind if the next game-thread XInput call fails.
void PollExtras(int* activity, unsigned fresh) {
    unsigned pads = 0, matched = 0, possible = 0;
    for (unsigned i = 0; i < 4; ++i) {
        const auto& s = g_slot[i];
        if (!s.connected || s.keyboard) continue;
        pads |= 1u << i;
        if (s.vid == 0x3537) matched |= 1u << i;
        // In Xbox One mode Windows may show its own IDs. A pad that is clearly another one never gets the G7's data.
        if (!s.vid || (s.vid == ub::sony::kMicrosoft && s.pid != ub::sony::kViGEm360)) possible |= 1u << i;
    }
    unsigned slots = matched ? matched : pads == possible ? pads : 0;
    if (slots & (slots-1)) slots = 0; // two candidates, no way to tell
    ub::pad::Extras e{};
    const bool live = slots && readExtras(e);
    // Publish eligibility even when the device hasn't sent its first
    // report. The game can then take it immediately, between two probes.
    static bool wasLive;
    const unsigned before = extraRoute.load(std::memory_order_relaxed);
    if ((before & 15) != slots || (fresh & slots) || (wasLive && !live))
        extraRoute.store(((before + 16) & ~15u) | slots);
    wasLive = live;
    const uint32_t down = live ? Mapped(e.buttons) : 0;
    for (unsigned i = 0; i < 4; ++i) {
        if (fresh & (1u << i)) g_slot[i].heldExtras = 0;
        ExtraUse(g_slot[i], slots & (1u << i) ? down : 0, activity[i]);
    }
}

bool PollDirect(int previous, int* activity, bool& changed, bool& unplugged, double now) {
    using ub::dualsense::InputReport;
    struct Sample { InputReport report; io::DeviceId id; bool ready; };
    Sample samples[io::kMaxPads]{};
    const Slot old = io::DirectSlot(previous) ? g_slot[previous] : Slot{};
    for (int i = 0; i < io::kMaxPads; ++i) {
        auto& s = samples[i];
        s.ready = DirectInput(i+kDirectSlot, s.report, s.id);
    }
    bool any = false, retained = false;
    for (int i = 0; i < io::kMaxPads; ++i) {
        auto& s = samples[i];
        const int slot = i+kDirectSlot;
        auto& ds = g_slot[slot];
        // Prefer a live transport, then USB. If both fall silent, keep
        // whichever path was selected until one starts sending again.
        if (s.ready && s.id.serial) {
            for (const auto& other : samples) {
                if (!other.ready || other.id.serial != s.id.serial || other.report.bluetooth == s.report.bluetooth) continue;
                if (s.report.silent != other.report.silent) s.ready = !s.report.silent;
                else s.ready = s.report.silent ? ds.connected : !s.report.bluetooth;
                if (!s.ready) break;
            }
        }
        const bool fresh = s.ready && (!ds.connected || ds.id.session != s.id.session);
        if (fresh || (ds.connected && !s.ready)) {
            changed = true;
            ds = {};
            ds.connected = s.ready;
            ds.id = s.id;
            ub::Log("DualSense: direct slot %d %s", slot, s.ready ? "connected" : "disconnected");
        }
        if (!s.ready) continue;
        any = true;
        // Preserve the held controls across a cable change. Never turn the
        // same physical press into another takeover or a disconnect pause.
        const bool same = old.connected && old.id.serial && old.id.serial == s.id.serial;
        if (same && fresh) {
            ds.order = old.order;
            ds.reference = old.reference;
            ds.heldExtras = old.heldExtras;
            ds.clicked = old.clicked;
        }
        retained |= same || (slot == previous && !fresh);
        // Neutral for the game, but only a real release can rearm takeover.
        if (s.report.silent) {
            ds.st.pad = ds.native = {};
            continue;
        }
        const Pad native = ToGamePad(s.report);
        const uint32_t extra = Edge(s.report,s.id);
        if (const WORD released = WORD(ds.native.buttons & ~native.buttons)) {
            ds.released = released;
            ds.releasedAt = now;
        }
        ds.st.pad = ds.native = native;
        ub::pad::ApplyButtons(ds.st.pad,extra);
        activity[slot] = fresh && !same ? FirstUse(ds.st.pad, ds.reference) : InUse(ds.st.pad, ds.reference);
        ExtraUse(ds,extra,activity[slot]);
        if (s.report.touchpadClick && !ds.clicked) activity[slot] = 2;
        ds.clicked = s.report.touchpadClick;
    }
    if (old.connected && !retained) unplugged = true;
    return any;
}

DWORD WINAPI Poll(LPVOID) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    bool first = !g_running;
    do {
        double now = ub::Now();
        const LONG previous = ub::Shared().active;
        // Windows says when a device comes or goes. XInput follows within a second or so.
        int activity[kTotalSlots]{};
        const bool listChanged = analogTakeListChanged && analogTakeListChanged();
        const unsigned notices = direct && direct->arrivals ? direct->arrivals() : 0;
        const bool arrived = listChanged || notices != g_arrivals || g_rescan;
        g_rescan = false;
        g_arrivals = notices;
        if (arrived || first) g_arrivedAt = now;
        bool unplugged = false, changed = first || arrived;
        short analogLx = 0, analogLy = 0;
        const bool analogActive = analogRead && analogRead(&analogLx, &analogLy);
        int assignedKeys = -1;
        unsigned fresh = 0;
        for (DWORD i = 0; i < 4; ++i) {
            Slot s; AcquireSRWLockShared(&g_lock); s = g_slot[i]; ReleaseSRWLockShared(&g_lock);
            if (!s.connected && !arrived && now < s.probeAt) continue;
            State st{}; bool ok = ub::Shared().testPad && i == 1 ? ub::Shared().testPad(&st) : xGet(i, &st) == ERROR_SUCCESS;
            if (!ok) {
                if (s.connected) {
                    changed = true;
                    g_rescan = true; // the receiver may have moved the pad into another slot
                    g_padVid[i].store(0, std::memory_order_relaxed);
                    g_padSony[i].store(false, std::memory_order_relaxed);
                    ub::Log("pad in slot %lu disconnected", i);
                    if (!s.keyboard && LONG(i) == previous) unplugged = true;
                }
                s.connected = false; s.st = State{};
                // Ask at once when a device comes, and again while XInput catches up. After that rarely and never all at once: empty
                // slots are slow to ask. Not never: a receiver may take a pad without Windows announcing a device.
                s.probeAt = now + (arrived || first ? .001*(i+1) : now - g_arrivedAt < 3 ? .025 : (notices ? 3 : 1.5) + .25*i);
            } else {
                if (!s.connected || arrived) {
                    const WORD vid = s.vid, pid = s.pid;
                    Identify(i, s);
                    if (!s.connected || vid != s.vid || pid != s.pid) {
                        if (s.connected && LONG(i) == previous) unplugged = true;
                        s.connected = false;
                        changed = true;
                        s.order = 0;
                    }
                }
                if (s.keyboard && analogActive && assignedKeys < 0) {
                    // One direct HID reader replaces one keyboard profile.
                    st.pad.lx = analogLx;
                    st.pad.ly = analogLy;
                    assignedKeys = int(i);
                }
                activity[i] = s.connected ? InUse(st.pad, s.reference) : FirstUse(st.pad, s.reference);
                if (!s.connected) fresh |= 1u << i;
                s.connected = true; s.st = st;
            }
            AcquireSRWLockExclusive(&g_lock); g_slot[i] = s; ReleaseSRWLockExclusive(&g_lock);
        }
        if (readExtras) PollExtras(activity, fresh);
        g_directKeys.store(assignedKeys, std::memory_order_relaxed);
        {
            Slot vs; AcquireSRWLockShared(&g_lock); vs = g_slot[kVirtualKbSlot]; ReleaseSRWLockShared(&g_lock);
            const bool wantVirtual = analogActive && assignedKeys < 0;
            if (!wantVirtual) {
                vs.connected = false; vs.keyboard = true; vs.st = State{};
            } else {
                State st{};
                st.packet = static_cast<DWORD>(InterlockedIncrement(&g_virtualPacket));
                st.pad.lx = analogLx;
                st.pad.ly = analogLy;
                if (!vs.connected) {
                    vs.connected = true; vs.keyboard = true; vs.vid = 0x31E3; vs.pid = 0;
                    vs.order = 0;
                    activity[kVirtualKbSlot] = FirstUse(st.pad, vs.reference);
                    g_kbSlot[kVirtualKbSlot].store(true, std::memory_order_relaxed);
                } else {
                    activity[kVirtualKbSlot] = InUse(st.pad, vs.reference);
                }
                vs.st = st;
            }
            AcquireSRWLockExclusive(&g_lock); g_slot[kVirtualKbSlot] = vs; ReleaseSRWLockExclusive(&g_lock);
        }
        const bool hid = PollDirect(previous, activity, changed, unplugged, now);
        if (changed) {
            if (analogDevicesChanged) analogDevicesChanged();
            if (g_sony.UpdateHid(ub::sony::ScanHid(g_kbVid, g_kbVids)) && !hid)
                ub::Log("pad: Sony and another controller connected; choose PlayStation button prompts by hand if needed");
            for (int i = 0; i < 4; ++i) {
                const auto& s = g_slot[i];
                const bool sony = s.vid == ub::sony::kSony ||
                    (!hid && g_sony.IsSonySlot(s.vid, s.keyboard, g_kbVid, g_kbVids));
                g_padSony[i].store(s.connected && !s.keyboard && sony, std::memory_order_relaxed);
            }
        }
        if (direct && changed) {
            int xbox = -1, pads = 0;
            for (int i = 0; i < 4; ++i) {
                const auto& slot = g_slot[i];
                if (!slot.connected || slot.keyboard) continue;
                ++pads;
                if (slot.vid == ub::sony::kMicrosoft && slot.pid && slot.pid != ub::sony::kViGEm360) xbox = i;
            }
            direct->xbox(pads == 1 ? xbox : -1);
        }
        // Real pads win simultaneous use. Within each class, prefer a
        // button to motion, then the most recent winner, then slot order.
        int best = -1, strongest = 0;
        AcquireSRWLockExclusive(&g_lock);
        for (int i = 0; i < kTotalSlots; ++i) if (g_slot[i].connected) {
            auto& slot = g_slot[i];
            // Hide the mirror only after the first valid HID report. Consume
            // its edges so delayed echoes cannot reclaim the active slot.
            bool hide = hid && i < 4 && Mirror(slot);
            if (hid && i < 4 && activity[i] && !hide)
                for (int j = kDirectSlot; j < kTotalSlots; ++j)
                    if (g_slot[j].connected && Echo(slot, g_slot[j], now)) hide = true;
            if (hide) {
                slot.reference = slot.st.pad;
                slot.heldExtras = slot.extras;
                slot.order = 0;
                continue;
            }
            const int rank = activity[i] ? activity[i] + 2 * !slot.keyboard : 0;
            if (best < 0 || rank > strongest || (rank == strongest &&
                (slot.order > g_slot[best].order ||
                 (slot.order == g_slot[best].order && !slot.keyboard && g_slot[best].keyboard)))) {
                strongest = rank; best = i;
            }
        }
        if (unplugged) InterlockedExchange(&ub::Shared().unplug, 1);
        if (strongest) {
            g_slot[best].order = ++g_order;
            g_slot[best].reference = g_slot[best].st.pad;
            g_slot[best].heldExtras = g_slot[best].extras;
        }
        if (strongest || unplugged || (best >= 0 && best != previous && g_slot[best].keyboard))
            InterlockedExchange(&ub::Shared().padLast, strongest && !g_slot[best].keyboard);
        LONG old = InterlockedExchange(&ub::Shared().active, best);
        const bool stopOld = old != best || (g_hadPad && !ub::Shared().padLast);
        g_hadPad = ub::Shared().padLast != 0;
        unsigned stop = 0;
        if (first) {
            stop = g_initialRumble;
            g_initialRumble = 0;
            if (best >= 0 && best < 4 && !g_slot[best].keyboard) stop &= ~(1u << best);
            InterlockedExchange(&g_running, 1);
            first = false;
        }
        ReleaseSRWLockExclusive(&g_lock);
        if (stopOld && old >= 0 && direct) direct->rumble(old, 0, 0);
        if (old >= 0 && old < 4 && stopOld && !g_slot[old].keyboard &&
            !(ub::Shared().testPad && old == 1)) { Vib off{}; xSet(old, &off); } // the game's "stop" would go to the new pad, and this one would rumble on
        if (stop) for (DWORD i = 0; i < 4; ++i) if (stop & (1u << i)) {
            Vib off{}; originalSet(i, &off);
        }
        Sleep(1);
    } while (g_running);
    return 0;
}

// Do not carry a swipe through a short switch to a pad with no motion
// source. Only the game's slot zero owns this state.
bool looking;
void StopLook() {
    if (looking && direct && direct->look) direct->look(-1,0,{},false);
    looking = false;
}

// The game's only XInputGetState call. Its slot 0 is the player. A connected pad answers in 2.4 us (empty slots take 84), so it is asked at this very
// moment. What the thread saw last can be 1 ms old, and is the answer only if the pad has just gone away.
DWORD WINAPI GameGetState(DWORD index, State* out) {
    ub::slow::Scope in(ub::Shared().watch.game, "XInputGetState");
    if (!g_running) return originalGet(index, out);
    LONG a = ub::Shared().active;
    if (index != 0) return ERROR_DEVICE_NOT_CONNECTED;
    if (a < 0 || a >= kTotalSlots) { StopLook(); return ERROR_DEVICE_NOT_CONNECTED; }
#ifndef UB_RELEASE
    const bool measuring = direct && direct->observe;
    const double start = measuring ? ub::Now() : 0;
    if (measuring && a == 1 && ub::Shared().testPad && ub::Shared().testPad(out)) {
        StopLook();
        ShapePad(out->pad);
        direct->observe(out->pad, ub::Now() - start);
        return ERROR_SUCCESS;
    }
#endif
    if (io::DirectSlot(a)) {
        ub::dualsense::InputReport report{};
        io::DeviceId id{};
        if (!DirectInput(a, report, id)) { StopLook(); return ERROR_DEVICE_NOT_CONNECTED; }
        out->packet = report.counter + (report.silent ? 256u : 0u);
        out->pad = ToGamePad(report);
        ub::pad::ApplyButtons(out->pad,Edge(report,id));
        if (direct && direct->trigger) {
            report.r2 = out->pad.rt;
            out->pad.rt = direct->trigger(a, report);
        }
        if (direct && direct->look) {
            direct->look(a, id.session, report.look, report.touchpadClick);
            looking = true;
        }
        ShapePad(out->pad);
#ifndef UB_RELEASE
        if (measuring) direct->observe(out->pad, ub::Now() - start);
#endif
        return ERROR_SUCCESS;
    }
    if (a == kVirtualKbSlot) {
        StopLook();
        short lx = 0, ly = 0;
        if (!analogRead || !analogRead(&lx, &ly)) return ERROR_DEVICE_NOT_CONNECTED;
        *out = State{};
        out->packet = static_cast<DWORD>(InterlockedIncrement(&g_virtualPacket));
        out->pad.lx = lx;
        out->pad.ly = ly;
        return ERROR_SUCCESS;
    }
    bool ok = !(ub::Shared().testPad && a == 1) && xGet(a, out) == ERROR_SUCCESS;
    if (!ok) {
        AcquireSRWLockShared(&g_lock);
        ok = g_slot[a].connected; *out = g_slot[a].st;
        ReleaseSRWLockShared(&g_lock);
    }
    bool motion = false;
    if (ok) {
        if (g_kbSlot[a].load(std::memory_order_relaxed)) {
            short lx = 0, ly = 0;
            if (a == g_directKeys.load(std::memory_order_relaxed) && analogRead && analogRead(&lx, &ly)) {
                out->pad.lx = lx;
                out->pad.ly = ly;
            }
        } else {
            const unsigned route = extraRoute.load();
            ub::pad::Extras e{};
            if (readExtras && (route & (1u << a)) && readExtras(e)) {
                ub::pad::ApplyButtons(out->pad, Mapped(e.buttons));
                if (direct && direct->look) {
                    direct->look(a, route >> 4, e.look, false);
                    motion = true;
                }
            }
            ShapePad(out->pad);
        }
    }
    if (motion) looking = true;
    else StopLook();
    return ok ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED;
}
DWORD WINAPI GameSetState(DWORD index, Vib* v) {
    ub::slow::Scope in(ub::Shared().watch.game, "XInputSetState");
    if (!g_running) {
        // The first poll can finish during the driver call. Publish the raw
        // slot under the takeover lock or stop it ourselves if routing changed.
        const DWORD result = originalSet(index, v);
        if (result != ERROR_SUCCESS || index >= 4 || !v) return result;
        const bool on = v->l || v->r;
        AcquireSRWLockExclusive(&g_lock);
        const bool stop = g_running && on && (LONG(index) != ub::Shared().active || g_slot[index].keyboard);
        if (!g_running) {
            if (on) g_initialRumble |= 1u << index;
            else g_initialRumble &= ~(1u << index);
        }
        ReleaseSRWLockExclusive(&g_lock);
        if (stop) { Vib off{}; originalSet(index, &off); }
        return result;
    }
    AcquireSRWLockShared(&g_lock);
    const LONG a = ub::Shared().active;
    const bool send = index == 0 && a >= 0 && a < 4 && g_slot[a].connected && !g_slot[a].keyboard;
    ReleaseSRWLockShared(&g_lock);
    if (!ub::Shared().padLast && v && (v->l || v->r)) return ERROR_SUCCESS;
    if (direct && v && index == 0 && (send || io::DirectSlot(a)) && direct->rumble(a, v->l, v->r)) {
        if (a != ub::Shared().active || !ub::Shared().padLast) direct->rumble(a, 0, 0);
        return ERROR_SUCCESS;
    }
    if (!send) return ERROR_SUCCESS;
    Vib quiet{};
    if (direct && direct->muted && direct->muted()) v = &quiet;
    const DWORD result = xSet(a, v);
    if (a != ub::Shared().active || !ub::Shared().padLast) { Vib off{}; xSet(a, &off); }
    return result;
}

bool Early() {
    g_sticks.store(ub::sticks::Pack({ ub::CfgInt("Input", "StickDeadZone", -1), ub::CfgInt("Input", "LookCurve", 100),
                                      ub::CfgInt("Input", "LookSpeed", 100), ub::CfgBool("Input", "InvertStick", false) }), std::memory_order_relaxed);
    char v[160]; ub::CfgStr("Input", "AnalogKeyboards", "31E3", v, sizeof v);
    for (char* c = strtok(v, ", "); c && g_kbVids < 16; c = strtok(nullptr, ", ")) g_kbVid[g_kbVids++] = (WORD)strtoul(c, nullptr, 16);
    HMODULE x = GetModuleHandleA("xinput1_3.dll");           // already loaded: the game imports it
    if (!x) return false;
    xGet = (GetState_t)GetProcAddress(x, "XInputGetState"); xSet = (SetState_t)GetProcAddress(x, "XInputSetState");
    if (!xGet || !xSet) return false;
    bool ok = ub::HookImport("XINPUT1_3.dll", (const char*)2, (void*)GameGetState, (void**)&originalGet)
           && ub::HookImport("XINPUT1_3.dll", (const char*)3, (void*)GameSetState, (void**)&originalSet);
    return ok && ub::Offer("XInput.PadVendor", (void*)PadVendor) && ub::Offer("XInput.PadSony", (void*)PadSony) &&
           ub::Offer("XInput.HasExtras", (void*)HasExtras);
}
void Ready() {
    direct = (const ub::dualsense::PadServices*)ub::Want("Controller.Pad");
    readDevice = (io::ReadSlot)ub::Want("Controller.ReadDevice");
    readExtras = (ub::pad::ReadExtras)ub::Want("GameSir.Read");
    analogRead = (AnalogRead_t)ub::Want("AnalogKeys.Read");
    analogDevicesChanged = (DevicesChanged_t)ub::Want("AnalogKeys.DevicesChanged");
    analogTakeListChanged = (TakeListChanged_t)ub::Want("AnalogKeys.TakeListChanged");
    if (HMODULE x4 = LoadLibraryA("xinput1_4.dll")) {         // the newer library also reports which device it is
        auto g = (GetState_t)GetProcAddress(x4, "XInputGetState"); auto s = (SetState_t)GetProcAddress(x4, "XInputSetState");
        if (g && s) { xGet = g; xSet = s; xCaps = (CapsEx_t)GetProcAddress(x4, (LPCSTR)108); }
    }
    if (HANDLE t = CreateThread(nullptr, 0, Poll, nullptr, 0, nullptr)) CloseHandle(t);
    else ub::Log("XInput: polling thread unavailable, keeping original controller calls");
    ub::RegisterMenuSetting("Input", "StickDeadZone", [](const char* v) { auto s = ub::sticks::Unpack(g_sticks.load()); s.dead = ub::sticks::ParseIntOr(v, -1); g_sticks.store(ub::sticks::Pack(s), std::memory_order_relaxed); });
    ub::RegisterMenuSetting("Input", "LookCurve", [](const char* v) { auto s = ub::sticks::Unpack(g_sticks.load()); s.curve = ub::sticks::ParseIntOr(v, 100); g_sticks.store(ub::sticks::Pack(s), std::memory_order_relaxed); });
    ub::RegisterMenuSetting("Input", "LookSpeed", [](const char* v) { auto s = ub::sticks::Unpack(g_sticks.load()); s.speed = ub::sticks::ParseIntOr(v, 100); g_sticks.store(ub::sticks::Pack(s), std::memory_order_relaxed); });
    ub::RegisterMenuSetting("Input", "InvertStick", [](const char* v) { auto s = ub::sticks::Unpack(g_sticks.load()); s.invert = v && *v != '0'; g_sticks.store(ub::sticks::Pack(s), std::memory_order_relaxed); });
}
} // namespace
UB_MODULE(xinput, "XInput", Early, Ready, nullptr, nullptr);
