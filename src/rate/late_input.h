#pragma once
#include <algorithm>
// The game works on frame n+1 while the render thread draws frame n, then stands still until that is done. By then the input in frame n+1 is already
// old. This moves most of that standing still to the start of the frame, before input is read. The render thread should not have to wait for that, so
// a small rest stays at the end, and the wait gets shorter five times faster than it gets longer.
// One long frame says nothing about the next ones: a wait learned from it made the frames after it long too, by up to 30 ms and for up to a second.
struct LateInput {
    double wait = 0, frame = 0; int nothing = 0;                             // seconds, seconds, frames in a row without any rest
    // idle: how long the game stood still at the end of the last frame. dt: length of that frame. Returns how long to wait now.
    double Next(double idle, double dt) {
        if (!(dt > 0) || dt > 0.1) return wait *= 0.5;                       // loading, or a break
        const bool hitch = frame && dt > 3 * frame;
        frame = frame ? frame + (std::min(dt, 2 * frame) - frame) * std::min(1.0, dt / 0.1) : dt;      // a slower pace that stays is learned within 0.3 s
        const double rest = std::clamp(frame * 0.03, 0.00002, 0.001);
        nothing = idle < rest * 0.1 ? nothing + 1 : 0;
        if (nothing > 3) wait *= 1 - 0.3 * std::min(1.0, dt / 0.005);        // the render thread is ready long before: only our wait holds the frame up
        const double off = std::min(idle, frame) - rest;
        if (!hitch || off < 0) wait += off * std::min(1.0, dt / (off > 0 ? 0.05 : 0.01));
        return wait = std::clamp(wait, 0.0, frame * 0.9);
    }
};
