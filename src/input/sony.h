// Identify a Sony gamepad behind Steam Input or ViGEm/DS4Windows without opening any device.
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstddef>
#include <cstdint>
#include <vector>
#pragma comment(lib, "user32.lib")

namespace ub::sony {

constexpr uint16_t kSony = 0x054C;
constexpr uint16_t kMicrosoft = 0x045E;
constexpr uint16_t kValve = 0x28DE;
constexpr uint16_t kWooting = 0x31E3;
constexpr uint16_t kViGEm360 = 0x028E; // ViGEm/Steam virtual 360 pad (or wired 360 pad, treated as virtual alongside Sony)

// Known Sony gamepad product IDs; any other 054C HID gamepad (usage page 1, usage 4 or 5) also counts.
constexpr uint16_t kDualShock4V1 = 0x05C4;
constexpr uint16_t kDualShock4V2 = 0x09CC;
constexpr uint16_t kDualShock4Adapter = 0x0BA0;
constexpr uint16_t kDualSense = 0x0CE6;
constexpr uint16_t kDualSenseEdge = 0x0DF2;

struct HidPad {
    uint16_t vid{};
    uint16_t pid{};
    bool ig{}; // RIDI_DEVICENAME contains "IG_" (XInput HID collection)
};

struct HidSummary {
    bool sony{};
    bool other{}; // physical non-Sony pad
    constexpr bool Ambiguous() const { return sony && other; }
};

struct Decision {
    bool sony{};
    bool ambiguous{};
};

constexpr bool HasIg(const char* name) {
    if (!name) return false;
    for (size_t i = 0; name[i] && name[i + 1] && name[i + 2]; ++i) {
        if ((name[i] | 32) == 'i' && (name[i + 1] | 32) == 'g' && name[i + 2] == '_') return true;
    }
    return false;
}

constexpr bool IsKeyboardVendor(uint16_t vid, const uint16_t* kbVids, int kbCount) {
    if (!vid) return false;
    if (!kbVids) return vid == kWooting;
    for (int i = 0; i < kbCount; ++i) {
        if (kbVids[i] == vid) return true;
    }
    return false;
}

constexpr bool IsGamepadUsage(uint16_t usagePage, uint16_t usage) {
    return usagePage == 1 && (usage == 4 || usage == 5);
}

constexpr HidSummary Classify(const HidPad* pads, size_t count,
                              const uint16_t* kbVids = nullptr, int kbCount = 0) {
    HidSummary s{};
    for (size_t i = 0; i < count; ++i) {
        const HidPad& d = pads[i];
        if (!d.vid || IsKeyboardVendor(d.vid, kbVids, kbCount)) continue;
        if (d.vid == kSony) {
            s.sony = true;
        } else if (d.vid == kValve) {
            // Steam Input virtual gamepad.
        } else if (d.vid == kMicrosoft) {
            if (d.ig && d.pid != kViGEm360) s.other = true;
        } else {
            s.other = true;
        }
    }
    return s;
}

constexpr Decision Decide(uint16_t slotVid, HidSummary hid,
                          const uint16_t* kbVids = nullptr, int kbCount = 0) {
    if (IsKeyboardVendor(slotVid, kbVids, kbCount)) return { false, false };
    if (slotVid == kSony) return { true, false };
    if (slotVid != 0 && slotVid != kMicrosoft && slotVid != kValve) return { false, false };
    return { hid.sony && !hid.other, hid.Ambiguous() };
}

struct State {
    HidSummary hid{};
    bool warned{};

    // Updates HID summary and returns true once when a Sony + physical-other conflict should be logged.
    constexpr bool UpdateHid(HidSummary next) {
        hid = next;
        if (hid.Ambiguous() && !warned) {
            warned = true;
            return true;
        }
        return false;
    }

    constexpr bool IsSonySlot(uint16_t slotVid, bool isKeyboardSlot = false,
                              const uint16_t* kbVids = nullptr, int kbCount = 0) const {
        if (isKeyboardSlot) return false;
        return Decide(slotVid, hid, kbVids, kbCount).sony;
    }
};

inline HidSummary ScanHid(const uint16_t* kbVids = nullptr, int kbCount = 0) {
    UINT n = 0;
    if (GetRawInputDeviceList(nullptr, &n, sizeof(RAWINPUTDEVICELIST)) != 0 || n == 0) return {};
    std::vector<RAWINPUTDEVICELIST> list(n + 8);
    UINT count = static_cast<UINT>(list.size());
    for (int attempt = 0; attempt < 3; ++attempt) {
        count = static_cast<UINT>(list.size());
        const UINT got = GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST));
        if (got != static_cast<UINT>(-1)) {
            count = got;
            break;
        }
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || count == 0) return {};
        list.resize(count + 8);
    }
    std::vector<HidPad> pads;
    pads.reserve(count);
    for (UINT i = 0; i < count; ++i) {
        if (list[i].dwType != RIM_TYPEHID) continue;
        RID_DEVICE_INFO info{};
        info.cbSize = sizeof(info);
        UINT infoSize = sizeof(info);
        if (GetRawInputDeviceInfoA(list[i].hDevice, RIDI_DEVICEINFO, &info, &infoSize) == static_cast<UINT>(-1)) continue;
        if (info.dwType != RIM_TYPEHID) continue;
        if (!IsGamepadUsage(info.hid.usUsagePage, info.hid.usUsage)) continue;
        if (info.hid.dwVendorId > 0xFFFF || info.hid.dwProductId > 0xFFFF) continue;

        char stackName[512]{};
        UINT nameLen = sizeof(stackName);
        bool ig = false;
        const UINT nameRes = GetRawInputDeviceInfoA(list[i].hDevice, RIDI_DEVICENAME, stackName, &nameLen);
        if (nameRes != static_cast<UINT>(-1)) {
            stackName[sizeof(stackName) - 1] = '\0';
            ig = HasIg(stackName);
        } else if (GetLastError() == ERROR_INSUFFICIENT_BUFFER && nameLen > sizeof(stackName) && nameLen < 4096) {
            std::vector<char> dynName(nameLen + 1, '\0');
            UINT dynLen = static_cast<UINT>(dynName.size());
            if (GetRawInputDeviceInfoA(list[i].hDevice, RIDI_DEVICENAME, dynName.data(), &dynLen) != static_cast<UINT>(-1)) {
                dynName.back() = '\0';
                ig = HasIg(dynName.data());
            }
        }
        pads.push_back({ static_cast<uint16_t>(info.hid.dwVendorId),
                         static_cast<uint16_t>(info.hid.dwProductId), ig });
    }
    return Classify(pads.data(), pads.size(), kbVids, kbCount);
}

} // namespace ub::sony
