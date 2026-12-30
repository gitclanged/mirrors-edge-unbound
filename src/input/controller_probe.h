// Test builds only. A named event starts a deterministic run after lab.ready.
// 1 = synthetic XInput, 2 = direct USB, 3 = direct Bluetooth. The same producer
// changes the low, inside-dead-zone X axis every 17 ms for latency samples.
#pragma once
namespace probe {
using namespace ub::dualsense;
inline int mode;
inline HANDLE start;
inline std::atomic<double> epoch{}, stamp[256];
inline io::Latest<GamePad> synthetic;
inline unsigned count, polls, frames, mismatches;
inline std::atomic<int> latestTag{};
inline double total, maximum, pollCost, postCost;
inline int previous = -1;
inline bool jumped;
inline std::atomic<unsigned> packets{};
inline std::atomic<double> landed{};
inline double next;

// A play script holds the pad instead: "2.0 pad <stick x> <stick y> <L2> <R2> [buttons]", 0 to 255, 128 is the middle of a stick.
// With "tap" at the end it presses the buttons for 0.15 s every 2 s by itself, also while a loading movie runs and no script does.
struct Held { uint8_t on, x, y, l2, r2, buttons[3]; };
inline std::atomic<Held> held{};
// "pad ... gone": the stand-in stops answering, as a wireless pad out of range does. Its reports stop.
inline std::atomic<bool> gone{};
inline void Hold(const char* line) {
    static constexpr struct { const char* name; int byte, mask; } known[] = {
        {"up",0,0}, {"right",0,2}, {"down",0,4}, {"left",0,6}, {"square",0,16}, {"cross",0,32}, {"circle",0,64}, {"triangle",0,128},
        {"l1",1,1}, {"r1",1,2}, {"l2",1,4}, {"r2",1,8}, {"create",1,16}, {"options",1,32}, {"l3",1,64}, {"r3",1,128}, {"touch",2,2} };
    int v[4]{128, 128, 0, 0}, used = 0;
    if (sscanf_s(line, "%d %d %d %d%n", v, v + 1, v + 2, v + 3, &used) < 4) { ub::Log("ERROR pad script: %s", line); return; }
    Held h{1, uint8_t(v[0]), uint8_t(v[1]), uint8_t(v[2]), uint8_t(v[3]), {8, 0, 0}};
    char name[16];
    for (const char* c = line + used; sscanf_s(c, " %15s%n", name, unsigned(sizeof name), &used) == 1; c += used) {
        bool found = !_stricmp(name, "tap");
        if (found) h.on = 2;
        if (!_stricmp(name, "gone")) {
            found = true;
            gone = true;
            ub::Log("pad proof: gone");
        }
        for (auto& k : known) if (!_stricmp(k.name, name)) {
            if (!k.byte && k.mask < 8) h.buttons[0] = uint8_t(h.buttons[0] & 0xF0 | k.mask); else h.buttons[k.byte] |= k.mask;
            found = true;
        }
        if (!found) ub::Log("ERROR pad script: no button %s", name);
    }
    if (h.l2 > 30) h.buttons[1] |= 4;
    if (h.r2 > 30) h.buttons[1] |= 8;
    held = h;
}
// What the wireless pad's speaker gets: one line per sound.
inline void Heard(const float* mono, size_t n) {
    static double from = -1, last; static float peak; static double sum; static unsigned heard;
    const double now = io::SteadyNowSec();
    float top = 0; for (size_t i = 0; i < n; ++i) top = std::max(top, std::fabs(mono[i]));
    if (top > .001f) {
        if (from < 0) { from = now; peak = 0; sum = 0; heard = 0; ub::Log("pad proof: speaker starts"); }
        last = now; peak = std::max(peak, top);
        for (size_t i = 0; i < n; ++i) sum += double(mono[i]) * mono[i];
        heard += unsigned(n);
    } else if (from >= 0 && now - last > .4) {
        ub::Log("pad proof: speaker had %.2f s, loudest %.2f, average %.3f", last - from, peak, heard ? std::sqrt(sum / heard) : 0.);
        from = -1;
    }
}

inline DWORD Read(HANDLE stop, uint8_t* bytes, DWORD& n) {
    if (WaitForSingleObject(stop, 1) != WAIT_TIMEOUT) return ERROR_OPERATION_ABORTED;
    if (gone) return ERROR_TIMEOUT; // nothing arrives; the reader tries again in 20 ms
    const double now = io::SteadyNowSec();
    if (!epoch && WaitForSingleObject(start, 0) == WAIT_OBJECT_0) epoch = now;
    const double t = epoch ? now - epoch : -1;
    static unsigned char seq;
    n = mode == 3 ? kBtInputBytes : kUsbInputBytes;
    std::memset(bytes, 0, n);
    bytes[0] = mode == 3 ? kBtReportId : kUsbInputReportId;
    auto p = bytes + (mode == 3 ? 2 : 1);
    p[0] = p[1] = p[2] = p[3] = 128;
    p[6] = ++seq;
    p[7] = 8;
    p[32] = p[36] = 128;
    if (const Held h = held; h.on) {
        p[0] = h.x; p[1] = h.y; p[4] = h.l2; p[5] = h.r2;
        static double tapping; static bool down;
        if (h.on != 2) tapping = 0;
        else if (!tapping) tapping = now;
        const bool press = h.on != 2 || std::fmod(now - tapping, 2) > 1.85;
        if (press) std::memcpy(p + 7, h.buttons, sizeof h.buttons);
        if (h.on == 2 && press != down) ub::Log("pad proof: tap %s", press ? "down" : "up");
        down = h.on == 2 && press;
    } else if (t >= 0) {
        p[1] = t < .50 ? 0 : 128;
        p[8] = t > .17 && t < .32 ? 1 : 0;
        const unsigned tag = unsigned(t / .017) % 17;
        static int old = -1;
        p[2] = uint8_t(120 + tag);
        if (old != p[2]) { old = p[2]; stamp[old] = now; latestTag = old; }
    }
    if (mode == 3) WriteLe32(bytes + 74, Crc32WithSeed(kCrcSeedInput, bytes, 74));
    if (mode == 1) {
        InputReport r{};
        DecodeInput(bytes, n, false, r);
        synthetic.Store(ToGamePad(r));
    }
    return ERROR_SUCCESS;
}

inline DWORD Write(const uint8_t* data, DWORD size) {
    ++packets;
    if (data[0] != kBtReportId && data[0] != kUsbOutputReportId) return ERROR_SUCCESS; // wireless sound
    const double age = io::SteadyNowSec() - landed.load();
    if (age >= 0 && age < .15) {
        auto p = data + (mode == 3 ? 3 : 1);
        const bool crc = mode != 3 || ReadLe32(data + 74) == Crc32WithSeed(kCrcSeedOutput, data, 74);
        ub::Log("pad proof: +%.3f report %02X size %lu valid %d motors %u,%u triggers %02X,%02X red %u",
                age, data[0], size, crc, p[3], p[2], p[21], p[10], p[44]);
    }
    return ERROR_SUCCESS;
}
inline void Land(float height) {
    if (!mode || !epoch) return;
    landed = io::SteadyNowSec();
    ub::Log("pad proof: landing height %.1f", height);
}
inline bool XInput(void* out) {
    struct State { DWORD packet; GamePad pad; };
    const State value{ GetTickCount(), synthetic.Load() };
    std::memcpy(out, &value, sizeof value);
    return true;
}
inline void Observe(const GamePad& p, double cost) {
    if (!epoch) return;
    // A report generated during the poll also counts as a mismatch.
    // This is a conservative check against the producer at poll completion.
    const int tag = 128 + int(std::lround(p.rx / 258.0));
    if (latestTag != tag) ++mismatches;
    ++polls;
    pollCost += cost;
    if ((p.buttons & 256) && !jumped) {
        jumped = true;
        ub::Log("pad proof: jump button %04X, forward %d", p.buttons, p.ly);
    }
    if (tag == previous || tag < 120 || tag > 136) return;
    previous = tag;
    double t = stamp[tag];
    const double age = io::SteadyNowSec() - t;
    if (t && age >= 0 && age < .2) {
        ++count;
        total += age;
        maximum = std::max(maximum, age);
    }
}
inline void Tick(double cost, void* pawn) {
    if (!epoch) return;
    ++frames;
    postCost += cost;
    const double t = io::SteadyNowSec() - epoch;
    if (t < next) return;
    next = t + (t < 1.5 ? .15 : 2.);
    if (!pawn && ub::controllerPlay) pawn = ub::controllerPlay(0, true);
    float xyz[3]{};
    if (pawn) std::memcpy(xyz, static_cast<char*>(pawn) + 0xE8, sizeof xyz);
    ub::Log("pad proof: t %.2f mode %d slot %ld last %ld pawn %d xyz %.1f %.1f %.1f packets %u samples %u mean %.4f ms max %.4f ms polls %u poll %.4f us post %.4f us tag differences %u",
            t, mode, ub::Shared().active, ub::Shared().padLast, pawn != nullptr, xyz[0], xyz[1], xyz[2],
            packets.load(), count, count ? total * 1000 / count : 0., maximum * 1000, polls,
            polls ? 1e6 * pollCost / polls : 0., 1e6 * postCost / frames, mismatches);
}
inline void Start(io::ControllerOptions& opts) {
    mode = ub::CfgInt("Harness", "ControllerProbe", 0);
    if (!mode) return;
    wchar_t name[80];
    swprintf_s(name, L"unbound_pad_%lu", GetCurrentProcessId());
    start = CreateEventW(nullptr, TRUE, FALSE, name);
    static const io::TestDevice fake{mode == 3, [] { return true; }, Read, Write};
    opts.test = &fake;
    if (mode == 1) ub::Shared().testPad = XInput;
    ub::Log("pad proof: mode %d, simulated devices only", mode);
}
} // namespace probe
