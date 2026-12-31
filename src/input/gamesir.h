// GameSir G7 Pro. The Windows GIP callback already removed the four wire header bytes.
#pragma once
#include "pad_motion.h"
#include <cstddef>

namespace ub::gamesir {
constexpr uint16_t Vendor = 0x3537, XInputProduct = 0x100a;

// G7 InputBridge, G7DeviceCatalog.cs. 1004 also names a T4 Kaleid, so require a G7 Pro product string.
constexpr bool Gip(uint16_t vid, uint16_t pid) {
    return vid == Vendor && (pid == 0x106b || pid == 0x1003 || pid == 0x1004);
}

// Deadband, models/g7pro/protocol.py. Other editions and modes are inventory only.
constexpr bool Known(uint16_t vid, uint16_t pid) {
    if (vid != Vendor) return false;
    if (pid == XInputProduct || Gip(vid, pid)) return true;
    constexpr uint16_t more[] = {0x109b,0x109c,0x10ba,0x10bb,0x10a7,0x10a8,0x10a9,0x105d,0x105e,0x106a,0x1022};
    for (auto id : more) if (pid == id) return true;
    return false;
}

// G7SessionSetup.HandshakePackets, high bytes of the two motors. No settings writes.
struct Pair {
    uint8_t left, right;
    constexpr uint16_t LeftMotor() const { return uint16_t(left << 8); }
    constexpr uint16_t RightMotor() const { return uint16_t(right << 8); }
};
constexpr Pair sequence[] = {{'g','a'}, {}, {'m','e'}, {}, {'s','i'}, {}, {'r','a'}, {}, {'p','p'}};
constexpr unsigned spacingMs = 20, returnMs = 15000, heartbeatMs = 250;

// Wakes for unrelated events must not extend a USB or heartbeat deadline.
constexpr unsigned RemainingMs(uint64_t deadline, uint64_t now) {
    return now < deadline ? unsigned(deadline - now) : 0;
}

// Never integrate across a fresh attachment, a backwards timestamp or a long gap.
constexpr double SampleDt(double previous, double now) {
    return previous > 0 && now > previous && now <= previous + .040 ? now - previous : 0;
}
constexpr bool Fresh(double received, double now) {
    return now >= received && now <= received + .150;
}

struct SwitchState {
    uint16_t vid{}, pid{}; // the XInput slot itself
    bool enabled{}, wanted{}, front{}, uniqueUsbMatch{}, tried{};
};
constexpr bool MaySwitch(SwitchState s) {
    return s.vid == Vendor && s.pid == XInputProduct && s.enabled && s.wanted && s.front &&
           s.uniqueUsbMatch && !s.tried;
}

struct Reading {
    float dps[3]{}, g[3]{};
    uint8_t buttons{};
};

// Protocol.cs and VendorProtocol.h. Both triples are signed little endian. GyroCalibration.cs
// identifies a flat turn as Y with some Z. Rotate the gyro into the accelerometer frame first.
// Models.cs maps G7 (X,Y,Z) to Triton (X,-Z,Y). SDL_hidapi_steam_triton.c reads (X,Z,-Y),
// restoring G7 order and signs for both sensors. BridgeSettings specifies 8192 counts/g.
// These are reference values, still to be measured on the owner's pad.
constexpr bool Decode(unsigned messageClass, uint8_t id, const uint8_t* p, size_t n, Reading& value) {
    if (messageClass || id != 0x10 || !p || n != 60 || p[0] != 0xe0) return false;
    auto word = [p](int i) { return int16_t(p[i] | (p[i+1] << 8)); };
    constexpr float c = .99002366f, s = .14090123f; // cos and sin of 8.1 degrees
    const float x = word(13), y = word(15), z = word(17);
    constexpr float countsPerDps = 1000.f / 70; // ST LSM6DS at +/-2000 deg/s, 70 mdps per count
    value = {{x / countsPerDps, (c*y + s*z) / countsPerDps, (c*z - s*y) / countsPerDps},
             {word(19) / 8192.f, word(21) / 8192.f, word(23) / 8192.f}, 0};
    // Physical, before profile remapping. The next two bytes are analog triggers.
    if (p[53] & 0x08) value.buttons |= pad::L4;
    if (p[53] & 0x10) value.buttons |= pad::R4;
    if (p[54] & 0x01) value.buttons |= pad::L5;
    if (p[54] & 0x02) value.buttons |= pad::R5;
    if (p[53] & 0x02) value.buttons |= pad::Share;
    return true;
}

struct MotionSink {
    pad::Look look{};
    pad::Gyro gyro{.offset = 3}; // no factory calibration in the packets
    void Sample(const float dps[3], const float g[3], double dt) {
        gyro.Step(look, {dps[0],dps[1],dps[2]}, {g[0],g[1],g[2]}, dt);
        ++look.reports;
    }
};
} // namespace ub::gamesir
