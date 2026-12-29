// Offline test: the watcher tells about a pace that is stuck, and only about that.
#include "../src/rate/pace.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <utility>
using namespace pace;
static int fails, events, noticed, lasts; static double length, usual, neighbours; static int pictures;
struct Scene {
    Watcher w; double t = 100; bool vsync = false;
    void Run(int n, float ms, std::initializer_list<std::pair<int, float>> parts, float late = 0, float limit = 0) {
        for (int i = 0; i < n; ++i) {
            Picture p{}; t += ms / 1000; p.at = t; p.ms = ms; p.late = late; p.limit = limit; for (auto [k, v] : parts) p.part[k] = v;
            if (const int what = w.Next(p, vsync); what != Watcher::Ended) { noticed += what == Watcher::Noticed; lasts += what == Watcher::Lasts; } else { ++events; length = w.last - w.from; pictures = w.count; usual = w.usual; neighbours = w.Neighbours(); }
        }
    }
    void Fast(int n) { Run(n, 2, { {Present, .4f}, {Card, 1.3f} }, 0, .5f); }
};
static void Check(const char* what, int wanted, double seconds = 0) {
    const bool ok = events == wanted && (!wanted || std::abs(length - seconds) < .05 * seconds + .02); fails += !ok;
    printf("%-4s %-58s %d told, %.2f s, %d pictures, usual %.2f ms\n", ok ? "ok" : "FAIL", what, events, length, pictures, usual); events = 0; length = 0; pictures = 0;
}
int main() {
    { Scene s; s.Fast(2000); Check("free pace", 0); }
    { Scene s; s.Fast(500); s.Run(3227, 10.16f, { {Present, 9.8f}, {Card, 1.5f} }); s.Fast(50); Check("33 s recording", 1, 32.8); }
    { Scene s; s.Run(1000, 10.1f, { {Present, 9.7f} }); s.Fast(50); Check("stuck from the first picture", 1, 10.1); }
    { Scene s; s.Fast(500); for (int i = 0; i < 40; ++i) { s.Run(9, 10, { {Present, 9.6f} }); s.Run(i > 3 ? 1 : 0, 2, {}); } s.Fast(50); Check("one short picture in ten", 1, 3.7); }
    { Scene s; s.Fast(500); for (int i = 0; i < 100; ++i) { s.Run(1, 60, {}); s.Run(5, 10.4f, { {Present, 10} }); s.Fast(200); } Check("five pictures after a break", 0); }
    { Scene s; s.Run(2000, 12, { {Present, .4f}, {Card, 11.5f}, {Latency, 9} }); s.Fast(50); Check("the card is busy", 0); }
    { Scene s; s.Run(2000, 16.67f, { {Present, .4f} }, 0, 14); s.Fast(50); Check("a limit of 60", 0); }
    // Both as measured in the game (8x MSAA with every sample shaded; the screen keeps the images after the focus came back).
    { Scene s; s.Fast(500); s.Run(2000, 6.77f, { {Present, .45f}, {Input, 6.39f}, {Latency, .47f}, {Acquire, .07f}, {Card, 6.75f} }); s.Fast(50); Check("the card is busy, Anti-Lag waits for it", 0); }
    { Scene s; s.Fast(500); s.Run(2000, 6.76f, { {Present, .44f}, {Latency, 3.9f}, {Card, 6.66f} }); s.Fast(50); Check("the card is busy, no Anti-Lag", 0); }
    { Scene s; s.Fast(500); s.Run(161, 10.11f, { {Present, .47f}, {Input, .07f}, {Acquire, 9.49f}, {Card, 10.06f} }); s.Fast(50); Check("the screen keeps the images, the card waits", 1, 1.63); }
    // The game is ended in the middle of it: noticed after 0.25 s, told after 2 s, each once.
    noticed = lasts = 0; { Scene s; s.Fast(500); s.Run(1100, 10.1f, { {Present, 9.7f}, {Card, 1.5f} }); if (noticed != 1 || lasts != 1 || events) { ++fails; puts("FAIL no word before the end"); } else puts("ok   told before the end"); }
    noticed = lasts = 0; { Scene s; s.Fast(500); s.Run(10, 10, { {Present, 9.7f} }); s.Fast(500); if (noticed || lasts || events) { ++fails; puts("FAIL ten pictures are worth a line"); } }
    { Scene s; s.vsync = true; s.Run(2000, 16.67f, { {Present, .4f}, {Release, 14} }); s.vsync = false; s.Fast(50); Check("vertical sync at 60 Hz", 0); }
    { Scene s; s.Fast(500); s.Run(200, 10, { {Acquire, 9} }); s.Fast(50); Check("no free image although nothing is synchronised", 1, 2); }
    { Scene s; s.Fast(500); s.Run(60, 12, { {Present, .4f} }, 11); s.Fast(50); Check("our own wait before the input", 1, .72); }
    { Scene s; s.Fast(500); s.Run(60, 12, { {Input, 11} }); s.Fast(50); Check("inside Anti-Lag", 1, .72); }
    { Scene s; s.Fast(100); for (int i = 0; i < 3; ++i) { s.Run(100, 10, { {Present, 9} }); s.Fast(500); } Check("three times", 3, 1); }
    // The same 10.17 ms, once hanging on a clock that every picture reaches a little early or late, once with a wait that starts anew each time.
    for (int clock = 0; clock < 2; ++clock) {
        Scene s; s.Fast(300); srand(7); double noise = 0, sum = 0;
        for (int i = 0; i < 3000; ++i) { const double now = rand() / (double)RAND_MAX * .4, ms = 10.17 + now - (clock ? noise : .2); noise = now; sum += ms; s.Run(1, (float)ms, { {Present, 9.f} }); }
        s.Fast(50); const bool ok = events == 1 && (clock ? neighbours < -.4 && neighbours > -.6 : std::abs(neighbours) < .1); fails += !ok; events = 0;
        printf("%-4s %s: neighbours %.2f\n", ok ? "ok" : "FAIL", clock ? "hanging on a clock" : "waiting anew", neighbours);
    }
    // The way out: when is it asked for, and when not. Each step is a number of pictures of one length.
    struct Step { int n; float ms, acquire, change; }; struct Case { const char* what; std::initializer_list<Step> steps; double usual, refresh; int works; int acts, helped, failed; float after = 2; };          // works: with which try, 0 = never; after: ms per picture once it is free
    const float A = 9.5f; const Case cases[] = {
        { "stuck after the focus came back, the way out works", { { 500, 2, .02f }, { 3, 41, 38 }, { 1000, 10.2f, A }, { 500, 2, .02f } }, 2, 2, true, 1, 1, 0 },
        { "stuck from the first picture", { { 1000, 10.1f, A }, { 500, 2, .02f } }, 0, 2, true, 1, 1, 0 },
        { "the way out never works: five times per stretch", { { 500, 2, .02f }, { 3000, 10.2f, A } }, 2, 2, false, 5, 0, 1 },
        { "it works with the third try", { { 500, 2, .02f }, { 3000, 10.2f, A } }, 2, 2, 3, 3, 1, 0 },
        { "it works with the fifth try, twice", { { 500, 2, .02f }, { 1000, 10.2f, A }, { 9000, 2, .02f }, { 1000, 10.2f, A } }, 2, 2, 5, 10, 2, 0 },
        { "the stretch ends by itself after the second try", { { 500, 2, .02f }, { 50, 10.2f, A }, { 500, 2, .02f } }, 2, 2, false, 2, 1, 0 },
        { "never works: three stretches, then no more", { { 500, 2, .02f }, { 700, 10.2f, A }, { 5, 50, .1f }, { 700, 10.2f, A }, { 5, 50, .1f }, { 700, 10.2f, A }, { 5, 50, .1f }, { 700, 10.2f, A }, { 5, 50, .1f }, { 700, 10.2f, A } }, 2, 2, false, 15, 0, 3 },
        { "six stretches of 0.8 s: five tries, 1 s, five, 2 s", { { 500, 2, .02f }, { 80, 10.2f, A }, { 5, 50, .1f }, { 80, 10.2f, A }, { 5, 50, .1f }, { 80, 10.2f, A }, { 5, 50, .1f }, { 80, 10.2f, A }, { 5, 50, .1f }, { 80, 10.2f, A }, { 5, 50, .1f }, { 80, 10.2f, A } }, 2, 2, false, 11, 0, 2 },
        { "helped, and two more begin in the pauses: later", { { 500, 2, .02f }, { 300, 10.2f, A }, { 5, 50, .1f }, { 300, 10.2f, A }, { 5, 50, .1f }, { 300, 10.2f, A } }, 2, 2, true, 3, 3, 0 },
        { "free again at a limit of 144, four times", { { 500, 6.94f, .02f }, { 2000, 10.2f, A }, { 5, 50, .1f }, { 2000, 10.2f, A }, { 5, 50, .1f }, { 2000, 10.2f, A }, { 5, 50, .1f }, { 2000, 10.2f, A } }, 6.94, 2, 1, 4, 4, 0, 6.94f },
        { "free again at 100 a second, stuck at 98", { { 500, 10, .02f }, { 2000, 10.2f, A }, { 5, 50, .1f }, { 2000, 10.2f, A }, { 5, 50, .1f }, { 2000, 10.2f, A }, { 5, 50, .1f }, { 2000, 10.2f, A } }, 10, 2, 1, 4, 4, 0, 10 },
        { "a screen of 48 to 144 Hz, limit of 60, four times", { { 500, 16.67f, .02f }, { 900, 20.83f, 20 }, { 5, 50, .1f }, { 900, 20.83f, 20 }, { 5, 50, .1f }, { 900, 20.83f, 20 }, { 5, 50, .1f }, { 900, 20.83f, 20 } }, 16.67, 6.94, 1, 4, 4, 0, 16.67f },
        { "a level loads right after the try", { { 500, 2, .02f }, { 20, 10.2f, A }, { 4, 900, .1f }, { 500, 2, .02f } }, 2, 2, 0, 1, 1, 0 },
        { "the screen gets faster by itself, half a ms each time", { { 500, 2, .02f }, { 16, 10, 9.6f, -.5f }, { 500, 2, .02f } }, 2, 2, true, 0, 0, 0 },
        { "the same from 25 ms on", { { 500, 2, .02f }, { 46, 25, 24.6f, -.5f }, { 500, 2, .02f } }, 2, 2, true, 0, 0, 0 },
        { "vertical sync of 60 Hz that somebody else forces", { { 3000, 16.67f, 14 } }, 16.6, 16.67, false, 0, 0, 0 },
        { "Steam holds up the call that shows a picture", { { 500, 2, .02f }, { 500, 10.4f, .02f } }, 2, 2, true, 0, 0, 0 },
        { "a slow card", { { 500, 2, .02f }, { 3000, 6.8f, .07f } }, 2, 2, true, 0, 0, 0 },
        { "six held pictures after a break", { { 500, 2, .02f }, { 6, 10, A }, { 500, 2, .02f } }, 2, 2, true, 0, 0, 0 },
    };
    for (const Case& c : cases) {
        Kept k; double t = 100; int acts = 0, helped = 0, failed = 0, tried = 0; bool freed = false;
        for (const Step& s : c.steps) for (int i = 0; i < s.n; ++i) {
            if (!i) { freed = false; tried = 0; }
            Picture p{}; p.ms = s.ms + i * s.change; p.part[Acquire] = s.acquire + i * s.change; if (freed && s.acquire > 5) { p.ms = c.after; p.part[Acquire] = .02f; }
            t += p.ms / 1000; p.at = t; const int what = k.Next(p);
            if (what == Kept::Act && Kept::TooSlow(p.ms, c.usual, c.refresh)) { k.Acted(p, p.ms); ++acts; freed = ++tried == c.works; }
            helped += what == Kept::Helped; failed += what == Kept::Failed;
        }
        const bool ok = acts == c.acts && helped == c.helped && failed == c.failed; fails += !ok;
        printf("%-4s way out: %-55s asked %d, helped %d, failed %d\n", ok ? "ok" : "FAIL", c.what, acts, helped, failed);
    }
    {   // the player leaves the game each time after two tries, before it is clear whether it helped: no failure is counted, and the next stretch is dealt with at once
        Kept k; double t = 100; int acts = 0, failed = 0, longest = 0;
        for (int turn = 0; turn < 5; ++turn) for (int i = 0; i < 60; ++i) {
            Picture p{}; p.ms = i < 5 ? 50 : 10.2f; p.part[Acquire] = i < 5 ? .1f : A; t += p.ms / 1000; p.at = t;
            if (i == 59) { k.Forget(p); continue; }
            const int what = k.Next(p); failed += what == Kept::Failed; if (what == Kept::Act) { k.Acted(p, p.ms); ++acts; if (k.tries == 1) longest = std::max(longest, i - 4); }
        }
        const bool ok = acts == 10 && !failed && longest == Kept::kRow; fails += !ok;
        printf("%-4s way out: %-55s asked %d, failed %d, after %d pictures at the latest\n", ok ? "ok" : "FAIL", "the player leaves the game each time", acts, failed, longest);
    }
    return fails;
}
