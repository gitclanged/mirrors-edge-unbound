// The fast matrix-to-rotation conversion against the original formula in double precision.
#include "../src/core/fast_rotator.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
static const double K = 32768 / 3.14159265358979323846;
static void Stock(const float* m, int* o) {                    // the engine's steps, without its sine table
    double yaw = std::atan2((double)m[1], (double)m[0]), pitch = std::atan2((double)m[2], std::sqrt((double)m[0] * m[0] + (double)m[1] * m[1]));
    double s = -std::sin(yaw), c = std::cos(yaw);
    o[0] = (int)std::lrint(pitch * K); o[1] = (int)std::lrint(yaw * K); o[2] = (int)std::lrint(std::atan2(s * m[8] + c * m[9], s * m[4] + c * m[5]) * K);
}
int main() {
    std::mt19937 g(1); std::uniform_real_distribution<double> u(-3.14159265, 3.14159265); int bad = 0, worst = 0, n = 0;
    auto check = [&](double p, double y, double r, double scale) {
        double cp = cos(p), sp = sin(p), cy = cos(y), sy = sin(y), cr = cos(r), sr = sin(r);
        float m[16] = { float(cp * cy * scale), float(cp * sy * scale), float(sp * scale), 0, float((sr * sp * cy - cr * sy) * scale), float((sr * sp * sy + cr * cy) * scale), float(-sr * cp * scale), 0,
                        float(-(cr * sp * cy + sr * sy) * scale), float((cy * sr - cr * sp * sy) * scale), float(cr * cp * scale), 0, 0, 0, 0, 1 };
        int a[3], b[3]; ub::MatrixToRotator(m, a); Stock(m, b); ++n;
        for (int i = 0; i < 3; ++i) { int d = std::abs((short)(a[i] - b[i])); if (d > worst) worst = d; if (d > 1) { if (bad++ < 5) printf("  pitch %.4f yaw %.4f roll %.4f: %d %d %d, expected %d %d %d\n", p, y, r, a[0], a[1], a[2], b[0], b[1], b[2]); break; } }
    };
    for (int i = 0; i < 2000000; ++i) check(u(g) / 2 * .999, u(g), u(g), i % 3 ? 1 : 1 + 20 * std::abs(u(g)));
    const double q = 1.57079632679;
    for (int p = -8; p <= 8; ++p) for (int y = -4; y <= 4; ++y) for (int r = -4; r <= 4; ++r) if (std::abs(p) < 8) check(p * q / 8, y * q / 2, r * q / 2, 1);
    float zero[16]{}; int z[3] = { 9, 9, 9 }; ub::MatrixToRotator(zero, z); if (z[0] || z[1] || z[2]) { ++bad; printf("  zero matrix gives %d %d %d\n", z[0], z[1], z[2]); }
    float up[16] = { 0, 0, 1, 0, 0, 1, 0, 0, -1, 0, 0, 0 }; int a[3], b[3]; ub::MatrixToRotator(up, a); Stock(up, b); if (a[0] != b[0] || a[1] != b[1] || a[2] != b[2]) { ++bad; printf("  straight up: %d %d %d, expected %d %d %d\n", a[0], a[1], a[2], b[0], b[1], b[2]); }
    printf("matrix to rotation: %d matrices, largest difference %d unit(s), %d failures\n", n, worst, bad);
    return bad != 0;
}
