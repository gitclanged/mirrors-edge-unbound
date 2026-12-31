// Pure DualSense (054C:0CE6) and DualSense Edge (054C:0DF2) HID protocol, adaptive triggers,
// input report decoder, haptics waveform generator, and connection/goodbye state machine.
//
// Own implementation from public protocol descriptions (no GPL code copied):
// - Common 47-byte output payload & input report offsets: cross-checked between Linux kernel
//   hid-playstation documentation (dualsense_output_report_common / dualsense_input_report) and
//   SDL's DS5EffectsState_t / GameController wiki notes. Name differences:
//     offset 0..1:   valid_flag0 / valid_flag1 (Linux) vs ucEnableBits1 / ucEnableBits2 (SDL)
//     offset 7:      audio_control (Linux) vs ucAudioEnableBits (SDL)
//     offset 8..9:   mute_button_led / power_save_control (Linux) vs ucMicLightMode / ucAudioMuteBits (SDL)
//     offset 10..31: reserved2[0..21] (Linux) vs rgucRightTriggerEffect[11] & rgucLeftTriggerEffect[11] (SDL)
//     offset 32..36: reserved2[22..26] (Linux) vs rgucUnknown1[0..4] (SDL) vs host_timestamp (32..35) &
//                    motor_power_reduction (36) in community HID tables
//     offset 37..38: audio_control2 / valid_flag2 (Linux) vs rgucUnknown1[5] / ucLedFlags (SDL)
//     offset 41..46: lightbar_setup, led_brightness, player_leds, lightbar_red/green/blue (Linux) vs
//                    ucLedAnim, ucLedBrightness, ucPadLights, ucLedRed/Green/Blue (SDL)
// - Official 10-zone adaptive trigger encodings (0x05 Off, 0x21 Feedback, 0x25 Weapon, 0x26 Vibration):
//   John "Nielk1" Klein's MIT-licensed ExtendInput TriggerEffectGenerator notes & Apple GCDualSenseAdaptiveTrigger.
//   Older unmasked raw modes (0x01, 0x02, 0x06) bypass firmware stiffness limits and are intentionally unused.
// - Windows HID buffer sizing notes: hidapi Windows backend documentation (WriteFile expects OutputReportByteLength).
// - Bluetooth sound and haptics (reports 0x32, 0x36, 0x39): facts from DS5Dongle, SAxense, ds5haptics and
//   dualsense-bluetooth-audio. See docs/dev/WIRELESS_PAD.md for who says what.
#pragma once

#include "pad_look.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ub::dualsense {

constexpr uint16_t kVendorSony = 0x054C;
constexpr uint16_t kProductDualSense = 0x0CE6;
constexpr uint16_t kProductDualSenseEdge = 0x0DF2;

constexpr uint8_t kUsbInputReportId = 0x01;
constexpr uint8_t kUsbOutputReportId = 0x02;
constexpr uint8_t kBtReportId = 0x31;
constexpr uint8_t kBtCalibrationFeatureId = 0x05;

constexpr size_t kCommonOutputBytes = 47;
constexpr size_t kUsbOutputBytes = 48;     // Report ID 0x02 + 47-byte common state
constexpr size_t kBtOutputBytes = 78;      // Report ID 0x31 + seq + tag 0x10 + 47-byte common + 24 zero + 4 CRC
constexpr size_t kCommonInputBytes = 63;
constexpr size_t kUsbInputBytes = 64;      // Report ID 0x01 + 63-byte common input
constexpr size_t kBtInputBytes = 78;       // Report ID 0x31 + seq_tag + 63-byte common input + 9 reserved + 4 CRC
constexpr size_t kBtFeature05Bytes = 41;   // Feature report 0x05 switches BT pad into extended 0x31 input mode

constexpr uint8_t kBtOutputTag = 0x10;
constexpr uint8_t kCrcSeedInput = 0xA1;
constexpr uint8_t kCrcSeedOutput = 0xA2;
constexpr uint8_t kCrcSeedFeature = 0xA3;

// flags0 (offset 0 of common output state)
constexpr uint8_t kFlag0CompatRumble = 0x01;
constexpr uint8_t kFlag0HapticsSelect = 0x02;
constexpr uint8_t kFlag0RightTrigger = 0x04;
constexpr uint8_t kFlag0LeftTrigger = 0x08;
constexpr uint8_t kFlag0HeadphoneVol = 0x10;
constexpr uint8_t kFlag0SpeakerVol = 0x20;
constexpr uint8_t kFlag0MicVol = 0x40;
constexpr uint8_t kFlag0AudioControl = 0x80;

// flags1 (offset 1 of common output state)
constexpr uint8_t kFlag1MuteLight = 0x01;
constexpr uint8_t kFlag1PowerSave = 0x02;
constexpr uint8_t kFlag1LightBar = 0x04;
constexpr uint8_t kFlag1ReleaseLights = 0x08;
constexpr uint8_t kFlag1PlayerLights = 0x10;
constexpr uint8_t kFlag1MotorPower = 0x40;
constexpr uint8_t kFlag1AudioControl2 = 0x80;

// flags2 (offset 38 of common output state)
constexpr uint8_t kFlag2LightBarSetup = 0x02;
constexpr uint8_t kFlag2CompatRumbleNew = 0x04;

// The pad plays Bluetooth sound in slots of 64 / 6000 s: 32 stereo haptic frames at 3000 Hz and one Opus frame
// of 480 samples. An Opus frame is nominally 10 ms, so its samples have to be made at 45000 Hz to keep the pitch.
constexpr int kBtHapticsRate = 3000;
constexpr int kBtSoundRate = 45000;
constexpr size_t kBtHapticsFrames = 32;
constexpr size_t kBtHapticsPcmBytes = kBtHapticsFrames * 2;
constexpr size_t kBtSoundFrames = 480;
constexpr size_t kBtOpusBytes = 200;
constexpr double kBtSlotSec = double(kBtHapticsFrames) / kBtHapticsRate;

constexpr bool IsDualSenseProduct(uint16_t vid, uint16_t pid) {
    return vid == kVendorSony && (pid == kProductDualSense || pid == kProductDualSenseEdge);
}

constexpr bool IsGamepadHidUsage(uint16_t usagePage, uint16_t usage) {
    return usagePage == 0x0001 && (usage == 0x0004 || usage == 0x0005);
}

// IEEE 802.3 reflected CRC-32 (poly 0xEDB88320, init 0xFFFFFFFF, final XOR 0xFFFFFFFF).
constexpr uint32_t Crc32Update(uint32_t state, const uint8_t* data, size_t len) {
    uint32_t crc = state;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return crc;
}

constexpr uint32_t Crc32(const uint8_t* data, size_t len) {
    return ~Crc32Update(0xFFFFFFFFu, data, len);
}

constexpr uint32_t Crc32WithSeed(uint8_t seed, const uint8_t* data, size_t len) {
    const uint8_t prefix[1] = { seed };
    const uint32_t afterSeed = Crc32Update(0xFFFFFFFFu, prefix, 1);
    return ~Crc32Update(afterSeed, data, len);
}

inline void WriteLe32(uint8_t* dst, uint32_t v) {
    dst[0] = static_cast<uint8_t>(v & 0xFFu);
    dst[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    dst[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    dst[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

inline uint32_t ReadLe32(const uint8_t* src) {
    return static_cast<uint32_t>(src[0]) |
           (static_cast<uint32_t>(src[1]) << 8) |
           (static_cast<uint32_t>(src[2]) << 16) |
           (static_cast<uint32_t>(src[3]) << 24);
}

// 11-byte adaptive trigger parameter block (mode byte + 10 parameter bytes).
struct TriggerEffect {
    std::array<uint8_t, 11> bytes{};
    constexpr bool operator==(const TriggerEffect& o) const { return bytes == o.bytes; }
};

// Official mode 0x05: release resistance and return trigger actuator to rest.
constexpr TriggerEffect TriggerOff() {
    TriggerEffect e{};
    e.bytes[0] = 0x05;
    return e;
}

// Official mode 0x21 (Feedback) over zones [start..end] in 0..9 with strength in 1..8 (<=0 returns Off).
// Never exceeds Sony's documented 3-bit per-zone force limit (0..7 = strength - 1).
constexpr TriggerEffect TriggerSection(int start, int end, int strength) {
    if (strength <= 0) return TriggerOff();
    const int s = std::clamp(start, 0, 9);
    const int e = std::clamp(end, 0, 9);
    if (s > e) return TriggerOff();
    const uint32_t force3 = static_cast<uint32_t>(std::clamp(strength, 1, 8) - 1) & 0x07u;

    uint16_t zones = 0;
    uint32_t forces = 0;
    for (int z = s; z <= e; ++z) {
        zones |= static_cast<uint16_t>(1u << z);
        forces |= (force3 << (3 * z));
    }

    TriggerEffect out{};
    out.bytes[0] = 0x21;
    out.bytes[1] = static_cast<uint8_t>(zones & 0xFFu);
    out.bytes[2] = static_cast<uint8_t>((zones >> 8) & 0xFFu);
    out.bytes[3] = static_cast<uint8_t>(forces & 0xFFu);
    out.bytes[4] = static_cast<uint8_t>((forces >> 8) & 0xFFu);
    out.bytes[5] = static_cast<uint8_t>((forces >> 16) & 0xFFu);
    out.bytes[6] = static_cast<uint8_t>((forces >> 24) & 0xFFu);
    return out;
}

// Constant resistance from start zone (0..9) through the end of travel (zone 9), strength 0..8.
constexpr TriggerEffect TriggerConstant(int start, int strength) {
    return TriggerSection(std::clamp(start, 0, 9), 9, strength);
}

// Official mode 0x25 (Weapon click): documented start in 2..7, end in (start+1)..8, strength in 1..8 (<=0 returns Off).
constexpr TriggerEffect TriggerWeapon(int start, int end, int strength) {
    if (strength <= 0) return TriggerOff();
    const int s = std::clamp(start, 2, 7);
    const int e = std::clamp(end, s + 1, 8);
    const uint16_t mask = static_cast<uint16_t>((1u << s) | (1u << e));
    const uint8_t force3 = static_cast<uint8_t>((std::clamp(strength, 1, 8) - 1) & 0x07);

    TriggerEffect out{};
    out.bytes[0] = 0x25;
    out.bytes[1] = static_cast<uint8_t>(mask & 0xFFu);
    out.bytes[2] = static_cast<uint8_t>((mask >> 8) & 0xFFu);
    out.bytes[3] = force3;
    return out;
}

// Official mode 0x26 (Vibration): zones [start..end] in 0..9, strength (amplitude) 1..8, frequency 1..255 Hz.
constexpr TriggerEffect TriggerVibration(int start, int end, int strength, int frequency) {
    if (strength <= 0 || frequency <= 0) return TriggerOff();
    const int s = std::clamp(start, 0, 9);
    const int e = std::clamp(end, 0, 9);
    if (s > e) return TriggerOff();
    const uint32_t amp3 = static_cast<uint32_t>(std::clamp(strength, 1, 8) - 1) & 0x07u;
    const uint8_t freq8 = static_cast<uint8_t>(std::clamp(frequency, 1, 255));

    uint16_t zones = 0;
    uint32_t amps = 0;
    for (int z = s; z <= e; ++z) {
        zones |= static_cast<uint16_t>(1u << z);
        amps |= (amp3 << (3 * z));
    }

    TriggerEffect out{};
    out.bytes[0] = 0x26;
    out.bytes[1] = static_cast<uint8_t>(zones & 0xFFu);
    out.bytes[2] = static_cast<uint8_t>((zones >> 8) & 0xFFu);
    out.bytes[3] = static_cast<uint8_t>(amps & 0xFFu);
    out.bytes[4] = static_cast<uint8_t>((amps >> 8) & 0xFFu);
    out.bytes[5] = static_cast<uint8_t>((amps >> 16) & 0xFFu);
    out.bytes[6] = static_cast<uint8_t>((amps >> 24) & 0xFFu);
    out.bytes[9] = freq8;
    return out;
}

constexpr TriggerEffect TriggerVibration(int start, int strength, int frequency) {
    return TriggerVibration(std::clamp(start, 0, 9), 9, strength, frequency);
}

// Common 47-byte output payload offsets (relative to start of common block).
enum CommonOffset : size_t {
    kOffFlags0 = 0,
    kOffFlags1 = 1,
    kOffMotorRight = 2,
    kOffMotorLeft = 3,
    kOffHeadphoneVolume = 4,
    kOffSpeakerVolume = 5,
    kOffMicVolume = 6,
    kOffAudioFlags = 7,
    kOffMuteLight = 8,
    kOffPowerSave = 9,
    kOffRightTrigger = 10, // 10..20 (11 bytes)
    kOffLeftTrigger = 21,  // 21..31 (11 bytes)
    kOffHostTime = 32,     // 32..35 (4 bytes LE)
    kOffMotorPower = 36,
    kOffAudioControl2 = 37,
    kOffFlags2 = 38,
    kOffReserved39 = 39,   // 39..40 (2 zero bytes)
    kOffLightBarSetup = 41,
    kOffBrightness = 42,
    kOffPlayerLights = 43,
    kOffRed = 44,
    kOffGreen = 45,
    kOffBlue = 46,
};

struct OutputState {
    uint8_t flags0{};
    uint8_t flags1{};
    uint8_t motorRight{};      // light / high-frequency motor
    uint8_t motorLeft{};       // strong / low-frequency motor
    uint8_t headphoneVolume{};
    uint8_t speakerVolume{};
    uint8_t micVolume{};
    uint8_t audioFlags{};
    uint8_t muteLight{};       // 0 = off, 1 = solid, 2 = pulse
    uint8_t powerSave{};
    TriggerEffect rightTrigger{ TriggerOff() };
    TriggerEffect leftTrigger{ TriggerOff() };
    uint32_t hostTime{};
    uint8_t motorPower{};      // low nibble rumble reduction 0..7, high nibble trigger reduction 0..7
    uint8_t audioControl2{};
    uint8_t flags2{};
    uint8_t lightBarSetup{};
    uint8_t brightness{};
    uint8_t playerLights{};
    uint8_t red{};
    uint8_t green{};
    uint8_t blue{};

    constexpr bool operator==(const OutputState&) const = default;
};

// Clean goodbye state: motors 0, both adaptive triggers actively parked (0x05), and lightbar/LED control released to firmware.
constexpr OutputState MakeGoodbyeState() {
    OutputState s{};
    s.flags0 = kFlag0CompatRumble | kFlag0HapticsSelect | kFlag0RightTrigger | kFlag0LeftTrigger;
    s.flags1 = kFlag1ReleaseLights;
    s.flags2 = kFlag2CompatRumbleNew;
    s.rightTrigger = TriggerOff();
    s.leftTrigger = TriggerOff();
    return s;
}

inline void PackCommonOutput(const OutputState& s, uint8_t out[kCommonOutputBytes]) {
    std::memset(out, 0, kCommonOutputBytes);
    out[kOffFlags0] = s.flags0;
    out[kOffFlags1] = s.flags1;
    out[kOffMotorRight] = s.motorRight;
    out[kOffMotorLeft] = s.motorLeft;
    out[kOffHeadphoneVolume] = s.headphoneVolume;
    out[kOffSpeakerVolume] = s.speakerVolume;
    out[kOffMicVolume] = s.micVolume;
    out[kOffAudioFlags] = s.audioFlags;
    out[kOffMuteLight] = s.muteLight;
    out[kOffPowerSave] = s.powerSave;
    std::memcpy(out + kOffRightTrigger, s.rightTrigger.bytes.data(), 11);
    std::memcpy(out + kOffLeftTrigger, s.leftTrigger.bytes.data(), 11);
    WriteLe32(out + kOffHostTime, s.hostTime);
    out[kOffMotorPower] = s.motorPower;
    out[kOffAudioControl2] = s.audioControl2;
    out[kOffFlags2] = s.flags2;
    out[kOffLightBarSetup] = s.lightBarSetup;
    out[kOffBrightness] = s.brightness;
    out[kOffPlayerLights] = s.playerLights;
    out[kOffRed] = s.red;
    out[kOffGreen] = s.green;
    out[kOffBlue] = s.blue;
}

// Builds USB output report 0x02 (48 protocol bytes, zero-padded to reportLen >= 48 for HIDP_CAPS.OutputReportByteLength).
// Returns the number of bytes prepared in `out`, or 0 if `cap` is too small.
inline size_t BuildUsbOutput(const OutputState& s, uint8_t* out, size_t cap, size_t reportLen = kUsbOutputBytes) {
    const size_t total = std::max(reportLen, kUsbOutputBytes);
    if (!out || cap < total) return 0;
    std::memset(out, 0, total);
    out[0] = kUsbOutputReportId;
    PackCommonOutput(s, out + 1);
    return total;
}

// Builds Bluetooth output report 0x31 (78 protocol bytes with CRC-32 over 0xA2 + bytes 0..73 at 74..77 LE,
// zero-padded to reportLen >= 78 when Windows WriteFile requests HIDP_CAPS.OutputReportByteLength = 547).
inline size_t BuildBtOutput(const OutputState& s, uint8_t seq, uint8_t* out, size_t cap, size_t reportLen = kBtOutputBytes) {
    const size_t total = std::max(reportLen, kBtOutputBytes);
    if (!out || cap < total) return 0;
    std::memset(out, 0, total);
    out[0] = kBtReportId;
    out[1] = static_cast<uint8_t>((seq & 0x0Fu) << 4);
    out[2] = kBtOutputTag;
    PackCommonOutput(s, out + 3);
    const uint32_t crc = Crc32WithSeed(kCrcSeedOutput, out, 74);
    WriteLe32(out + 74, crc);
    return total;
}

// Report layouts that public projects use on real pads. The game uses kBtSound39, pad_test tries them all.
struct BtSoundLayout {
    uint8_t id;
    uint16_t bytes;
    uint8_t slots;
    bool state;       // carries an empty state block that changes nothing
    bool speaker;
    uint8_t buffer, lastBuffer; // the pad's own buffer lengths before the counter
};
constexpr BtSoundLayout kBtSound39{ 0x39, 547, 2, false, true, 48, 48 };      // DS5Dongle, dualsense-bluetooth-audio
constexpr BtSoundLayout kBtSound36State{ 0x36, 398, 1, true, true, 0, 0xFF }; // ds5haptics
constexpr BtSoundLayout kBtSound36{ 0x36, 398, 1, false, true, 48, 48 };      // DS5Dongle, single mode
constexpr BtSoundLayout kBtHaptics32{ 0x32, 142, 1, false, false, 0, 0xFF };  // SAxense

struct BtSound {
    const BtSoundLayout* layout{ &kBtSound39 };
    bool headphones{};
    int8_t haptics[2 * kBtHapticsPcmBytes]{}; // left, right
    uint8_t opus[2 * kBtOpusBytes]{};
    unsigned radioLine{}; // local marker for the writer, never packed
    bool radio{}; // either slot contains radio, including continuations
};

// A chain of blocks (id, length, data) between the sequence byte and the CRC.
inline size_t BuildBtSound(const BtSound& sound, uint8_t seq, uint8_t counter, uint8_t* out, size_t cap, size_t reportLen = 0) {
    const auto& l = *sound.layout;
    const size_t total = std::max<size_t>(reportLen, l.bytes);
    if (!out || cap < total) return 0;
    std::memset(out, 0, total);
    const bool two = l.slots == 2;
    const uint8_t pair = two ? 0xC0 : 0x80; // bit 6: the block holds two slots, its length still counts one
    const int buffers = two ? 4 : 5;
    uint8_t* p = out;
    *p++ = l.id;
    *p++ = static_cast<uint8_t>((seq & 0x0Fu) << 4);
    *p++ = 0x91;
    *p++ = static_cast<uint8_t>(buffers + 2);
    *p++ = two ? 0x7E : 0xFE; // which of the next bytes are there. Bit 0 would switch the microphone on.
    for (int i = 1; i <= buffers; ++i) *p++ = i == buffers ? l.lastBuffer : l.buffer;
    *p++ = counter;
    if (l.state) {
        *p++ = 0x90;
        *p++ = 63;
        p += 63;
    }
    auto block = [&](uint8_t id, const void* data, size_t bytes) {
        *p++ = id | pair;
        *p++ = static_cast<uint8_t>(bytes);
        std::memcpy(p, data, bytes * l.slots);
        p += bytes * l.slots;
    };
    block(0x12, sound.haptics, kBtHapticsPcmBytes);
    if (l.speaker) block(sound.headphones ? 0x16 : 0x13, sound.opus, kBtOpusBytes);
    WriteLe32(out + l.bytes - 4, Crc32WithSeed(kCrcSeedOutput, out, l.bytes - 4));
    return total;
}

// ---- Input report decoding (USB report 0x01 and Bluetooth extended report 0x31)

constexpr uint16_t kTouchMaxX = 1919;
constexpr uint16_t kTouchMaxY = 1079;

struct TouchPoint {
    bool active{};
    uint8_t id{};
    uint16_t x{}; // 0..1919
    uint16_t y{}; // 0..1079
};

enum ChargingState : uint8_t {
    kBatteryDischarging = 0x0,
    kBatteryCharging = 0x1,
    kBatteryFull = 0x2,
};

struct BatteryStatus {
    uint8_t level{};         // raw 0..15 (0..10 normal)
    uint8_t chargingState{}; // 0 discharging, 1 charging, 2 full, >=0xA fault
    uint8_t percent{};       // 0..100
    constexpr bool Charging() const { return chargingState == kBatteryCharging; }
    constexpr bool Full() const { return chargingState == kBatteryFull; }
};

struct InputReport {
    bool bluetooth{};
    bool silent{}; // neutral game state while waiting for a new report
    uint8_t lx{ 128 }, ly{ 128 }, rx{ 128 }, ry{ 128 };
    uint8_t l2{}, r2{};
    uint8_t counter{};
    uint8_t r2State{}; // what the pad says about its resistance: low half where the stop is, high half 0 before, 1 in and 2 past it
    uint8_t buttons[4]{};
    bool psButton{};
    bool touchpadClick{};
    bool muteButton{};
    TouchPoint touch[2]{};
    BatteryStatus battery{};
    bool headphones{};
#ifndef UB_RELEASE
    int16_t accel[3]{}; // lets pad_test measure when the haptics start
#endif
    pad::Look look{}; // accumulated by the reader for this session
};

// The game's XINPUT_GAMEPAD layout, with the right sign on both Y axes.
// L2/R2 have analog values in XInput and no separate button bits.
struct GamePad { uint16_t buttons; uint8_t lt, rt; int16_t lx, ly, rx, ry; };
constexpr int kDirectSlot = 5;
constexpr GamePad ToGamePad(const InputReport& r) {
    constexpr uint16_t hats[] = {1, 9, 8, 10, 2, 6, 4, 5, 0, 0, 0, 0, 0, 0, 0, 0};
    constexpr uint16_t faces[] = {0x4000, 0x1000, 0x2000, 0x8000};
    constexpr uint16_t buttons[] = {0x100, 0x200, 0, 0, 0x20, 0x10, 0x40, 0x80};
    uint16_t b = hats[r.buttons[0] & 15];
    for (int i = 0; i < 4; ++i) if (r.buttons[0] & (16 << i)) b |= faces[i];
    for (int i = 0; i < 8; ++i) if (r.buttons[1] & (1 << i)) b |= buttons[i];
    auto axis = [](int x, int sign) {
        const int d = (x - 128) * sign;
        return int16_t(d * (d < 0 ? 32768 : 32767) / (x < 128 ? 128 : 127));
    };
    return { b, r.l2, r.r2, axis(r.lx, 1), axis(r.ly, -1), axis(r.rx, 1), axis(r.ry, -1) };
}

struct PadServices {
    bool (*read)(InputReport&);
    bool (*rumble)(int slot, uint16_t left, uint16_t right);
    void (*xbox)(int slot);
    bool (*muted)(){};
    unsigned (*arrivals)(){}; // grows whenever Windows reports an added or removed device
    uint8_t (*trigger)(int slot, const InputReport&){}; // game thread: what the game gets for the right trigger
#ifndef UB_RELEASE
    void (*observe)(const GamePad&, double){};
#endif
    void (*look)(int slot, unsigned session, const pad::Look&, bool clicked){};
    uint32_t (*map)(uint8_t extras){}; // XInput button bits, then LT and RT
};

inline TouchPoint DecodeTouchPoint(const uint8_t p[4]) {
    TouchPoint tp{};
    tp.active = (p[0] & 0x80u) == 0;
    tp.id = static_cast<uint8_t>(p[0] & 0x7Fu);
    const uint16_t rawX = static_cast<uint16_t>(p[1]) | (static_cast<uint16_t>(p[2] & 0x0Fu) << 8);
    const uint16_t rawY = static_cast<uint16_t>(p[2] >> 4) | (static_cast<uint16_t>(p[3]) << 4);
    tp.x = std::min<uint16_t>(rawX, kTouchMaxX);
    tp.y = std::min<uint16_t>(rawY, kTouchMaxY);
    return tp;
}

inline bool DecodeInput(const uint8_t* data, size_t len, bool bluetooth, InputReport& out, bool verifyBtCrc = true) {
    out = {};
    if (!data || len == 0) return false;

    const uint8_t* common = nullptr;
    if (!bluetooth) {
        if (data[0] != kUsbInputReportId || len < kUsbInputBytes) return false;
        common = data + 1;
    } else {
        // Ignore Bluetooth report 0x01 (short 10-byte basic report without touchpad/battery).
        if (data[0] != kBtReportId || len < kBtInputBytes) return false;
        if (verifyBtCrc) {
            const uint32_t expected = Crc32WithSeed(kCrcSeedInput, data, 74);
            if (ReadLe32(data + 74) != expected) return false;
        }
        common = data + 2;
    }

    out.bluetooth = bluetooth;
    out.lx = common[0];
    out.ly = common[1];
    out.rx = common[2];
    out.ry = common[3];
    out.l2 = common[4];
    out.r2 = common[5];
    out.counter = common[6];
    std::memcpy(out.buttons, common + 7, 4);
    out.psButton = (common[9] & 0x01u) != 0;
    out.touchpadClick = (common[9] & 0x02u) != 0;
    out.muteButton = (common[9] & 0x04u) != 0;

    out.touch[0] = DecodeTouchPoint(common + 32);
    out.touch[1] = DecodeTouchPoint(common + 36);

    const uint8_t status0 = common[52];
    out.battery.level = static_cast<uint8_t>(status0 & 0x0Fu);
    out.battery.chargingState = static_cast<uint8_t>((status0 >> 4) & 0x0Fu);
    if (out.battery.chargingState == kBatteryFull) {
        out.battery.percent = 100;
    } else {
        out.battery.percent = static_cast<uint8_t>(std::min<int>(int(out.battery.level) * 10 + 5, 100));
    }
    out.headphones = (common[53] & 0x01u) != 0;
    out.r2State = common[41];
#ifndef UB_RELEASE
    std::memcpy(out.accel, common + 21, sizeof out.accel);
#endif
    return true;
}

// ---- Pure haptics waveform generator (no files, zero DC offset via integer-cycle windowed carriers)

enum class HapticKind : int {
    LandingLight = 0,
    LandingMedium,
    LandingHard,
    Slide,
    WallRun,
    LedgeTick,
    TrainRumble,
};

struct StereoSample {
    float left{};
    float right{};
};

constexpr double HapticDuration(HapticKind kind) {
    switch (kind) {
    case HapticKind::LandingLight:  return 0.045;
    case HapticKind::LandingMedium: return 0.075;
    case HapticKind::LandingHard:   return 0.120;
    case HapticKind::Slide:         return 0.350;
    case HapticKind::WallRun:       return 0.400;
    case HapticKind::LedgeTick:     return 0.020;
    case HapticKind::TrainRumble:   return 0.500;
    }
    return 0.0;
}

constexpr const char* HapticName(HapticKind kind) {
    switch (kind) {
    case HapticKind::LandingLight:  return "landing light";
    case HapticKind::LandingMedium: return "landing medium";
    case HapticKind::LandingHard:   return "landing hard";
    case HapticKind::Slide:         return "scrape: slide";
    case HapticKind::WallRun:       return "scrape: wall run";
    case HapticKind::LedgeTick:     return "tick: hand on ledge";
    case HapticKind::TrainRumble:   return "rumble: train";
    }
    return "unknown";
}

// Pure function of elapsed time `t` (seconds) and `strength` (clamped to [0, 1]).
// Every waveform uses a raised-cosine Hann window `0.5 * (1 - cos(2*pi*u))` over [0, duration]
// multiplying odd/integer-cycle sine harmonics `sin(2*pi*k*u)` (k >= 2), which guarantees:
//   1. Exact zero at t = 0 and t = duration (click-free),
//   2. Analytically zero integral (zero DC offset) across the whole effect,
//   3. Peak bounded by `strength` in [-1, 1].
inline StereoSample SampleHaptic(HapticKind kind, double t, float strength) {
    const float amp = std::clamp(strength, 0.0f, 1.0f);
    const double dur = HapticDuration(kind);
    if (amp <= 0.0f || t <= 0.0 || t >= dur || dur <= 0.0) return {};

    constexpr double kTwoPi = 6.28318530717958647692;
    const double u = t / dur; // normalized time in (0, 1)
    const double hann = 0.5 * (1.0 - std::cos(kTwoPi * u));

    double waveL = 0.0;
    double waveR = 0.0;
    switch (kind) {
    case HapticKind::LandingLight: {
        // Short 133 Hz thump (6 cycles in 45 ms) + subtle 267 Hz overtone.
        const double s = 0.80 * std::sin(kTwoPi * 6.0 * u) + 0.25 * std::sin(kTwoPi * 12.0 * u);
        waveL = waveR = hann * s;
        break;
    }
    case HapticKind::LandingMedium: {
        // 107 Hz punch (8 cycles in 75 ms) + 213 Hz body.
        const double s = 0.78 * std::sin(kTwoPi * 8.0 * u) + 0.30 * std::sin(kTwoPi * 16.0 * u);
        waveL = waveR = hann * s;
        break;
    }
    case HapticKind::LandingHard: {
        // Heavy 75 Hz impact (9 cycles in 120 ms) + 150 Hz slam + 250 Hz crunch.
        const double s = 0.72 * std::sin(kTwoPi * 9.0 * u) +
                         0.30 * std::sin(kTwoPi * 18.0 * u) +
                         0.15 * std::sin(kTwoPi * 30.0 * u);
        waveL = waveR = hann * s;
        break;
    }
    case HapticKind::Slide: {
        // Rough boot/cloth scrape: multi-harmonic grit around 120..320 Hz (integer cycles over 350 ms).
        const double grit = 0.50 * std::sin(kTwoPi * 42.0 * u) +
                            0.35 * std::sin(kTwoPi * 73.0 * u) +
                            0.25 * std::sin(kTwoPi * 111.0 * u);
        waveL = hann * grit;
        waveR = hann * (0.90 * grit);
        break;
    }
    case HapticKind::WallRun: {
        // Rhythmic footstep texture biassed slightly left/right across the grip (integer cycles over 400 ms).
        const double base = 0.60 * std::sin(kTwoPi * 36.0 * u) + 0.35 * std::sin(kTwoPi * 84.0 * u);
        const double alt  = 0.60 * std::sin(kTwoPi * 38.0 * u) - 0.35 * std::sin(kTwoPi * 84.0 * u);
        waveL = hann * base;
        waveR = hann * alt;
        break;
    }
    case HapticKind::LedgeTick: {
        // Crisp 200 Hz finger catch (4 cycles in 20 ms).
        const double s = std::sin(kTwoPi * 4.0 * u);
        waveL = waveR = hann * s;
        break;
    }
    case HapticKind::TrainRumble: {
        // Deep 60 Hz + 92 Hz rail cadence (30 and 46 cycles over 500 ms).
        const double l = 0.70 * std::sin(kTwoPi * 30.0 * u) + 0.35 * std::sin(kTwoPi * 46.0 * u);
        const double r = 0.70 * std::sin(kTwoPi * 30.0 * u) - 0.35 * std::sin(kTwoPi * 46.0 * u);
        waveL = hann * l;
        waveR = hann * r;
        break;
    }
    }

    // Scale by 1.32 so Hann-windowed peak reaches ~amp without clipping, then clamp tightly to [-amp, +amp].
    const float outL = std::clamp(static_cast<float>(waveL * 1.32) * amp, -amp, amp);
    const float outR = std::clamp(static_cast<float>(waveR * 1.32) * amp, -amp, amp);
    return { outL, outR };
}

inline int8_t QuantizeS8(float sample) {
    const float clamped = std::clamp(sample, -1.0f, 1.0f);
    const int v = static_cast<int>(std::lround(clamped * 127.0f));
    return static_cast<int8_t>(std::clamp(v, -127, 127));
}

// ---- Pure device lifecycle & rate-limit state machine (shared with dualsense_io.h and unit tests)

constexpr double kMinStateReportIntervalSec = 0.004; // At most one state report every 4 ms

enum class ConnPhase : uint8_t {
    Disconnected = 0,
    BlockedExternal, // Held exclusively or cloaked by Steam Input / HidHide: log once and stay away
    Connected,
    Closing,
    ProcessEnded,
};

enum class StepAction : uint8_t {
    SleepInfinite = 0,
    WaitDelay,
    SendState,
    SendGoodbyeAndClose,
    DropSilent, // Unplug/I/O loss: cannot write to vanished handle, close immediately without blocking
};

struct StepDecision {
    StepAction action{ StepAction::SleepInfinite };
    double waitSec{};
    OutputState payload{};
};

struct LifecycleMachine {
    ConnPhase phase{ ConnPhase::Disconnected };
    bool hasPendingState{};
    bool sentAnyState{};
    double lastSendTime{ -1.0 };
    uint8_t btSeq{};
    OutputState desired{};
    OutputState lastSent{};

    void OnConnected(double /*now*/) {
        phase = ConnPhase::Connected;
        hasPendingState = false;
        sentAnyState = false;
        lastSendTime = -1.0;
        btSeq = 0;
        desired = {};
        lastSent = {};
    }

    // Returns true the first time a conflict is entered so caller logs exactly one line and stays away.
    bool OnBlockedExternal() {
        const bool first = (phase != ConnPhase::BlockedExternal);
        phase = ConnPhase::BlockedExternal;
        hasPendingState = false;
        return first;
    }

    void OnDeviceListChanged() {
        // Allow a fresh check if external holder/HidHide state changed on a real WM_DEVICECHANGE event.
        if (phase == ConnPhase::BlockedExternal) phase = ConnPhase::Disconnected;
    }

    void SetDesired(const OutputState& next) {
        if (phase != ConnPhase::Connected) return;
        desired = next;
        if (!sentAnyState || !(desired == lastSent)) {
            hasPendingState = true;
        }
    }

    // Clean close while pad is still attached: sends one goodbye report (triggers off, motors off, lights back).
    StepDecision RequestClose() {
        if (phase != ConnPhase::Connected) {
            if (phase != ConnPhase::ProcessEnded) phase = ConnPhase::Disconnected;
            hasPendingState = false;
            return { StepAction::SleepInfinite, 0.0, {} };
        }
        phase = ConnPhase::Disconnected;
        hasPendingState = false;
        return { StepAction::SendGoodbyeAndClose, 0.0, MakeGoodbyeState() };
    }

    // Unplug / write error on wire: device is gone, release immediately without hanging on goodbye write,
    // and reset internal state so a later reconnect starts clean.
    StepDecision OnUnplugged() {
        const bool wasConnected = (phase == ConnPhase::Connected || phase == ConnPhase::Closing);
        if (phase != ConnPhase::ProcessEnded) phase = ConnPhase::Disconnected;
        hasPendingState = false;
        sentAnyState = false;
        desired = MakeGoodbyeState();
        lastSent = desired;
        return { wasConnected ? StepAction::DropSilent : StepAction::SleepInfinite, 0.0, desired };
    }

    // Final call at process end: idempotent, safe when already closed/unplugged, emits goodbye once if still connected.
    StepDecision OnProcessExit() {
        const bool wasConnected = (phase == ConnPhase::Connected);
        phase = ConnPhase::ProcessEnded;
        hasPendingState = false;
        if (!wasConnected) return { StepAction::SleepInfinite, 0.0, {} };
        return { StepAction::SendGoodbyeAndClose, 0.0, MakeGoodbyeState() };
    }

    StepDecision Poll(double now) {
        if (phase != ConnPhase::Connected || !hasPendingState) {
            return { StepAction::SleepInfinite, 0.0, {} };
        }
        if (sentAnyState && lastSendTime >= 0.0) {
            const double elapsed = now - lastSendTime;
            if (elapsed < kMinStateReportIntervalSec) {
                return { StepAction::WaitDelay, kMinStateReportIntervalSec - elapsed, {} };
            }
        }
        hasPendingState = false;
        sentAnyState = true;
        lastSendTime = now;
        lastSent = desired;
        return { StepAction::SendState, 0.0, desired };
    }

    uint8_t NextBtSeq() {
        const uint8_t cur = static_cast<uint8_t>(btSeq & 0x0Fu);
        btSeq = static_cast<uint8_t>((cur + 1u) & 0x0Fu);
        return cur;
    }
};

} // namespace ub::dualsense
