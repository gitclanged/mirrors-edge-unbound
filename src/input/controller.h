// Game events are stamped once, in real seconds. The output worker samples
// these envelopes independently of world and render frequency.
#pragma once
#include "dualsense.h"
#include <algorithm>
#include <cstdlib>

namespace ub::controller {
using namespace dualsense;
enum Feel { Off, Rumble, Full };
enum class Event : uint8_t {
    None, Foot, Land, Roll, Slide, Wall, Grip, Climb, Zip, Train, Helicopter, Hit, Glass, Shot
};

inline Event ClassifyCue(char* name) {
    for (auto p = name; *p; ++p) if (*p >= 'A' && *p <= 'Z') *p += 'a' - 'A';
    auto has = [&](const char* s) { return std::strstr(name, s) != nullptr; };
    if (has("glass") && (has("shatter") || has("break") || has("crash"))) return Event::Glass;
    if (has("train") && !has("strain") && !has("trainin")) return Event::Train;
    if (has("heli") || has("rotor")) return Event::Helicopter;
    return Event::None;
}

enum Weapon { NoWeapon, Heavy, Light, Sniper }; // the first three are the game's EWeaponType
inline int ClassifyWeapon(const char* className, int type) {
    if (type != Heavy && type != Light) return NoWeapon;
    return std::strstr(className, "Weapon_Sniper") ? Sniper : type;
}

// The pad divides the pull into ten zones. The sniper rifle resists longer, with full force and from the first zone on.
inline TriggerEffect Resistance(int weapon) {
    switch (weapon) {
    case Heavy: return TriggerWeapon(2, 5, 5);
    case Light: return TriggerWeapon(2, 5, 3);
    case Sniper: return TriggerSection(0, 5, 8);
    default: return TriggerOff();
    }
}
// Where the resistance gives way, 0 to 255.
inline int Click(int weapon) {
    constexpr auto zone = [](int z) { return (z * 255 + 9) / 10; };
    return weapon == Sniper ? zone(6) : weapon ? zone(5) : 0;
}

// The game takes more than 30 of 255 for a pressed trigger, long before the click. With a gun in the hand it hears of the pull
// at the click. Empty hands, menus and other pads keep the light touch.
struct TriggerGate {
    static constexpr int kPressed = 31, kReset = 38; // the way back that ends a shot: short enough for quick taps, long enough for the kick
    int limit{};
    bool down{};
    uint8_t Pass(uint8_t raw, int click) {
        if (raw < kPressed) { limit = 0; down = false; return raw; }
        // Laying the gun down or a pause must not turn a finger resting on the trigger into a punch.
        if (click) limit = click;
        if (!limit) return raw;
        if (raw >= limit) down = true;
        else if (raw < limit - kReset) down = false;
        return down ? raw : uint8_t(kPressed - 1);
    }
};
inline TriggerEffect Kick(int weapon) {
    return weapon == Sniper ? TriggerVibration(0, 8, 18) : TriggerVibration(2, 6, 32);
}

struct Touch {
    bool down{}, armed{};
    uint8_t finger{};
    double since{};
    int Update(const InputReport& pad, bool playing, double now) {
        // Cancel a gesture, but require a real release to rearm a held click.
        if (pad.silent) { armed = false; return 0; }
        const bool press = !down && pad.touchpadClick;
        down = pad.touchpadClick;
        const auto& first = pad.touch[0];
        const auto& second = pad.touch[1];
        if (!down || !playing || first.active == second.active) { armed = false; return 0; }
        const auto& point = first.active ? first : second;
        if (press) {
            since = now;
            finger = point.id;
            armed = point.x < 960;
            if (!armed) return 2;
        }
        if (point.id != finger || point.x >= 960) armed = false;
        if (!armed || now - since < .5) return 0;
        armed = false;
        return 1;
    }
};

struct Pulse {
    Event event{};
    double at{};
    float left{}, right{};
    HapticKind wave{};
    bool repeat{};
    double Age(double now) const {
        if (event == Event::None || now < at) return -1;
        const double d = HapticDuration(wave);
        return repeat ? std::fmod(now - at, d) : now - at < d ? now - at : -1;
    }
};

inline Pulse Landing(double now, float height) {
    const float strength = std::clamp(height / 620.f, .16f, .95f);
    return { Event::Land, now, strength, strength * .75f,
             height >= 530 ? HapticKind::LandingHard : height >= 300 ? HapticKind::LandingMedium : HapticKind::LandingLight };
}

inline Pulse Recoil(double now, int weapon) {
    if (weapon == Sniper) return { Event::Shot, now, .7f, .85f, HapticKind::LandingHard };
    return { Event::Shot, now, .2f, .52f, HapticKind::LandingMedium };
}

inline Pulse Movement(uint8_t state, double now) {
    using enum HapticKind;
    switch (state) {
    case 3: case 14: return { Event::Grip, now, .22f, .19f, LandingLight };
    case 4: return { Event::Wall, now, .025f, .23f, WallRun, true };
    case 5: return { Event::Wall, now, .23f, .025f, WallRun, true };
    case 6: case 10: case 21: case 22: return { Event::Climb, now, .10f, .09f, WallRun, true };
    case 16: case 38: return { Event::Slide, now, .18f, .14f, Slide, true };
    case 27: case 28: return { Event::Zip, now, .1f, .21f, Slide, true };
    case 91: return { Event::Roll, now, .44f, .25f, Slide };
    default: return {};
    }
}

struct Frame {
    double updated{};
    unsigned session{};
    int slot{ -1 };
    int feel{};
    int health{};
    int weapon{}; // Weapon
    enum Voice { Step, Motion, Impact, Recoil, Surround, Shatter, Count };
    Pulse voices[Count]{};

    bool Live(double now) const {
        // Stop even if loading stalls the game thread before the next tick.
        return slot >= 0 && feel != Off && now - updated <= .2;
    }
};

struct Mix {
    OutputState output{};
    float leftTrigger{}, rightTrigger{};
    bool playing{};
};

inline Mix Evaluate(const Frame& frame, double now, uint32_t base, bool fine) {
    Mix m{};
    auto& s = m.output;
    s = MakeGoodbyeState();
    if (!frame.Live(now)) return m;
    s.motorLeft = uint8_t(base >> 8);
    s.motorRight = uint8_t(base >> 24);
    if (frame.feel != Full) return m;
    s.flags1 = kFlag1LightBar;
    s.red = uint8_t(25 + std::clamp(frame.health, 0, 100) * 2);
    s.green = s.red / 24;
    s.rightTrigger = Resistance(frame.weapon);
    for (const auto& pulse : frame.voices) {
        const double age = pulse.Age(now);
        if (age < 0) continue;
        m.playing = true;
        const float t = float(age / HapticDuration(pulse.wave));
        const float envelope = pulse.repeat ? .45f + 2.2f * t * (1 - t) : 1 - t;
        const float left = pulse.left * envelope, right = pulse.right * envelope;
        s.motorLeft = std::max(s.motorLeft, uint8_t(left * 255));
        s.motorRight = std::max(s.motorRight, uint8_t(right * 255));
        if (pulse.event == Event::Shot && frame.weapon) {
            s.rightTrigger = Kick(frame.weapon);
            m.rightTrigger = (frame.weapon == Sniper ? 1.f : .72f) * envelope;
        } else if (pulse.event != Event::Foot) {
            m.leftTrigger = std::max(m.leftTrigger, .5f * left);
            m.rightTrigger = std::max(m.rightTrigger, .5f * right);
        }
    }
    // Audio haptics and compatibility rumble are mutually exclusive modes.
    if (fine) {
        s.flags0 &= ~(kFlag0CompatRumble | kFlag0HapticsSelect); // measured: the second one silences audio haptics
        s.flags2 &= ~kFlag2CompatRumbleNew;
        s.motorLeft = s.motorRight = 0;
    }
    return m;
}

constexpr uint8_t kSpeakerPreamp = 3; // 0..7

inline void ApplySpeaker(OutputState& s, bool on, bool headphones, bool wasOn = false) {
    if (on) {
        if (headphones) {
            s.flags0 |= kFlag0HeadphoneVol | kFlag0AudioControl;
            s.headphoneVolume = 0x50;
            s.audioFlags = 0;
        } else {
            s.flags0 |= kFlag0SpeakerVol | kFlag0AudioControl;
            s.flags1 |= kFlag1AudioControl2;
            s.speakerVolume = 0x64;
            s.audioFlags = 0x30;
            s.audioControl2 = kSpeakerPreamp;
        }
    } else if (wasOn) {
        s.flags0 |= kFlag0AudioControl;
        s.audioFlags = 0;
    }
}

// [Input] ControllerSpeaker. Old files had 0 and 1; every other number used to mean on and still means Both.
enum SpeakerMode { SpeakerOff = 0, SpeakerBoth = 1, SpeakerOnly = 2 };
inline int ParseSpeakerMode(long value) { return value == 0 ? SpeakerOff : value == 2 ? SpeakerOnly : SpeakerBoth; }
inline int ParseSpeakerMode(const char* s) {
    if (!s) return SpeakerBoth;
    char* end{};
    const long v = std::strtol(s, &end, 0);
    return end != s ? ParseSpeakerMode(v) : SpeakerBoth;
}
// [Input] ControllerVolume in percent, 0 to 200. Unreadable text keeps 100.
inline int ParseRadioVolume(long value) { return int(std::clamp(value, 0L, 200L)); }
inline int ParseRadioVolume(const char* s) {
    if (!s) return 100;
    char* end{};
    const long v = std::strtol(s, &end, 0);
    return end != s ? ParseRadioVolume(v) : 100;
}

inline StereoSample Audio(const Frame& frame, double now, uint32_t base) {
    if (frame.feel != Full || !frame.Live(now)) return {};
    constexpr double tau = 6.283185307179586;
    float l = float(base & 65535) / 65535.f * .55f * float(std::sin(tau * 66 * now));
    float r = float(base >> 16) / 65535.f * .55f * float(std::sin(tau * 135 * now));
    for (const auto& pulse : frame.voices) {
        const double age = pulse.Age(now);
        if (age < 0) continue;
        auto v = SampleHaptic(pulse.wave, age, 1);
        l += pulse.left * v.left;
        r += pulse.right * v.right;
    }
    return { std::clamp(l, -.95f, .95f), std::clamp(r, -.95f, .95f) };
}

constexpr double kWaveLate = .05; // a wave that begins this late still plays from its start

// A footstep is over after 20 ms, sooner than the worker may wake after silence. It counts as due for longer,
// or the first step would start no stream and never be felt.
inline bool WaveDue(const Frame& f, double now) {
    if (f.feel != Full || !f.Live(now)) return false;
    for (const auto& pulse : f.voices)
        if (pulse.event != Event::None && now >= pulse.at && now - pulse.at < kWaveLate) return true;
    return false;
}

// A wireless report is fixed once it is sent, and a footstep is shorter than one. A new wave therefore begins
// with the next report and keeps that shift, or part of it would fall into the past.
class ReportWaves {
    struct { double at, shift; } known[Frame::Count]{};
public:
    Frame Align(Frame f, double start) {
        for (int i = 0; i < Frame::Count; ++i) {
            auto& pulse = f.voices[i];
            auto& k = known[i];
            if (pulse.at != k.at) {
                const double age = start - pulse.at;
                k = { pulse.at, age > 0 && age < kWaveLate ? age : 0 };
            }
            pulse.at += k.shift;
        }
        return f;
    }
};
} // namespace ub::controller
