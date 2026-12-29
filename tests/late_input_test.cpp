// Offline test: the later reading of input must make pictures fresher without costing frames. Two stages, like the game: the game thread may be
// one frame ahead of the render thread, no more. Work times vary from frame to frame.
#include "../src/rate/late_input.h"
#include <cstdio>
#include <cstdlib>
struct Result { double age, fps; };
static double Vary(double v, double by) { return v * (1 + by * (2.0 * rand() / RAND_MAX - 1)); }
static Result Run(double game, double render, double vary, bool late, double hitch) {
    LateInput l; double t = 0, done = 0, idle = 0, dt = render, last = 0, age = 0; int n = 20000; srand(1);
    for (int i = 0; i < n; ++i) {
        double start = t + (late ? l.Next(idle, dt) : 0); if (i) dt = start - last; last = start;
        double sent = start + Vary(game, vary), before = done, r = Vary(render, vary); if (hitch && i % 500 == 0) r += hitch;
        done = (sent > done ? sent : done) + r; t = sent > before ? sent : before; idle = t - sent; age += done - start;
    }
    return { age / n, n / t };
}
// One long frame on both threads at 500 frames per second, as in the game: how much longer do the frames after it take, all together?
static double After(double limit, double hitch, bool render) {
    LateInput l; const double game = .5e-3, draw = 1.2e-3; double t = 0, done = 0, idle = 0, dt = 0, last = 0, next = 0, extra = 0;
    for (int i = 0; i < 3000; ++i) {
        if (limit) { next = std::max(next + 1 / limit, t); t = next; }
        const double start = t + l.Next(idle, dt); if (i) dt = start - last; last = start;
        const bool now = i == 1000; const double sent = start + game + (now ? hitch : 0), before = done;
        done = std::max(sent, done) + draw + (render && i == 1000 ? hitch : 0); t = std::max(sent, before); idle = t - sent;
        if (i > 1002) extra += std::max(0.0, dt - 1.2 * (limit ? 1 / limit : draw));
    }
    return extra;
}
int main() {
    int fails = 0; srand(1);
    struct { double game, render, vary, hitch; } cases[] = { {1.0e-3, 1.55e-3, .1, 0}, {1.0e-3, 1.55e-3, .3, 0}, {1.0e-3, 1.55e-3, .1, 8e-3}, {.4e-3, 1e-3, .2, 0}, {.2e-3, .33e-3, .2, 0},
                                                       {1e-3, 6.9e-3, .1, 0}, {1e-3, 16.6e-3, .02, 0}, {2e-3, 33e-3, .02, 0}, {1.55e-3, 1.0e-3, .1, 0}, {1.3e-3, 1.35e-3, .2, 0} };
    for (auto& c : cases) {
        Result a = Run(c.game, c.render, c.vary, false, c.hitch), b = Run(c.game, c.render, c.vary, true, c.hitch);
        // Never older, 1 % fewer frames at most, 7 % when single frames vary by 30 %. With steady frames at least half of the time the game used to stand still is won.
        bool ok = b.age < a.age * 1.002 && b.fps > a.fps * (c.vary > .1 ? 0.93 : 0.99) && (c.vary > .1 || c.render < c.game * 1.2 || b.age < a.age - (c.render - c.game) * 0.5); fails += !ok;
        printf("%-4s game %.2f ms, render %.2f ms, varies %2.0f %%: age of the input %6.2f -> %6.2f ms, %6.1f -> %6.1f FPS\n", ok ? "ok" : "FAIL", c.game * 1e3, c.render * 1e3, c.vary * 100, a.age * 1e3, b.age * 1e3, a.fps, b.fps);
    }
    for (double limit : { 0.0, 144.0, 500.0 }) for (double hitch : { .02, .045, .08 }) for (bool render : { false, true }) {
        const double extra = After(limit, hitch, render); const bool ok = extra < .012; fails += !ok;
        printf("%-4s limit %3.0f, one frame of %.0f ms %s: the frames after it take %.1f ms longer in all\n", ok ? "ok" : "FAIL", limit, hitch * 1e3, render ? "on both threads" : "in the game   ", extra * 1e3);
    }
    return fails;
}
