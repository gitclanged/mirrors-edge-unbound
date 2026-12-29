#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
// Where the time of a picture went. Counted by the renderer all the time (src/util/util_pace.h of our DXVK, DxvkPaceTimes) and by frame.cpp.
namespace pace {
enum Part {                                                 // the renderer's order, never change it
    Flush, AcquireFront, Latency,                           // render thread: handing over the picture, the present before, the picture before
    Input,                                                  // game thread: inside the driver's Anti-Lag
    Marker, Present, Release, Acquire, Submit, SubmitIdle,  // the renderer's submit thread: inside the driver, one call after the other, and without work
    Card, CardIdle,                                         // its queue thread: until the card is done, and without work
    Pictures, Inputs, Skipped,                              // calls, not times
    kParts
};
// One picture as the game thread sees it, in milliseconds. The renderer's times belong to the pictures it worked on meanwhile.
struct Picture {
    double at;                                              // seconds, ub::Now()
    float ms, limit, late, before, fence;                   // whole picture; our two waits; Anti-Lag; standing still for the render thread at the end
    float part[kParts];
};
// A stuck pace: many pictures in a row that take long although nobody works. Time inside the calls that show a picture and LateInput's own wait count
// as not working. The wanted wait for the frame rate limit does not. Anti-Lag's wait counts only while the card is idle: when the card is the slow
// one, holding the game back is Anti-Lag's job. The calls that show a picture count even then: with a slow card they stay short, and while the screen
// keeps the images the card seems busy, because its work stands in front of an image that is not free yet.
struct Watcher {
    static constexpr int kRow = 12, kEnd = 3; static constexpr double kLeast = 0.25;                     // pictures to begin and to end, seconds to be worth a line
    int slow = 0, fast = 0, count = 0; double from = 0, last = 0, sum = 0, part[kParts]{}, late = 0, limit = 0; bool on = false;
    double least = 0, most = 0, squares = 0, pairs = 0, before = 0;
    double usual = 0;                                       // ms, average of the pictures that were not stuck
    enum { Nothing, Noticed, Lasts, Ended }; static constexpr double kLasts = 2;                         // seconds after which the end is not waited for
    int told = Nothing;
    static float Held(const Picture& p, bool vsync) {
        return p.part[Marker] + p.part[Present] + (vsync ? 0 : p.part[Release] + p.part[Acquire]) + p.late + (p.part[Card] < 0.6f * p.ms ? p.part[Input] : 0);
    }
    static bool Slow(const Picture& p, bool vsync) { return p.ms > 4 && p.ms < 100 && Held(p, vsync) > 0.6f * p.ms; }
    void Clear() { told = Nothing; slow = fast = count = 0; sum = late = limit = least = most = squares = pairs = before = 0; std::fill_n(part, (int)kParts, 0.0); on = false; }
    void Add(const Picture& p) {
        if (!count) from = p.at - p.ms / 1000;
        const double d = p.ms - 10; least = count ? std::min(least, (double)p.ms) : p.ms; most = std::max(most, (double)p.ms); squares += d * d; if (count) pairs += d * before; before = d;
        last = p.at; ++count; sum += p.ms; late += p.late; limit += p.limit; for (int i = 0; i < kParts; ++i) part[i] += p.part[i];
    }
    // Does a picture that came late make the next one shorter? About -0.5: all of them hang on one clock outside, the screen's for example. About 0: each waits anew.
    double Neighbours() const { const double m = sum / count - 10, v = squares / count - m * m; return count > 2 && v > 1e-9 ? (pairs / (count - 1) - m * m) / v : 0; }
    // Noticed once per stretch, as soon as it is worth telling. Lasts once, when it goes on: a game that is ended in the middle of it has no end of the
    // stretch to tell. Ended with the last picture; its numbers stay until the next one.
    int Next(const Picture& p, bool vsync) {
        if (ended) { Clear(); ended = false; }
        if (Slow(p, vsync)) {
            fast = 0; ++slow; Add(p); on |= slow >= kRow; const double s = last - from;
            if (on && told == Nothing && s >= kLeast) return told = Noticed;
            if (on && told == Noticed && s >= kLasts) return told = Lasts;
            return Nothing;
        }
        if (!on) { if (count) Clear(); if (p.ms < 100) usual += (p.ms - usual) * (usual ? 0.01 : 1); return Nothing; }
        if (++fast < kEnd) return Nothing;
        ended = told != Nothing; if (!ended) Clear();
        return ended ? Ended : Nothing;
    }
    bool ended = false;
};
// The screen keeps the images. When the game comes back to the front and has a long picture in just that moment, a screen with a variable refresh rate
// may begin at its slowest rate, about 100 a second, and take one picture each time although two more are waiting. The game then waits for a free image in
// every single picture, so it never gets fast enough for the screen to follow it up again (docs/dev/SLOW_FRAMES.md).
// This says when it is time to do something about it: eight pictures in a row, all held by the wait for an image and all equally long. A screen that
// comes back to its usual rate step by step makes them shorter each time and is left alone. Each try is a throw of the dice, so while the same stretch
// goes on it is asked for again, five times at most, as soon as it is clear that the last one did not help (0.3 s of evenly held pictures). Pauses of 1, 2, 4 .. s if the
// state comes back within 10 s, and never again after three stretches in which nothing helped.
struct Kept {
    static constexpr int kRow = 8, kFree = 20, kFailures = 3, kTries = 5; static constexpr double kSwitch = 0.15, kSoon = 0.3, kCalm = 10;     // pictures, pictures, stretches, tries in each, seconds
    enum { Nothing, Act, Helped, Failed };
    int row = 0, free = 0, failed = 0, series = 0, tries = 0; float least = 0, most = 0, stuck = 0; double acted = -1e9; bool asked = false, used = false;
    static bool Held(const Picture& p) { return p.ms > 4 && p.ms < 60 && p.part[Acquire] + p.part[Release] > 0.6f * p.ms; }
    // Was it faster before, or is the screen itself much faster? ms, 0 = not known. If neither, a vertical sync that somebody else forces looks the same.
    static bool TooSlow(float ms, double usual, double refresh) { return usual > 0 && 2 * usual < ms || refresh > 0 && 2.5 * refresh < ms; }
    int Next(const Picture& p) {
        const bool held = Held(p), even = held && row && p.ms < 1.15f * least && p.ms > 0.87f * most;
        row = even ? row + 1 : held; least = even ? std::min(least, p.ms) : p.ms; most = even ? std::max(most, p.ms) : p.ms; used &= even;
        if (asked) {                                        // did it help? The way back to the direct one takes a moment, those pictures say nothing
            // Only what holds the pictures counts, not how long they are: with a limit or a slow card the free ones are long too. And no time limit: a
            // level that loads just now says nothing.
            const double s = p.at - acted; free = s > kSwitch && !held ? free + 1 : 0;
            if (free >= kFree) { asked = false; failed = 0; return Helped; }
            if (s < kSoon || row < kRow) return Nothing;
            asked = false; used = true;                     // held as evenly as before, the same stretch goes on
            if (tries < kTries) { ++tries; return Act; }
            ++failed; return Failed;                        // not again in this stretch
        }
        if (used || row < kRow || failed >= kFailures || p.at <= acted + (series ? 1 << std::min(series - 1, 10) : 0)) return Nothing;     // a stretch that begins in a pause waits for its end
        used = true; tries = 1; return Act;
    }
    // What was to be done is done. ms: length of the pictures before it.
    void Acted(const Picture& p, float ms) { if (tries < 2) series = p.at - acted < kCalm ? series + 1 : 1; asked = true; acted = p.at; stuck = ms; free = row = 0; }
    // The player left the game before it was clear whether it helped: that says nothing, neither for nor against it.
    void Forget(const Picture& p) { asked = false; acted = p.at; series = free = row = 0; }
};
}
namespace ub {
void PicturePace(double limit, double late, double before, double fence);   // seconds; right before the engine's clock moves on
}
