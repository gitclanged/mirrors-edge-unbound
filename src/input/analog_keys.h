// Pure Wooting HID analog-key report decoding, key-travel vector shaping, and HID usage mapping.
// Privacy: only bound movement usages are matched; all other pressed keys are dropped in place.
#pragma once
#include "sticks.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace ub::analog_keys {

constexpr uint16_t kVendorWooting = 0x31E3;
constexpr uint16_t kVendorWootingLegacy = 0x03EB;

constexpr uint16_t kUsagePageV2 = 0xFF53;
constexpr uint16_t kUsagePageV1 = 0xFF54;
constexpr uint16_t kUsagePageConfig = 0xFF55; // Configuration interface: never open or touch.

constexpr size_t kPayloadBytesV2 = 64; // 16 groups of 4 bytes
constexpr size_t kPayloadBytesV1 = 48; // 16 groups of 3 bytes
constexpr size_t kGroupsPerReport = 16;

constexpr float kDefaultDeadTop = 0.06f;
constexpr float kDefaultFullAt = 0.75f;
constexpr double kDigitalFallbackDelaySec = 0.030; // 30 ms without analog depth -> digital key counts as full

enum Dir : int { Forward = 0, Backward = 1, Left = 2, Right = 3, DirCount = 4 };

// Up to 4 bound HID keyboard usages per movement direction (typically 1 each).
// Zero entries are unused. No other keys are ever stored.
struct BoundUsages {
    static constexpr int kMaxPerDir = 4;
    uint8_t usage[DirCount][kMaxPerDir]{};

    constexpr void Add(Dir d, uint8_t u) {
        if (!u) return;
        for (int i = 0; i < kMaxPerDir; ++i) {
            if (usage[d][i] == u) return;
            if (usage[d][i] == 0) {
                usage[d][i] = u;
                return;
            }
        }
    }

    constexpr bool Empty() const {
        for (int d = 0; d < DirCount; ++d)
            if (usage[d][0] != 0) return false;
        return true;
    }

    constexpr bool Contains(uint8_t u) const {
        if (!u) return false;
        for (int d = 0; d < DirCount; ++d)
            for (int i = 0; i < kMaxPerDir && usage[d][i]; ++i)
                if (usage[d][i] == u) return true;
        return false;
    }
};

struct Depths {
    float dir[DirCount]{}; // raw normalized depths in [0, 1] for Forward, Backward, Left, Right
};

struct Vec2 {
    float x{}; // strafe: [-1, +1]
    float y{}; // forward: [-1, +1]
};

struct StickShorts {
    short lx{};
    short ly{};
};

struct ProbeStats {
    int downCount{};
    uint16_t maxRaw{};
};

// Retry state machine for ReaderThread: after a failed open or failed read,
// try up to 5 more times, 500 ms apart, then wait for the next device notification.
struct ReconnectPolicy {
    static constexpr int kMaxRetries = 5;
    static constexpr uint32_t kRetryIntervalMs = 500;

    int retriesLeft = 0;
    bool scanNow = true;
    bool retrying = false;
    bool healthyOpen = false;

    constexpr uint32_t WaitTimeoutMs(bool deviceOpen, bool suspended) const {
        if (suspended || deviceOpen) return 0xFFFFFFFFu;
        if (scanNow) return 0;
        return retriesLeft > 0 ? kRetryIntervalMs : 0xFFFFFFFFu;
    }

    constexpr bool TakeScan(bool deviceOpen, bool suspended, bool& outIsRetry) {
        outIsRetry = false;
        if (suspended || deviceOpen || !scanNow) return false;
        scanNow = false;
        outIsRetry = retrying;
        return true;
    }

    constexpr void OnDeviceNotification(bool deviceOpen, bool suspended) {
        if (suspended) {
            retriesLeft = 0;
            scanNow = false;
            retrying = false;
            return;
        }
        if (!deviceOpen) {
            retriesLeft = 0;
            retrying = false;
            scanNow = true;
        }
    }

    constexpr void OnOpenSucceeded(bool wasRetry) {
        scanNow = false;
        if (!wasRetry) {
            retriesLeft = 0;
            retrying = false;
            healthyOpen = true;
        } else {
            healthyOpen = false;
        }
    }

    constexpr void OnOpenFailed(bool wasRetry) {
        scanNow = false;
        healthyOpen = false;
        if (!wasRetry) {
            retriesLeft = kMaxRetries;
            retrying = true;
        }
    }

    constexpr void OnReadSucceeded() {
        retriesLeft = 0;
        retrying = false;
        healthyOpen = true;
    }

    constexpr void OnReadFailed() {
        scanNow = false;
        if (healthyOpen) {
            retriesLeft = kMaxRetries;
            retrying = true;
            healthyOpen = false;
        }
    }

    constexpr void OnRetryTimeout(bool deviceOpen, bool suspended) {
        if (suspended || deviceOpen || retriesLeft <= 0) return;
        --retriesLeft;
        retrying = true;
        scanNow = true;
    }
};

// Standard USB HID Keyboard/Keypad Page (0x07) usage validation.
constexpr bool IsValidHidKeyboardUsage(uint16_t u) {
    return (u >= 0x04 && u <= 0xA4) || (u >= 0xE0 && u <= 0xE7);
}

// Whether a USB VID is eligible for Wooting analog HID scanning given the configured AnalogKeyboards VID list.
// Empty list disables analog keyboards. Including 31E3 also enables legacy 03EB Wooting boards (matched strictly by FF53/FF54 usage page).
constexpr bool IsAllowedAnalogVendor(uint16_t vid, const uint16_t* kbVids, int kbCount) {
    if (!vid || !kbVids || kbCount <= 0) return false;
    bool hasWooting = false;
    for (int i = 0; i < kbCount; ++i) {
        if (kbVids[i] == vid && (vid == kVendorWooting || vid == kVendorWootingLegacy)) return true;
        if (kbVids[i] == kVendorWooting) hasWooting = true;
    }
    return hasWooting && vid == kVendorWootingLegacy;
}

constexpr int ProtocolForUsagePage(uint16_t usagePage) {
    if (usagePage == kUsagePageV2) return 2;
    if (usagePage == kUsagePageV1) return 1;
    return 0; // Rejects FF55 and everything else.
}

// Strip the leading ReadFile Report ID byte (must be 0).
inline bool StripReportId(const uint8_t* report, size_t len, size_t minPayload, const uint8_t*& payload) {
    if (!report || len < minPayload + 1 || report[0] != 0) return false;
    payload = report + 1;
    return true;
}

// Match a single normal-namespace HID usage against bound movement keys only.
inline void AccumulateBound(const BoundUsages& bound, uint8_t usage, float norm, Depths& out) {
    if (!usage || !(norm > 0.0f)) return;
    for (int d = 0; d < DirCount; ++d) {
        for (int i = 0; i < BoundUsages::kMaxPerDir && bound.usage[d][i]; ++i) {
            if (bound.usage[d][i] == usage) {
                if (norm > out.dir[d]) out.dir[d] = norm;
                break;
            }
        }
    }
}

// Protocol 2 (usage page FF53): ReadFile buffer has 1 report-ID byte (0) + 64 payload bytes (16 x 4-byte groups).
// Byte 0: matrix (row = top 3 bits, col = low 5 bits).
// Byte 1: HID usage.
// Byte 2: bit 0 = pressed flag, bits 2..5 = key namespace (0 = HID keyboard), bits 6..7 = value[1:0].
// Byte 3: value[9:2]. Full range 0..1023. Value 0 = empty group.
inline bool DecodeV2(const uint8_t* report, size_t len, const BoundUsages& bound, Depths& out) {
    out = {};
    const uint8_t* p = nullptr;
    if (!StripReportId(report, len, kPayloadBytesV2, p)) return false;

    uint32_t rowColSeen[8]{}; // 8 rows x 32 cols bitmap to reject corrupted/junk duplicate slots
    Depths acc{};
    for (size_t g = 0; g < kGroupsPerReport; ++g) {
        const uint8_t b0 = p[g * 4 + 0];
        const uint8_t b1 = p[g * 4 + 1];
        const uint8_t b2 = p[g * 4 + 2];
        const uint8_t b3 = p[g * 4 + 3];
        const uint16_t val = static_cast<uint16_t>((uint16_t(b3) << 2) | (b2 >> 6));
        if (val == 0) {
            // An all-FF or nonzero junk group wouldn't have val == 0, while trailing empty slots are 0.
            continue;
        }
        const uint8_t row = static_cast<uint8_t>(b0 >> 5);
        const uint8_t col = static_cast<uint8_t>(b0 & 0x1Fu);
        const uint32_t bit = 1u << col;
        if (rowColSeen[row] & bit) return false; // Duplicate matrix coordinate in single snapshot = junk.
        rowColSeen[row] |= bit;

        const uint8_t ns = static_cast<uint8_t>((b2 >> 2) & 0x0Fu);
        if (ns != 0 || !IsValidHidKeyboardUsage(b1)) continue; // Skip Fn, media, mouse, gamepad, or unmapped keys.
        AccumulateBound(bound, b1, static_cast<float>(val) / 1023.0f, acc);
    }
    out = acc;
    return true;
}

// Protocol 1 (usage page FF54): ReadFile buffer has 1 report-ID byte (0) + 48 payload bytes (16 x 3-byte groups).
// Unproven byte layout from memory: 16-bit big-endian key code, 8-bit value 0..255.
// Reject malformed empty slots or duplicate codes; skip non-standard keyboard codes (Fn, media, etc.).
inline bool DecodeV1(const uint8_t* report, size_t len, const BoundUsages& bound, Depths& out) {
    out = {};
    const uint8_t* p = nullptr;
    if (!StripReportId(report, len, kPayloadBytesV1, p)) return false;

    uint16_t seenCodes[kGroupsPerReport]{};
    size_t seenCount = 0;
    Depths acc{};
    for (size_t g = 0; g < kGroupsPerReport; ++g) {
        const uint16_t code = static_cast<uint16_t>((uint16_t(p[g * 3 + 0]) << 8) | p[g * 3 + 1]);
        const uint8_t val = p[g * 3 + 2];
        if (val == 0) {
            if (code != 0) return false; // Unexpected non-zero code on empty slot -> wrong byte order or junk.
            continue;
        }
        for (size_t i = 0; i < seenCount; ++i)
            if (seenCodes[i] == code) return false;
        seenCodes[seenCount++] = code;
        if (!IsValidHidKeyboardUsage(code)) continue;

        AccumulateBound(bound, static_cast<uint8_t>(code), static_cast<float>(val) / 255.0f, acc);
    }
    out = acc;
    return true;
}

inline bool DecodeReport(int protocol, const uint8_t* report, size_t len, const BoundUsages& bound, Depths& out) {
    if (protocol == 2) return DecodeV2(report, len, bound, out);
    if (protocol == 1) return DecodeV1(report, len, bound, out);
    out = {};
    return false;
}

// Privacy-preserving summary for tools/analog_probe: counts active normal keyboard keys and deepest raw value only, no key codes.
inline bool SummarizeReport(int protocol, const uint8_t* report, size_t len, ProbeStats& stats) {
    stats = {};
    const uint8_t* p = nullptr;
    if (protocol == 2) {
        if (!StripReportId(report, len, kPayloadBytesV2, p)) return false;
        uint32_t rowColSeen[8]{};
        int count = 0;
        uint16_t deepest = 0;
        for (size_t g = 0; g < kGroupsPerReport; ++g) {
            const uint8_t b0 = p[g * 4 + 0];
            const uint8_t b1 = p[g * 4 + 1];
            const uint8_t b2 = p[g * 4 + 2];
            const uint8_t b3 = p[g * 4 + 3];
            const uint16_t val = static_cast<uint16_t>((uint16_t(b3) << 2) | (b2 >> 6));
            if (val == 0) continue;
            const uint8_t row = static_cast<uint8_t>(b0 >> 5);
            const uint8_t col = static_cast<uint8_t>(b0 & 0x1Fu);
            if (rowColSeen[row] & (1u << col)) return false;
            rowColSeen[row] |= (1u << col);
            const uint8_t ns = static_cast<uint8_t>((b2 >> 2) & 0x0Fu);
            if (ns != 0 || !IsValidHidKeyboardUsage(b1)) continue;
            ++count;
            if (val > deepest) deepest = val;
        }
        stats = { count, deepest };
        return true;
    }
    if (protocol == 1) {
        if (!StripReportId(report, len, kPayloadBytesV1, p)) return false;
        uint16_t seenCodes[kGroupsPerReport]{};
        size_t seenCount = 0;
        int count = 0;
        uint16_t deepest = 0;
        for (size_t g = 0; g < kGroupsPerReport; ++g) {
            const uint16_t code = static_cast<uint16_t>((uint16_t(p[g * 3 + 0]) << 8) | p[g * 3 + 1]);
            const uint8_t val = p[g * 3 + 2];
            if (val == 0) {
                if (code != 0) return false;
                continue;
            }
            for (size_t i = 0; i < seenCount; ++i)
                if (seenCodes[i] == code) return false;
            seenCodes[seenCount++] = code;
            if (!IsValidHidKeyboardUsage(code)) continue;
            ++count;
            if (val > deepest) deepest = val;
        }
        stats = { count, deepest };
        return true;
    }
    return false;
}

inline float ShapeKeyDepth(float depth, float deadTop = kDefaultDeadTop, float fullAt = kDefaultFullAt) {
    if (!(depth > deadTop) || !(fullAt > deadTop)) return 0.0f;
    if (depth >= fullAt) return 1.0f;
    return (depth - deadTop) / (fullAt - deadTop);
}

// Build movement vector: opposite keys cancel, diagonal length clamped to 1.
inline Vec2 MakeVector(const Depths& d, float deadTop = kDefaultDeadTop, float fullAt = kDefaultFullAt) {
    const float up = ShapeKeyDepth(d.dir[Forward], deadTop, fullAt);
    const float down = ShapeKeyDepth(d.dir[Backward], deadTop, fullAt);
    const float left = ShapeKeyDepth(d.dir[Left], deadTop, fullAt);
    const float right = ShapeKeyDepth(d.dir[Right], deadTop, fullAt);

    float x = right - left;
    float y = up - down;
    const float len = std::hypot(x, y);
    if (len > 1.0f) {
        x /= len;
        y /= len;
    }
    return { x, y };
}

// Combine per-direction analog depths with digital fallback:
// - When analog depth > 0 for a direction, only the analog value counts (including inside the 0.06 top dead zone).
// - When a digital key for that direction is held and analog depth has been 0 for > 30 ms, digital counts as full (1.0).
inline Vec2 MakeCombinedVector(const Depths& analog, const bool digitalFallback[DirCount],
                               float deadTop = kDefaultDeadTop, float fullAt = kDefaultFullAt) {
    float shaped[DirCount]{};
    for (int d = 0; d < DirCount; ++d) {
        if (analog.dir[d] > 0.0f) {
            shaped[d] = ShapeKeyDepth(analog.dir[d], deadTop, fullAt);
        } else if (digitalFallback && digitalFallback[d]) {
            shaped[d] = 1.0f;
        }
    }
    float x = shaped[Right] - shaped[Left];
    float y = shaped[Forward] - shaped[Backward];
    const float len = std::hypot(x, y);
    if (len > 1.0f) {
        x /= len;
        y /= len;
    }
    return { x, y };
}

// Pre-compensate for Mirror's Edge's 0.3 per-axis stick dead zone so post-cut game movement equals (v.x, v.y).
inline StickShorts EncodeVectorForStick(Vec2 v) {
    return { ub::sticks::EncodeForGameCut(v.x), ub::sticks::EncodeForGameCut(v.y) };
}

// USB HID Keyboard/Keypad Page (0x07) usage -> PS/2 Set 1 scan code (with 0xE000 prefix for extended keys), 0 if unmapped.
// Used with MapVirtualKeyExW(sc, MAPVK_VSC_TO_VK_EX, hkl) so AZERTY, QWERTZ, and other Windows layouts resolve accurately.
constexpr uint16_t HidUsageToScanCode(uint8_t u) {
    switch (u) {
    case 0x04: return 0x1E; // A (QWERTY position)
    case 0x05: return 0x30; // B
    case 0x06: return 0x2E; // C
    case 0x07: return 0x20; // D
    case 0x08: return 0x12; // E
    case 0x09: return 0x21; // F
    case 0x0A: return 0x22; // G
    case 0x0B: return 0x23; // H
    case 0x0C: return 0x17; // I
    case 0x0D: return 0x24; // J
    case 0x0E: return 0x25; // K
    case 0x0F: return 0x26; // L
    case 0x10: return 0x32; // M
    case 0x11: return 0x31; // N
    case 0x12: return 0x18; // O
    case 0x13: return 0x19; // P
    case 0x14: return 0x10; // Q
    case 0x15: return 0x13; // R
    case 0x16: return 0x1F; // S
    case 0x17: return 0x14; // T
    case 0x18: return 0x16; // U
    case 0x19: return 0x2F; // V
    case 0x1A: return 0x11; // W
    case 0x1B: return 0x2D; // X
    case 0x1C: return 0x15; // Y
    case 0x1D: return 0x2C; // Z
    case 0x1E: return 0x02; // 1
    case 0x1F: return 0x03; // 2
    case 0x20: return 0x04; // 3
    case 0x21: return 0x05; // 4
    case 0x22: return 0x06; // 5
    case 0x23: return 0x07; // 6
    case 0x24: return 0x08; // 7
    case 0x25: return 0x09; // 8
    case 0x26: return 0x0A; // 9
    case 0x27: return 0x0B; // 0
    case 0x28: return 0x1C; // Enter
    case 0x29: return 0x01; // Escape
    case 0x2A: return 0x0E; // Backspace
    case 0x2B: return 0x0F; // Tab
    case 0x2C: return 0x39; // Space
    case 0x2D: return 0x0C; // - _
    case 0x2E: return 0x0D; // = +
    case 0x2F: return 0x1A; // [ {
    case 0x30: return 0x1B; // ] }
    case 0x31: return 0x2B; // \ |
    case 0x32: return 0x2B; // Non-US # ~
    case 0x33: return 0x27; // ; :
    case 0x34: return 0x28; // ' "
    case 0x35: return 0x29; // ` ~
    case 0x36: return 0x33; // , <
    case 0x37: return 0x34; // . >
    case 0x38: return 0x35; // / ?
    case 0x39: return 0x3A; // CapsLock
    case 0x3A: return 0x3B; // F1
    case 0x3B: return 0x3C; // F2
    case 0x3C: return 0x3D; // F3
    case 0x3D: return 0x3E; // F4
    case 0x3E: return 0x3F; // F5
    case 0x3F: return 0x40; // F6
    case 0x40: return 0x41; // F7
    case 0x41: return 0x42; // F8
    case 0x42: return 0x43; // F9
    case 0x43: return 0x44; // F10
    case 0x44: return 0x57; // F11
    case 0x45: return 0x58; // F12
    case 0x47: return 0x46; // ScrollLock
    case 0x48: return 0x45; // Pause (handled specially if needed)
    case 0x49: return 0xE052; // Insert
    case 0x4A: return 0xE047; // Home
    case 0x4B: return 0xE049; // PageUp
    case 0x4C: return 0xE053; // Delete
    case 0x4D: return 0xE04F; // End
    case 0x4E: return 0xE051; // PageDown
    case 0x4F: return 0xE04D; // Right
    case 0x50: return 0xE04B; // Left
    case 0x51: return 0xE050; // Down
    case 0x52: return 0xE048; // Up
    case 0x53: return 0xE045; // NumLock
    case 0x54: return 0xE035; // Keypad /
    case 0x55: return 0x37;   // Keypad *
    case 0x56: return 0x4A;   // Keypad -
    case 0x57: return 0x4E;   // Keypad +
    case 0x58: return 0xE01C; // Keypad Enter
    case 0x59: return 0x4F;   // Keypad 1
    case 0x5A: return 0x50;   // Keypad 2
    case 0x5B: return 0x51;   // Keypad 3
    case 0x5C: return 0x4B;   // Keypad 4
    case 0x5D: return 0x4C;   // Keypad 5
    case 0x5E: return 0x4D;   // Keypad 6
    case 0x5F: return 0x47;   // Keypad 7
    case 0x60: return 0x48;   // Keypad 8
    case 0x61: return 0x49;   // Keypad 9
    case 0x62: return 0x52;   // Keypad 0
    case 0x63: return 0x53;   // Keypad .
    case 0x64: return 0x56;   // Non-US \ | (ISO key next to Left Shift)
    case 0xE0: return 0x1D;   // LeftControl
    case 0xE1: return 0x2A;   // LeftShift
    case 0xE2: return 0x38;   // LeftAlt
    case 0xE4: return 0xE01D; // RightControl
    case 0xE5: return 0x36;   // RightShift
    case 0xE6: return 0xE038; // RightAlt
    default: return 0;
    }
}

// Mirror's Edge UWindowsClient exact Virtual-Key -> Unreal FName table.
constexpr const wchar_t* VkToUnrealKeyName(uint8_t vk) {
    switch (vk) {
    case 0x08: return L"BackSpace";
    case 0x09: return L"Tab";
    case 0x0D: return L"Enter";
    case 0x13: return L"Pause";
    case 0x14: return L"CapsLock";
    case 0x1B: return L"Escape";
    case 0x20: return L"SpaceBar";
    case 0x21: return L"PageUp";
    case 0x22: return L"PageDown";
    case 0x23: return L"End";
    case 0x24: return L"Home";
    case 0x25: return L"Left";
    case 0x26: return L"Up";
    case 0x27: return L"Right";
    case 0x28: return L"Down";
    case 0x2D: return L"Insert";
    case 0x2E: return L"Delete";
    case 0x30: return L"Zero";
    case 0x31: return L"One";
    case 0x32: return L"Two";
    case 0x33: return L"Three";
    case 0x34: return L"Four";
    case 0x35: return L"Five";
    case 0x36: return L"Six";
    case 0x37: return L"Seven";
    case 0x38: return L"Eight";
    case 0x39: return L"Nine";
    case 'A': return L"A"; case 'B': return L"B"; case 'C': return L"C"; case 'D': return L"D";
    case 'E': return L"E"; case 'F': return L"F"; case 'G': return L"G"; case 'H': return L"H";
    case 'I': return L"I"; case 'J': return L"J"; case 'K': return L"K"; case 'L': return L"L";
    case 'M': return L"M"; case 'N': return L"N"; case 'O': return L"O"; case 'P': return L"P";
    case 'Q': return L"Q"; case 'R': return L"R"; case 'S': return L"S"; case 'T': return L"T";
    case 'U': return L"U"; case 'V': return L"V"; case 'W': return L"W"; case 'X': return L"X";
    case 'Y': return L"Y"; case 'Z': return L"Z";
    case 0x60: return L"NumPadZero";
    case 0x61: return L"NumPadOne";
    case 0x62: return L"NumPadTwo";
    case 0x63: return L"NumPadThree";
    case 0x64: return L"NumPadFour";
    case 0x65: return L"NumPadFive";
    case 0x66: return L"NumPadSix";
    case 0x67: return L"NumPadSeven";
    case 0x68: return L"NumPadEight";
    case 0x69: return L"NumPadNine";
    case 0x6A: return L"Multiply";
    case 0x6B: return L"Add";
    case 0x6D: return L"Subtract";
    case 0x6E: return L"Decimal";
    case 0x6F: return L"Divide";
    case 0x70: return L"F1";  case 0x71: return L"F2";  case 0x72: return L"F3";  case 0x73: return L"F4";
    case 0x74: return L"F5";  case 0x75: return L"F6";  case 0x76: return L"F7";  case 0x77: return L"F8";
    case 0x78: return L"F9";  case 0x79: return L"F10"; case 0x7A: return L"F11"; case 0x7B: return L"F12";
    case 0x90: return L"NumLock";
    case 0x91: return L"ScrollLock";
    case 0xA0: return L"LeftShift";
    case 0xA1: return L"RightShift";
    case 0xA2: return L"LeftControl";
    case 0xA3: return L"RightControl";
    case 0xA4: return L"LeftAlt";
    case 0xA5: return L"RightAlt";
    case 0xBA: return L"Semicolon";
    case 0xBB: return L"Equals";
    case 0xBC: return L"Comma";
    case 0xBD: return L"Underscore";
    case 0xBE: return L"Period";
    case 0xBF: return L"Slash";
    case 0xC0: return L"Tilde";
    case 0xDB: return L"LeftBracket";
    case 0xDC: return L"Backslash";
    case 0xDD: return L"RightBracket";
    case 0xDE: return L"Quote";
    default: return nullptr;
    }
}

} // namespace ub::analog_keys
