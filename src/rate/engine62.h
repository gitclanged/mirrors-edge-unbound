#pragma once
#include "../core/core.h"
#include <algorithm>
#include <atomic>
#include <cmath>

namespace engine62 {
static_assert(std::atomic<float>::is_always_lock_free);

constexpr float step = float(ub::kStockDt);

// Actual real interval while Simulate is running, before time dilation.
inline float stepDt = step;
inline bool longStep() { return ub::Shared().inStep && stepDt!=step; }
struct Batch { int count; float alpha; bool cut; double interval=ub::kStockDt; };
struct Clock {
    double rest = 0;
    bool caughtUp = false;
    Batch advance(double seconds) {
        if (!(seconds >= 0 && std::isfinite(seconds))) { rest = 0; return {0, 1, true}; }
        // An engine float promoted back to double falls a few ulps short.
        if (seconds==double(step)) seconds=ub::kStockDt;
        double total = rest + seconds / ub::kStockDt;
        double due = std::floor(total + 1e-10);
        if (due>4) {
            // Consume the entire interval once, including the old fraction.
            // UWorld::Tick clamps game time to 0.4 s AFTER time dilation.
            // Capping real time here would shorten a hitch in Reaction Time.
            const double dt=seconds+rest*ub::kStockDt;
            rest=0;
            caughtUp=true;
            return {1,1,true,dt};
        }
        rest = std::max(0., total - due);
        // Once a slow picture showed the newest sample, a fast picture
        // before the next step may not move backwards along the same pair.
        if (due>=1) caughtUp=seconds>=ub::kStockDt;
        return {int(due), caughtUp ? 1.f : float(rest), false};
    }
};
// A deflection is a rate. Integrate the portion of each poll before the
// step boundary and retain the part after it. Releasing the stick cannot
// erase a turn already visible on a picture between steps.
struct StickAxis {
    float pending=0;
    float hitch(float rate,float before,double dt) {
        // Weight input already previewed before the hitch exactly once.
        const float share=float(ub::kStockDt/dt);
        const float average=rate+(pending-rate*before)*share;
        pending=0;
        return average;
    }
    float consume(float rate,float before,float after,bool stepped) {
        if (!stepped) {
            pending+=rate*(after-before);
            return 0;
        }
        const float complete=pending+rate*(1-before);
        pending=rate*after;
        return complete;
    }
};
struct Acceleration {
    float threshold;
    bool active;
    float apply(float value) const {
        if (!active || std::abs(value)<=threshold || threshold>=1) return value;
        const float k=(std::abs(value)-threshold)/(1-threshold);
        return value*(1+1.5f*k*k);
    }
    float inverse(float value,float raw) const {
        if (std::abs(value-apply(raw))<1e-6f) return raw;
        if (!active || std::abs(value)<=threshold || threshold>=1) return value;
        // A changing stick can straddle the nonlinear part of the response.
        float lo=threshold,hi=std::abs(value);
        for (int n=0; n<22; ++n) {
            float mid=(lo+hi)*.5f;
            if (apply(mid)<std::abs(value)) lo=mid;
            else hi=mid;
        }
        return std::copysign((lo+hi)*.5f,value);
    }
};
struct Vec { float x, y, z; };
struct Rot { int pitch, yaw, roll; };
struct View { Vec pos; Rot rot; float fov; };
static_assert(sizeof(View) == 28);
inline Vec operator+(Vec a, Vec b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
inline Vec operator-(Vec a, Vec b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
inline Vec operator*(Vec a, float k) { return {a.x*k, a.y*k, a.z*k}; }
inline float dot(Vec a, Vec b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
inline float length2(Vec a) { return dot(a,a); }
inline Vec mix(Vec a, Vec b, float k) { return a + (b-a)*k; }
inline int angle(int v) { return int16_t(v); }
inline int turn(int from, int to, float k) {
    return angle(from + int(std::round(angle(to-from)*k)));
}
inline bool cut(const View& a, const View& b) {
    return !(a.fov > 0 && b.fov > 0 && std::abs(a.fov-b.fov) < 15 &&
             length2(a.pos-b.pos) < 384*384 && std::abs(angle(a.rot.yaw-b.rot.yaw)) < 10923 &&
             std::abs(angle(a.rot.pitch-b.rot.pitch)) < 10923 && std::abs(angle(a.rot.roll-b.rot.roll)) < 10923);
}
// Contacts set bJustTeleported too. A hanging pawn can retain the bit
// until physics resumes. A normal step covers at most about 40 units.
inline bool displaced(bool teleported, Vec before, Vec after) {
    return teleported && length2(after-before)>128*128;
}
struct Sample {
    View view;
    Rot aim;
    bool free;
};
inline View picture(const Sample& a, const Sample& b, float k, Rot pending) {
    View v = b.view;
    v.pos = mix(a.view.pos,b.view.pos,k);
    v.fov = a.view.fov + (b.view.fov-a.view.fov)*k;
    v.rot.roll = turn(a.view.rot.roll,b.view.rot.roll,k);
    // Blend bob and recoil relative to the current aim. Only the game owns
    // constrained turns, and only simulation consumes the accumulated axes.
    auto axis = [&](int oldView, int view, int oldAim, int aim, int delta) {
        if (!a.free || !b.free) return turn(oldView,view,k);
        return angle(aim + delta + turn(oldView-oldAim,view-aim,k));
    };
    v.rot.yaw = axis(a.view.rot.yaw,v.rot.yaw,a.aim.yaw,b.aim.yaw,pending.yaw);
    v.rot.pitch = axis(a.view.rot.pitch,v.rot.pitch,a.aim.pitch,b.aim.pitch,pending.pitch);
    return v;
}
} // namespace engine62
