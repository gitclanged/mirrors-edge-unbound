// What a controller adds to the camera besides its right stick: a finger on the touchpad and the pad's own rotation.
//
// The readers run on device threads at the pad's report rate, 62 to 1000 times a second. The game asks at its own rate. So the
// readers only ever add up, and the game takes the difference between two reads. Nothing is lost or counted twice at any frame
// rate, and a read never waits.
#pragma once
#include <cstdint>

namespace ub::pad {
// Counters in 1/65536 that wrap around. Right and up are positive.
struct Look {
    uint32_t touchX{}, touchY{}; // finger travel in pad widths, so one full swipe is 65536
    uint32_t yaw{}, pitch{};     // rotation of the pad in degrees, drift removed
    uint32_t reports{};          // grows with every report that was added up, also if nothing moved
    uint32_t clicks{};           // grows with every press of the touchpad, so a click between two reads is not missed
};
inline double Delta(uint32_t now, uint32_t before) { return int32_t(now - before) / 65536.0; }
inline void Add(uint32_t& sum, double& rest, double value) { // rest keeps what is smaller than one step
    rest += value * 65536.0;
    const int32_t whole = int32_t(rest);
    sum += uint32_t(whole);
    rest -= whole;
}

// Buttons an Xbox 360 controller does not have. Named as GameSir and Valve name them.
enum Extra : uint8_t { L4 = 1, R4 = 2, L5 = 4, R5 = 8, Share = 16 };

// Offered by the GameSir module as "GameSir.Read". False while no such pad is sending. Never blocks, any thread.
struct Extras { Look look; uint8_t buttons{}; };
using ReadExtras = bool (*)(Extras&);
// Offered as "GameSir.Want": the game thread tells the module on every change whether anything uses its data.
using WantExtras = void (*)(bool rotation, bool buttons);
} // namespace ub::pad
