#pragma once
#include "dualsense.h"
#include <cctype>
#include <string_view>

namespace ub::pad {
// The low word goes straight into XINPUT_GAMEPAD.wButtons.
constexpr uint32_t LT = 1u << 16, RT = 1u << 17;
struct Destination { const char* name; uint32_t mask; };
inline constexpr Destination destinations[] = {
    {"0",0}, {"a",0x1000}, {"b",0x2000}, {"x",0x4000}, {"y",0x8000},
    {"lb",0x100}, {"rb",0x200}, {"lt",LT}, {"rt",RT}, {"back",0x20}, {"start",0x10},
    {"l3",0x40}, {"r3",0x80}, {"up",1}, {"down",2}, {"left",4}, {"right",8}
};
inline constexpr const char* buttonKeys[] = {"ButtonL4","ButtonR4","ButtonL5","ButtonR5","ButtonShare"};
inline constexpr const char* buttonDefaults[] = {"x","y","b","a","0"};

// One atomic word shared by the menu and both polls. Each field selects
// one of the destinations above. Extra bits are in L4, R4, L5, R5, Share order.
struct ButtonMap {
    uint32_t bits{};
    bool Set(unsigned i, std::string_view name) {
        for (unsigned j = 0; j < std::size(destinations); ++j) {
            const std::string_view key = destinations[j].name;
            if (!std::equal(name.begin(),name.end(),key.begin(),key.end(),
                            [](unsigned char a, char b) { return std::tolower(a) == b; })) continue;
            bits = (bits & ~(31u << (5*i))) | (j << (5*i));
            return true;
        }
        return false;
    }
    uint32_t Map(uint8_t buttons) const {
        uint32_t result = 0;
        for (unsigned i = 0; i < std::size(buttonKeys); ++i)
            if (buttons & (1u << i)) result |= destinations[(bits >> (5*i)) & 31].mask;
        return result;
    }
};

inline uint8_t EdgeButtons(const dualsense::InputReport& report) {
    const auto b = report.buttons[2];
    return uint8_t(((b & 0xc0) >> 6) | ((b & 0x30) >> 2));
}

inline void ApplyButtons(dualsense::GamePad& game, uint32_t mask) {
    game.buttons |= uint16_t(mask);
    if (mask & LT) game.lt = 255;
    if (mask & RT) game.rt = 255;
}
} // namespace ub::pad
