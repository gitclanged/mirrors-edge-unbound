#pragma once
#include <algorithm>
#include <cmath>
// Where the player looks, and how large something is in the picture.
struct Sight {
    float eye[3], ahead[3], right[3], up[3], tanX, tanY, pixels;             // pixels: width of a thing one unit wide at a distance of one unit
    bool on = false;

    // Rotation in the engine's units, 65536 a turn. fov: horizontal, in degrees.
    void Set(const float* at, const int* turn, float fov, float width, float height) {
        on = fov > 1 && fov < 175 && width > 0 && height > 0; if (!on) return;
        const float k = 6.28318531f / 65536; float sp = std::sin(turn[0] * k), cp = std::cos(turn[0] * k), sy = std::sin(turn[1] * k), cy = std::cos(turn[1] * k), sr = std::sin(turn[2] * k), cr = std::cos(turn[2] * k);
        float f[3] = { cp * cy, cp * sy, sp }, r[3] = { sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, -sr * cp }, u[3] = { -(cr * sp * cy + sr * sy), cy * sr - cr * sp * sy, cr * cp };
        for (int i = 0; i < 3; ++i) { eye[i] = at[i]; ahead[i] = f[i]; right[i] = r[i]; up[i] = u[i]; }
        tanX = std::tan(fov * 0.00872664626f); tanY = tanX * height / width; pixels = width * 0.5f / tanX;
    }
    // Place in the picture, -1 to 1 from left to right and from bottom to top. Only for things in front.
    void Place(const float* p, float& x, float& y) const {
        float d = 0; x = y = 0; for (int i = 0; i < 3; ++i) { float v = p[i] - eye[i]; d += v * ahead[i]; x += v * right[i]; y += v * up[i]; }
        d = std::max(d, 1.0f); x /= d * tanX; y /= d * tanY;
    }
    // Size in pixels of a ball at p, 0 when it is outside the picture, or `wide` times the picture. Walls in between are not looked at.
    float Size(const float* p, float radius, float wide = 1) const {
        if (!on) return 0;
        const float tx = tanX * wide, ty = tanY * wide;
        float v[3] = { p[0] - eye[0], p[1] - eye[1], p[2] - eye[2] }, d = 0, x = 0, y = 0;
        for (int i = 0; i < 3; ++i) { d += v[i] * ahead[i]; x += v[i] * right[i]; y += v[i] * up[i]; }
        if (d <= -radius || std::fabs(x) > std::max(d, 0.0f) * tx + radius * std::sqrt(1 + tx * tx) || std::fabs(y) > std::max(d, 0.0f) * ty + radius * std::sqrt(1 + ty * ty)) return 0;
        return 2 * radius * pixels / std::max(d, radius);
    }
    // Would the player see it go? With a margin around the picture, because pieces need a second to shrink and the view can turn.
    bool Sees(const float* p, float radius) const { return Size(p, radius, 1.25f) >= 2; }
    // Which piece goes first when there are too many: higher first. All that nobody sees, the farthest of them first, then the smallest in the picture.
    float Spare(const float* p, float radius) const {
        if (float px = Size(p, radius, 1.25f); px >= 2) return 1 / px;
        float d = 0; if (on) for (int i = 0; i < 3; ++i) d += (p[i] - eye[i]) * (p[i] - eye[i]); return 1 + std::sqrt(d);
    }
};
