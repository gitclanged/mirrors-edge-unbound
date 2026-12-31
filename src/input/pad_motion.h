// The HID reader integrates motion. The game thread consumes differences
// from the last poll, without retaining a queue of reports or frames.
#pragma once
#include "dualsense.h"

namespace ub::pad {
struct TouchTrack {
    int id = -1, x{}, y{};
    bool moving{}, clicked{};
    double resume{}, restX{}, restY{};

    void Update(Look& sum, const dualsense::TouchPoint (&points)[2], bool click, double now) {
        if (clicked && !click) resume = now + .060;
        if (click && !clicked) ++sum.clicks;
        clicked = click;
        if (click || now < resume) { id = -1; return; }

        const dualsense::TouchPoint* finger = nullptr;
        for (const auto& p : points) {
            if (!p.active) continue;
            if (p.id == id) { finger = &p; break; }
            if (!finger) finger = &p;
        }
        if (!finger) { id = -1; return; }
        if (id != finger->id) {
            id = finger->id;
            x = finger->x;
            y = finger->y;
            moving = false;
            return;
        }
        double dx = finger->x - x, dy = y - finger->y;
        if (!moving) {
            // Discard exactly the dead travel, even when the first report
            // already spans much more than 16 units at a low report rate.
            const double length = std::sqrt(dx*dx + dy*dy);
            if (length < 16) return;
            dx *= 1 - 16 / length;
            dy *= 1 - 16 / length;
            moving = true;
        }
        x = finger->x;
        y = finger->y;
        Add(sum.touchX, restX, dx / 1920);
        Add(sum.touchY, restY, dy / 1920);
    }
};

struct Vector {
    double x{}, y{}, z{};
    Vector operator+(Vector b) const { return {x+b.x, y+b.y, z+b.z}; }
    Vector operator-(Vector b) const { return {x-b.x, y-b.y, z-b.z}; }
    Vector operator*(double f) const { return {x*f, y*f, z*f}; }
    double Dot(Vector b) const { return x*b.x + y*b.y + z*b.z; }
    Vector Cross(Vector b) const { return {y*b.z-z*b.y, z*b.x-x*b.z, x*b.y-y*b.x}; }
    Vector Unit() const { return *this * (1 / std::sqrt(Dot(*this))); }
};

// Adapted from SDL_hidapi_ps5.c (see LICENSES/SDL.txt). Work directly
// in degrees per second and g. Discard the whole set on any bad axis.
struct Calibration {
    struct Axis {
        double bias, scale;
        double Read(const uint8_t* p) const { return (Signed(p) - bias) * scale; }
    };
    static int Signed(const uint8_t* p) { return int16_t(p[0] | (p[1] << 8)); }
    static constexpr Axis rate{0, 1./16}, gravity{0, 1./8192};
    Axis gyro[3]{rate,rate,rate}, accel[3]{gravity,gravity,gravity};

    bool Decode(const uint8_t* data, size_t size) {
        *this = {};
        if (!data || size < 35 || data[0] != dualsense::kBtCalibrationFeatureId) return false;
        const int speed = Signed(data+19) + Signed(data+21);
        if (speed <= 0) return false;
        Calibration c;
        for (int i = 0; i < 3; ++i) {
            const int bias = Signed(data+1+2*i);
            const int span = Signed(data+7+4*i) - Signed(data+9+4*i);
            const int high = Signed(data+23+4*i);
            const int range = high - Signed(data+25+4*i);
            if (span <= 0 || range <= 0) return false;
            c.gyro[i] = {double(bias), double(speed)/span};
            c.accel[i] = {double(high - range/2), 2./range};
            if (std::abs(bias) > 1024 || std::abs(c.accel[i].bias) > 1024 ||
                std::abs(1 - c.gyro[i].scale/rate.scale) > .5 ||
                std::abs(1 - c.accel[i].scale/gravity.scale) > .5) return false;
        }
        *this = c;
        return true;
    }

    static Vector Read(const Axis (&axes)[3], const uint8_t* p) {
        return {axes[0].Read(p), axes[1].Read(p+2), axes[2].Read(p+4)};
    }
};

struct Gyro {
    struct Range {
        Vector low{}, high{};
        bool Include(Vector v, double limit) {
            low = {std::min(low.x,v.x), std::min(low.y,v.y), std::min(low.z,v.z)};
            high = {std::max(high.x,v.x), std::max(high.y,v.y), std::max(high.z,v.z)};
            Vector span = high - low;
            return std::max({span.x,span.y,span.z}) <= limit;
        }
    } rates, forces;
    Vector bias{}, total{}, last{}, up{}, calmRate{}, calmAccel{};
    double seconds{}, restYaw{}, restPitch{};
    double offset = .35; // largest rest reading about the vertical, in deg/s, that four seconds are enough for
    int run{};           // seconds in a row with the same reading
    uint32_t stamp{};
    bool started{}, oriented{}, settled{};

    void Forget() { seconds = 0; run = 0; total = {}; }

    // Learns what the sensor reads at rest. Peak-to-peak limits over the whole rest, after 50 ms of smoothing so that the noise of the
    // sensors does not count but a hand does: .012 g is about .7 degrees of tilt, and a hand at rest moves by more than .5 deg/s.
    void Learn(Vector rate, Vector accel, double dt) {
        const double k = dt / (.05 + dt);
        calmRate = calmRate + (rate - calmRate) * k;
        calmAccel = calmAccel + (accel - calmAccel) * k;
        const double g2 = accel.Dot(accel);
        if (rate.Dot(rate) >= 9 || g2 < .96*.96 || g2 > 1.04*1.04) { Forget(); return; }
        if ((!run && !seconds) || !rates.Include(calmRate,.5) || !forces.Include(calmAccel,.012)) {
            Forget();
            rates = {calmRate,calmRate};
            forces = {calmAccel,calmAccel};
        }
        total = total + rate * dt;
        seconds += dt;
        if (seconds < 1) return;
        const Vector mean = total * (1 / seconds);
        // A slow turn that begins after a long rest must prove itself from the start, like any other new reading.
        const Vector step = mean - last;
        run = run && step.Dot(step) <= .1*.1 ? run + 1 : 1;
        last = mean;
        total = {};
        seconds = 0;

        // Small changes are warmth and are followed at once. A larger one about the horizontal axes is no rotation if gravity has not
        // moved for four seconds. About the vertical nothing can tell a perfectly even turn from an offset, so there it takes ten
        // seconds, or four for the first rest and a plausible size.
        const Vector vertical = calmAccel.Unit(), change = mean - bias;
        const double about = change.Dot(vertical);
        const Vector across = change - vertical * about;
        const auto weight = [&](double size, int needed) { return size <= .1 ? .3 : run >= needed ? 1. : 0.; };
        const double turn = weight(std::abs(about), !settled && std::abs(mean.Dot(vertical)) <= offset ? 4 : 10);
        bias = bias + across * weight(std::sqrt(across.Dot(across)), 4) + vertical * (about * turn);
        settled |= turn == 1 || (turn && run >= 4);
    }

    // DualSense: its own clock, in thirds of a microsecond.
    void Update(Look& sum, Vector rate, Vector accel, uint32_t time) {
        const uint32_t ticks = time - stamp;
        const bool fresh = !started || ticks > 150000;
        stamp = time;
        started = true;
        if (fresh || ticks) Step(sum, rate, accel, fresh ? 0 : ticks / 3000000.);
    }

    // Zero seconds means a new start: nothing is known about the time before this sample.
    void Step(Look& sum, Vector rate, Vector accel, double dt) {
        const double g2 = accel.Dot(accel);
        const bool reliable = g2 >= .9*.9 && g2 <= 1.1*1.1;
        if (!dt) {
            Forget();
            calmRate = rate;
            calmAccel = accel;
            oriented = reliable;
            if (oriented) up = accel.Unit();
            return;
        }
        Learn(rate, accel, dt);
        rate = rate - bias;
        if (oriented) {
            // A stationary world vector turns backwards in pad space.
            const auto angle = rate * (dt * .017453292519943295);
            up = (up + up.Cross(angle)).Unit();
            if (reliable) up = (up + (accel.Unit() - up) * (dt / (.5 + dt))).Unit();
        } else if (reliable) {
            up = accel.Unit();
            oriented = true;
        }
        double yaw = -rate.y;
        if (oriented) {
            // Without the sideways part, looking up or down with a pad held at a slant cannot turn the camera.
            const double world = -(up.y*rate.y + up.z*rate.z);
            const double speed = std::sqrt(rate.y*rate.y + rate.z*rate.z);
            yaw = std::copysign(std::min(std::abs(world)*1.41, speed), world);
        }
        Add(sum.yaw, restYaw, yaw*dt);
        Add(sum.pitch, restPitch, rate.x*dt);
    }
};

enum Motion : unsigned { Finger = 1, Rotation = 2 };
struct ReaderMotion {
    Look sum{};
    TouchTrack finger{};
    Gyro gyro{};
    unsigned enabled{};

    void Update(dualsense::InputReport& r, const uint8_t* common, const Calibration& c,
                unsigned want, double now, bool gap) {
        if (gap || (want & ~enabled & Finger)) finger.id = -1;
        if (want & ~enabled & Rotation) gyro = {};
        enabled = want;
        if (want & Finger) finger.Update(sum, r.touch, r.touchpadClick, now);
        if (want & Rotation) {
            if (gap) gyro.started = false;
            gyro.Update(sum, c.Read(c.gyro, common+15), c.Read(c.accel, common+21), dualsense::ReadLe32(common+27));
        }
        ++sum.reports;
        r.look = sum;
    }
};

struct Movement {
    double touchX{}, touchY{}, yaw{}, pitch{};
    bool Any() const { return touchX || touchY || yaw || pitch; }
    struct Counts { float x{}, y{}; };
    Counts Mouse(double percent, double factor, float sensitivity, float sx, float sy, bool inverted) const {
        if (!(sensitivity > 0 && sx > 0 && sy > 0)) return {};
        const double units = (65536./360) / sensitivity;
        const float x = float((touchX*1.8*percent + yaw*factor) * units / sx);
        const float y = float((touchY*1.8*percent + pitch*(inverted ? -factor : factor)) * units / (sy*1.78));
        return std::isfinite(x) && std::isfinite(y) ? Counts{x,y} : Counts{};
    }
    Movement Take(double fraction) {
        Movement m{touchX*fraction, touchY*fraction, yaw*fraction, pitch*fraction};
        touchX -= m.touchX; touchY -= m.touchY; yaw -= m.yaw; pitch -= m.pitch;
        return m;
    }
};

struct Spread {
    int slot = -1;
    unsigned session{};
    Look last{};
    double pollAt{}, reportAt{}, left{};
    Movement pending{};
    double since{}, turn{}, tilt{};

    // Net travel in a short window. Ignore sensor noise and the last few
    // units of jitter if a finger rests on the pad after a swipe.
    bool Active(const Movement& m, double now) {
        if (now - since > .05) { since = now; turn = tilt = 0; }
        turn += m.yaw + m.touchX*180;
        tilt += m.pitch + m.touchY*180;
        if (turn*turn + tilt*tilt < .4*.4) return false;
        turn = tilt = 0;
        return true;
    }

    Movement Poll(int source, unsigned id, const Look& newest, bool clicked, double now) {
        const double dt = now - pollAt;
        const uint32_t n = newest.reports - last.reports;
        if (slot != source || session != id || dt < 0 || dt > .0999999 || n > 0x7fffffff) {
            *this = {source, id, newest, now, now};
            return {};
        }
        pollAt = now;
        clicked |= newest.clicks != last.clicks; // pressed and released since the last poll
        if (clicked) pending.touchX = pending.touchY = 0;
        if (n) {
            Movement next{clicked ? 0 : Delta(newest.touchX,last.touchX), clicked ? 0 : Delta(newest.touchY,last.touchY),
                          Delta(newest.yaw,last.yaw), Delta(newest.pitch,last.pitch)};
            const double interval = std::clamp((now-reportAt)/n, .001, .020);
            last = newest;
            reportAt = now;
            if (next.Any()) {
                pending.touchX += next.touchX; pending.touchY += next.touchY;
                pending.yaw += next.yaw; pending.pitch += next.pitch;
                left = interval;
            }
        }
        if (!left) return {};
        // Include this frame. Pay the exact remainder on the last one.
        const double fraction = dt + 1e-9 >= left ? 1 : dt/left;
        left = fraction == 1 ? 0 : left-dt;
        return pending.Take(fraction);
    }
};
} // namespace ub::pad
