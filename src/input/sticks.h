// Pure thumbstick dead-zone, response-curve, speed, and Y-inversion shaping.
//
// Mirror's Edge applies a fixed 0.3 per-axis dead zone afterwards (DefaultInput.ini).
// When active, we apply a round dead zone first, shape radial magnitude (curve and speed
// on the right stick only; linear full-tilt-preserving response on the left stick), and
// pre-compensate each active axis into [0.3+, 1.0] so the first movement past our round
// zone lands at 9831 (just above 0.3 * 32768 = 9830.4) and full tilt stays full tilt
// with direction preserved after the game's 0.3 per-axis cut.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace ub::sticks {

constexpr double kGameDeadZone = 0.3;
constexpr double kPosMax = 32767.0;
constexpr double kNegMax = 32768.0;
constexpr double kMinActive = 9831.0; // smallest integer count above 0.3 * 32768 (9830.4)

struct StickSettings {
    int dead = -1;      // -1 = untouched; 0..40 = round dead zone in per cent
    int curve = 100;    // 100..300 = exponent * 100 on right stick length past zone
    int speed = 100;    // 25..100 = per cent of right stick length
    bool invert = false;// true = invert right stick Y only

    constexpr bool IsDefault() const {
        return dead < 0 && curve == 100 && speed == 100 && !invert;
    }
};

inline int ClampDeadZone(int v) { return v < 0 ? -1 : std::clamp(v, 0, 40); }
inline int ClampCurve(int v) { return std::clamp(v, 100, 300); }
inline int ClampSpeed(int v) { return std::clamp(v, 25, 100); }

inline int ParseIntOr(const char* s, int fallback) {
    if (!s || !*s) return fallback;
    char* end = nullptr;
    long v = std::strtol(s, &end, 10);
    return (end != s && !*end) ? int(v) : fallback;
}

// Pack/unpack StickSettings into a single lock-free 32-bit word for atomic polling.
inline uint32_t Pack(const StickSettings& s) {
    uint32_t d = uint32_t(ClampDeadZone(s.dead) + 1) & 0x3Fu; // 0..41
    uint32_t c = uint32_t(ClampCurve(s.curve)) & 0x1FFu;      // 100..300
    uint32_t p = uint32_t(ClampSpeed(s.speed)) & 0xFFu;       // 25..100
    uint32_t inv = s.invert ? 1u : 0u;
    return d | (c << 6) | (p << 15) | (inv << 23);
}

inline StickSettings Unpack(uint32_t w) {
    StickSettings s;
    s.dead = int(w & 0x3Fu) - 1;
    s.curve = int((w >> 6) & 0x1FFu);
    s.speed = int((w >> 15) & 0xFFu);
    s.invert = ((w >> 23) & 1u) != 0;
    return s;
}

inline constexpr uint32_t kDefaultPacked = 0u | (100u << 6) | (100u << 15);

inline double NormalizeAxis(short v) {
    return v < 0 ? (double(v) / kNegMax) : (double(v) / kPosMax);
}

inline short InvertAxisExact(short v) {
    return v == -32768 ? short(32767) : short(-v);
}

// Pre-compensate a desired post-deadzone game axis value v in [-1, 1] into a raw XInput short
// so that after the game cuts 0.3 per axis, it recovers v.
inline short EncodeForGameCut(double v) {
    if (v == 0.0) return 0;
    double a = std::clamp(std::fabs(v), 0.0, 1.0);
    if (v > 0.0) {
        long raw = std::lround(kMinActive + a * (kPosMax - kMinActive));
        return short(std::clamp(raw, 9831L, 32767L));
    }
    long raw = std::lround(kMinActive + a * (kNegMax - kMinActive));
    return short(-std::clamp(raw, 9831L, 32768L));
}

// Models the game's subsequent 0.3 per-axis cut (DefaultInput.ini) on a raw XInput short.
inline double GameCutAxis(short raw) {
    double u = raw < 0 ? (double(raw) / kNegMax) : (double(raw) / kPosMax);
    double a = std::fabs(u);
    if (a <= kGameDeadZone) return 0.0;
    double out = (a - kGameDeadZone) / (1.0 - kGameDeadZone);
    if (out > 1.0) out = 1.0;
    return u < 0.0 ? -out : out;
}

inline void ShapeStick(short& x, short& y, int deadPercent, int curvePct, int speedPct, bool invertY) {
    double nx = NormalizeAxis(x);
    double ny = NormalizeAxis(y);
    if (invertY) ny = -ny;

    double r = std::hypot(nx, ny);
    double dz = double(std::clamp(deadPercent, 0, 40)) * 0.01;
    if (!(r > dz) || !(r > 0.0)) {
        x = 0;
        y = 0;
        return;
    }

    double dx = nx / r;
    double dy = ny / r;
    double rClamped = r < 1.0 ? r : 1.0;
    double t = (rClamped - dz) / (1.0 - dz); // in (0, 1]

    double m = t;
    int c = ClampCurve(curvePct);
    if (c != 100) m = std::pow(m, double(c) * 0.01);
    int sp = ClampSpeed(speedPct);
    if (sp != 100) m *= double(sp) * 0.01;

    x = EncodeForGameCut(dx * m);
    y = EncodeForGameCut(dy * m);
}

inline void Shape(short& lx, short& ly, short& rx, short& ry, const StickSettings& s) {
    if (s.IsDefault()) return;

    if (s.dead >= 0) {
        // Left stick: round dead zone only; linear, full tilt preserved exactly.
        ShapeStick(lx, ly, s.dead, 100, 100, false);
    }

    if (s.dead < 0 && s.curve == 100 && s.speed == 100) {
        if (s.invert) ry = InvertAxisExact(ry);
        return;
    }

    int rightDead = s.dead >= 0 ? s.dead : 30;
    ShapeStick(rx, ry, rightDead, s.curve, s.speed, s.invert);
}

} // namespace ub::sticks
