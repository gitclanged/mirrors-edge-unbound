// Offline unit tests for src/input/sticks.h:
// - defaults byte-for-byte identical across all 65536 values and 2D pairs
// - all 65536 values on each axis: dead zone, first step > 0.3, monotonicity, full tilt, asymmetric -32768
// - diagonals and round dead-zone boundary in all 4 quadrants
// - direction preserved within 0.5 degrees after the game's 0.3 per-axis cut
// - LookCurve (100..300), LookSpeed (25..100), InvertStick (right stick Y only), left stick unaffected
// - atomic 32-bit Pack/Unpack round-trip
#include "../src/input/sticks.h"
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace ub::sticks;

static int g_fails = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        if (g_fails < 30) std::printf("FAIL line %d: %s\n", __LINE__, #cond); \
        ++g_fails; \
    } \
} while (0)

static double GameEngineCut(short raw) {
    // MirrorsEdge.exe normalizes XInput shorts by 1/32768.0f and cuts 0.3 per axis.
    double u = double(raw) / 32768.0;
    double a = std::fabs(u);
    if (a <= 0.3) return 0.0;
    double v = (a - 0.3) / 0.7;
    if (v > 1.0) v = 1.0;
    return u < 0.0 ? -v : v;
}

static double AngleDiffDeg(double aRad, double bRad) {
    constexpr double kPi = 3.14159265358979323846;
    double d = std::fmod(aRad - bRad, 2.0 * kPi);
    if (d > kPi) d -= 2.0 * kPi;
    if (d < -kPi) d += 2.0 * kPi;
    return std::fabs(d) * (180.0 / kPi);
}

static void TestDefaultsIdentical() {
    StickSettings def{};
    CHECK(def.IsDefault());
    CHECK(Pack(def) == kDefaultPacked);

    for (int v = -32768; v <= 32767; ++v) {
        short lx = short(v), ly = short(-1 - v);
        short rx = short(v), ry = short(v ^ 0x5555);
        short elx = lx, ely = ly, erx = rx, ery = ry;
        Shape(lx, ly, rx, ry, def);
        CHECK(lx == elx && ly == ely && rx == erx && ry == ery);
    }
}

static void TestPackUnpack() {
    for (int d : { -1, 0, 1, 10, 25, 40 }) {
        for (int c : { 100, 125, 160, 200, 300 }) {
            for (int sp : { 25, 50, 75, 100 }) {
                for (bool inv : { false, true }) {
                    StickSettings s{ d, c, sp, inv };
                    StickSettings u = Unpack(Pack(s));
                    CHECK(u.dead == d && u.curve == c && u.speed == sp && u.invert == inv);
                }
            }
        }
    }
}

static void TestAll65536AxisValues() {
    const int deads[] = { 0, 5, 10, 20, 40 };
    const int curves[] = { 100, 150, 200, 300 };
    const int speeds[] = { 25, 50, 75, 100 };

    for (int dz : deads) {
        // Left stick X and Y across all 65536 values: monotone, round zone, first step > 0.3, full tilt exact.
        for (int axis = 0; axis < 2; ++axis) {
            short prev = -32768;
            bool firstPosChecked = false;
            int lastNegActive = 0;
            for (int v = -32768; v <= 32767; ++v) {
                short lx = axis == 0 ? short(v) : 0;
                short ly = axis == 1 ? short(v) : 0;
                short rx = 0, ry = 0;
                // Deliberately set non-default right-stick curve/speed/invert to verify left stick is unaffected.
                StickSettings s{ dz, 250, 40, true };
                Shape(lx, ly, rx, ry, s);
                short out = axis == 0 ? lx : ly;
                short other = axis == 0 ? ly : lx;
                CHECK(other == 0);
                if (v > -32768) CHECK(out >= prev);
                prev = out;

                double norm = std::fabs(NormalizeAxis(short(v)));
                if (norm <= dz * 0.01 + 1e-12) {
                    CHECK(out == 0);
                } else {
                    if (v > 0) {
                        CHECK(out >= 9831);
                        CHECK(GameEngineCut(out) > 0.0);
                        if (!firstPosChecked) {
                            // Very first count past dead zone lands right above 0.3 (9831..9860).
                            CHECK(out >= 9831 && out <= 9860);
                            firstPosChecked = true;
                        }
                    } else {
                        CHECK(out <= -9831);
                        CHECK(GameEngineCut(out) < 0.0);
                        lastNegActive = out;
                    }
                }
            }
            CHECK(lastNegActive <= -9831 && lastNegActive >= -9860);

            // Exact full tilt on left stick at both asymmetric -32768 and +32767.
            short lxMin = axis == 0 ? -32768 : 0, lyMin = axis == 1 ? -32768 : 0;
            short lxMax = axis == 0 ?  32767 : 0, lyMax = axis == 1 ?  32767 : 0;
            short rx = 0, ry = 0;
            Shape(lxMin, lyMin, rx, ry, StickSettings{ dz, 300, 25, true });
            Shape(lxMax, lyMax, rx, ry, StickSettings{ dz, 300, 25, true });
            CHECK((axis == 0 ? lxMin : lyMin) == -32768);
            CHECK((axis == 0 ? lxMax : lyMax) ==  32767);
        }

        // Right stick across curves, speeds, and Y-inversion over all 65536 values.
        for (int c : curves) {
            for (int sp : speeds) {
                StickSettings s{ dz, c, sp, false };
                short prevX = -32768;
                for (int v = -32768; v <= 32767; ++v) {
                    short lx = 0, ly = 0, rx = short(v), ry = 0;
                    Shape(lx, ly, rx, ry, s);
                    CHECK(ry == 0);
                    if (v > -32768) CHECK(rx >= prevX);
                    prevX = rx;
                }
                // Full tilt stays exact when speed == 100 regardless of dead zone or curve.
                if (sp == 100) {
                    short lx = 0, ly = 0, rxNeg = -32768, ry = 0, rxPos = 32767;
                    Shape(lx, ly, rxNeg, ry, s);
                    Shape(lx, ly, rxPos, ry, s);
                    CHECK(rxNeg == -32768 && rxPos == 32767);
                } else {
                    short lx = 0, ly = 0, rxPos = 32767, ry = 0;
                    Shape(lx, ly, rxPos, ry, s);
                    CHECK(std::fabs(GameEngineCut(rxPos) - sp * 0.01) < 0.005);
                }
            }
        }
    }

    // Asymmetric -32768 and monotonicity on inverted right-stick Y across all 65536 values.
    for (int dz : { -1, 0, 15 }) {
        StickSettings inv{ dz, 100, 100, true };
        short prevY = 32767;
        for (int v = -32768; v <= 32767; ++v) {
            short lx = 1234, ly = -5678, rx = 4321, ry = short(v);
            Shape(lx, ly, rx, ry, inv);
            if (dz < 0) CHECK(lx == 1234 && ly == -5678 && rx == 4321);
            if (v > -32768) CHECK(ry <= prevY);
            prevY = ry;
        }
        short lx = 0, ly = 0, rx = 0, ryMin = -32768, ryMax = 32767;
        Shape(lx, ly, rx, ryMin, inv);
        Shape(lx, ly, rx, ryMax, inv);
        CHECK(ryMin == 32767);
        CHECK(dz < 0 ? (ryMax == -32767) : (ryMax == -32768));
    }
}

static void TestDiagonalsAndDirection() {
    constexpr double kPi = 3.14159265358979323846;

    for (int dz : { 0, 10, 25, 40 }) {
        for (int c : { 100, 200, 300 }) {
            for (int sp : { 50, 100 }) {
                StickSettings s{ dz, c, sp, false };
                double dzFrac = dz * 0.01;

                // Test 360 angles around the circle, including cardinals and 45-degree diagonals.
                for (int deg = 0; deg < 360; ++deg) {
                    double rad = deg * (kPi / 180.0);
                    double cs = std::cos(rad), sn = std::sin(rad);

                    // Inside round dead zone: must be (0, 0) even on diagonals where square dead zone would leak.
                    if (dz > 0) {
                        double rIn = dzFrac * 0.98;
                        short ix = short(std::lround(rIn * cs * 32767.0));
                        short iy = short(std::lround(rIn * sn * 32767.0));
                        short lx = ix, ly = iy, rx = ix, ry = iy;
                        Shape(lx, ly, rx, ry, s);
                        CHECK(lx == 0 && ly == 0 && rx == 0 && ry == 0);
                    }

                    // Monotone radial progression and direction accuracy within 0.5 degrees after game 0.3 cut.
                    double prevMagL = 0.0, prevMagR = 0.0;
                    for (int step = 1; step <= 20; ++step) {
                        double r = dzFrac + (1.0 - dzFrac) * (step / 20.0);
                        short ix = cs < 0 ? short(std::lround(r * cs * 32768.0))
                                          : short(std::lround(r * cs * 32767.0));
                        short iy = sn < 0 ? short(std::lround(r * sn * 32768.0))
                                          : short(std::lround(r * sn * 32767.0));
                        double inAngle = std::atan2(NormalizeAxis(iy), NormalizeAxis(ix));

                        short lx = ix, ly = iy, rx = ix, ry = iy;
                        Shape(lx, ly, rx, ry, s);

                        double glx = GameEngineCut(lx), gly = GameEngineCut(ly);
                        double grx = GameEngineCut(rx), gry = GameEngineCut(ry);
                        double magL = std::hypot(glx, gly);
                        double magR = std::hypot(grx, gry);

                        CHECK(magL >= prevMagL - 1e-4);
                        CHECK(magR >= prevMagR - 1e-4);
                        prevMagL = magL;
                        prevMagR = magR;

                        // Once effective magnitude is past tiny 1-LSB quantization near zero, direction is < 0.5 deg.
                        if (magL >= 0.03) {
                            double outAngleL = std::atan2(gly, glx);
                            CHECK(AngleDiffDeg(outAngleL, inAngle) <= 0.5);
                        }
                        if (magR >= 0.03) {
                            double outAngleR = std::atan2(gry, grx);
                            CHECK(AngleDiffDeg(outAngleR, inAngle) <= 0.5);
                        }
                    }

                    // Full tilt at every angle on left stick gives unit magnitude (1.0) in the game.
                    short fx = cs < 0 ? short(std::lround(cs * 32768.0)) : short(std::lround(cs * 32767.0));
                    short fy = sn < 0 ? short(std::lround(sn * 32768.0)) : short(std::lround(sn * 32767.0));
                    short lx = fx, ly = fy, rx = fx, ry = fy;
                    Shape(lx, ly, rx, ry, s);
                    double fullL = std::hypot(GameEngineCut(lx), GameEngineCut(ly));
                    CHECK(std::fabs(fullL - 1.0) < 0.003);
                    if (sp == 100) {
                        double fullR = std::hypot(GameEngineCut(rx), GameEngineCut(ry));
                        CHECK(std::fabs(fullR - 1.0) < 0.003);
                    }
                }
            }
        }

        // Square-gate corners: (-32768/-32768), (32767/32767), (-32768/32767), (32767/-32768).
        const short corners[4][2] = {
            {  32767,  32767 },
            { -32768,  32767 },
            { -32768, -32768 },
            {  32767, -32768 },
        };
        for (const auto& pt : corners) {
            short lx = pt[0], ly = pt[1], rx = pt[0], ry = pt[1];
            Shape(lx, ly, rx, ry, StickSettings{ dz, 200, 100, false });
            double glx = GameEngineCut(lx), gly = GameEngineCut(ly);
            CHECK(std::fabs(std::hypot(glx, gly) - 1.0) < 0.003);
            double wantAng = std::atan2(NormalizeAxis(pt[1]), NormalizeAxis(pt[0]));
            CHECK(AngleDiffDeg(std::atan2(gly, glx), wantAng) <= 0.5);
        }
    }
}

int main() {
    TestDefaultsIdentical();
    TestPackUnpack();
    TestAll65536AxisValues();
    TestDiagonalsAndDirection();
    std::printf("sticks_test: %d failures\n", g_fails);
    return g_fails != 0;
}
