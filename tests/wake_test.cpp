// Offline geometry, shared limits and search cost. No engine or PhysX dependencies.
#include "../src/phys/wake.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if (!(x)) { std::printf("FAIL %d %s\n", __LINE__, #x); std::exit(1); } } while (0)
using namespace wake;
static bool All(int) { return true; }
static void Point(Positions& p, float x, float y, float z) { float v[] = {x, y, z}; p.Push(v); }

static void Geometry(int hz) {
    const float dt = 1.0f / hz, at[] = { 20, 40, 60 }, v[] = { 240, 320, 0 }, zero[3]{};
    Sweep s;
    CHECK(!s.Make(at, zero, 30, dt));
    CHECK(!s.Make(at, v, 30, 0));
    CHECK(s.Make(at, v, 30, dt));
    float reach = 2 * dt * std::hypot(v[0], v[1]);
    CHECK(std::fabs(std::hypot(s.delta[0], s.delta[1]) - reach) < .0001f);
    Positions p;
    Point(p, at[0] + s.delta[0]/2, at[1] + s.delta[1]/2, 63); // middle, 3 above
    Point(p, 17, 36, 60);                                     // behind the start, distance 5
    Point(p, at[0] + s.delta[0] + 6, at[1] + s.delta[1] + 8, 60);
    Point(p, 20, 40, 60 + s.radius + .1f);                   // above the path
    for (float edge : { -.1f, .1f }) {
        float distance = reach + s.radius + edge;
        Point(p, 20 + .6f * distance, 40 + .8f * distance, 60);
    }
    Nearest q(kBatch);
    q.Search(s, 2, p, All);
    CHECK(q.count == 4);
    for (int i = 0; i < 4; ++i) {
        float expected[] = { 3, 5, 10, s.radius - .1f };
        CHECK(std::fabs(std::sqrt(q.hits[i].distanceSq) - expected[i]) < .0001f);
    }
    CHECK(q.hits[3].index == 4);
    q.Search(s, 2, p, All); CHECK(q.count == 4);               // overlapping pawns
    q.Search(s, 3, p, [](int i) { return i != 0; });          // identical indices in another set, first one fading
    CHECK(q.count == 7 && q.hits[0].set == 2);
    p.Erase(0); p.Erase(1);                                    // move the last point across a block boundary
    Nearest after(2); after.Search(s, 2, p, All);
    CHECK(after.count == 2 && after.hits[0].index == 2 && after.hits[1].index == 1);
    float high[] = {20, 40, 100}, down[] = {0, 0, -300};
    CHECK(s.Make(high, down, 12, dt));
    float floor[] = {20, 40, 100 - 600*dt - s.radius + .1f};
    CHECK(s.Near(floor, floor));
    floor[2] -= .2f; CHECK(!s.Near(floor, floor));

    Budget b;
    CHECK(b.Allow(dt, kActive) == 0 && b.Allow(dt, kActive - 1) == 1);
    CHECK(b.Allow(0, 0) == 0 && b.Allow(dt, 0) == kBatch);
    b.credit = 0;
    int total = 0;
    for (int i = 0; i < hz; ++i) {
        int n = b.Allow(dt, 0); CHECK(n <= kBatch); b.credit -= n; total += n;
    }
    CHECK(total >= 255 && total <= 256);
}

static void Limits() {
    for (unsigned c : {0u, 2u, 5u, 12u}) CHECK(SolidContact(c, 0));            // the fluid accepts these
    CHECK(SolidContact(6, 1 << 6) && SolidContact(3, 1 << 6));                 // big glass chunks and vehicles accept the fluid
    CHECK(!SolidContact(6, 1 << 5) && !SolidContact(3, 0));
    Positions p;
    for (int i = 31; i >= 0; --i) Point(p, 0, (float)i, 0);
    float at[3]{}, v[] = { 100, 0, 0 };
    Sweep s; CHECK(s.Make(at, v, 30, .01f));
    Nearest q(100);
    q.Search(s, 0, p, All);
    CHECK(q.count == kBatch);
    for (int j = 0; j < kBatch; ++j) CHECK(q.hits[j].index == 31-j && q.hits[j].distanceSq == j*j);
    at[1] = 6; CHECK(s.Make(at, v, 30, .01f));
    q.Search(s, 0, p, All);
    for (int j = 1; j < kBatch; ++j) {
        CHECK(q.hits[j].distanceSq >= q.hits[j-1].distanceSq);
        for (int i = 0; i < j; ++i) CHECK(q.hits[i].index != q.hits[j].index);
    }
    CHECK(q.hits[1].distanceSq == 0);
    Nearest none(0); none.Search(s, 1, p, All); CHECK(none.count == 0);
}

// Compare all ranks to scalar point-to-segment distance, including negative directions and an incomplete block.
static void Compare() {
    Positions p;
    for (int j = 0; j < 517; ++j) Point(p, float(j%23)-11, float(j/23)-11, std::sin(float(j)));
    for (int i = 0; i < 40; ++i) {
        float at[] = { 4.1f, 3.3f, .1f }, v[] = { 300*std::cos(float(i)), 200*std::sin(float(i)), float(i)-20 };
        Sweep s; CHECK(s.Make(at, v, 2, .03f));
        Nearest q(kBatch); q.Search(s, 3, p, All);
        std::vector<float> distances;
        for (int j = 0; j < p.count; ++j) {
            float d[] = {float(j%23)-11-at[0], float(j/23)-11-at[1], std::sin(float(j))-at[2]};
            float t = std::clamp((d[0]*v[0]+d[1]*v[1]+d[2]*v[2])/SpeedSq(v), 0.f, .06f);
            for (int k = 0; k < 3; ++k) d[k] -= t*v[k];
            distances.push_back(SpeedSq(d));
        }
        std::sort(distances.begin(), distances.end());
        CHECK(q.count == kBatch);
        for (int k = 0; k < q.count; ++k) CHECK(std::fabs(q.hits[k].distanceSq - distances[k]) < .0001f);
    }
}

static WindBox BoxAt(float x, float r = 1) { return {{x-r, -r, -r}, {x+r, r, r}, 1}; }
static void Zones() {
    Wind w{};
    int actors[Wind::capacity + 1]{};
    WindBox b = BoxAt(0); b.valid = 0;
    w.Remember(actors, b, 0);
    w.Remember(actors, BoxAt(0, -1), 0);
    b = BoxAt(0); b.hi[2] = NAN; w.Remember(actors, b, 0);
    CHECK(!w.count);
    for (int i = 0; i < Wind::capacity; ++i) w.Remember(actors+i, BoxAt(i*4.f), i*.001);
    unsigned first = w.stamp;
    w.Remember(actors, BoxAt(0), .04);
    w.Remember(actors+Wind::capacity, BoxAt(-4), .041);
    float origin[3]{}, old[] = {4,0,0};
    CHECK(w.count == Wind::capacity && w.At(origin) == 1 && !w.At(old) && w.stamp == first+1);
    w.Expire(.115); CHECK(w.count == 2);
    w.Expire(.13); CHECK(!w.count);

    Positions p;
    Point(p,-1,-1,-1); Point(p,1,1,1); Point(p,0,0,1.01f); Point(p,0,1.01f,0); Point(p,1.1f,0,0);
    float lo[] = {-1,-1,-1}, hi[] = {2,2,2};
    auto& tried = p.blocks[0].triedWind;
    unsigned checked = 0;
    auto search = [&](Nearest& q) {
        w.Search(7, lo, hi, p, checked, q, All);
    };
    Nearest none(kBatch); search(none); CHECK(!none.count);
    w.Remember(actors, BoxAt(0), .14);
    w.Remember(actors+1, BoxAt(0), .14);
    Nearest q(kBatch); search(q);
    CHECK(q.count == 2 && q.hits[0].index == 0 && q.hits[1].index == 1); // inclusive edges, no overlap duplicates
    Nearest body(2); body.Offer({7,0,3}); search(body); body.Offer({8,0,4});
    CHECK(body.count == 2 && body.hits[0].distanceSq == 3 && body.hits[1].set == 8);
    Nearest retry(1); search(retry); CHECK(retry.count == 1); // an offer alone must never mark a piece tried
    tried[0] = tried[1] = w.At(origin);
    Nearest steady(kBatch); search(steady); CHECK(!steady.count && checked == w.revision);
    w.Remember(actors+1, BoxAt(.2f), .15); search(steady);
    CHECK(steady.count == 1 && steady.hits[0].index == 4); // moved edge, no retrial inside
    w.Remember(actors+1, BoxAt(50), .16);
    Nearest away(kBatch); search(away); CHECK(!away.count && w.count == 2);
    w.Remember(actors+1, BoxAt(0), .17); search(away); CHECK(away.count == 2);
    tried[0] = tried[1] = w.At(origin);
    w.Expire(.24); CHECK(w.count == 1);
    w.Remember(actors+1, BoxAt(0), .26); // pulse after a gap, even without an intervening search
    Nearest pulse(kBatch); search(pulse); CHECK(pulse.count == 2);
    for (int i = 0; i < 4; ++i) w.Remember(actors+1, BoxAt(10.f*(i+1)), .27 + .01*i);
    CHECK(w.count == 1 && w.stamp > tried[0]+1 && !w.At(origin)); // cumulative travel
}

// A steady field over an immovable pile. Model successful submissions and swap-removals,
// then return each shard two seconds later with the newest stamp at its resting point.
static void Pile(int hz) {
    Wind w{};
    Positions p;
    std::vector<int> lying;
    struct Active { int id; double until; };
    std::vector<Active> active;
    bool seen[2000]{};
    for (int i = 0; i < 2000; ++i) { Point(p,0,0,0); lying.push_back(i); }
    Budget budget;
    unsigned checked = 0;
    float at[3]{};
    int made = 0, peak = 0;
    for (int frame = 0; frame < 26*hz; ++frame) {
        double t = double(frame)/hz;
        w.Expire(t); w.Remember(&w, BoxAt(0), t);
        CHECK(w.count == 1 && w.stamp == 1);
        while (!active.empty() && active.front().until <= t) {
            lying.push_back(active.front().id); p.Push(at, w.At(at)); active.erase(active.begin());
        }
        Nearest q(budget.Allow(1.f/hz, (int)active.size()));
        w.Search(1, at, at, p, checked, q, All);
        CHECK(q.count <= kBatch);
        for (int j = q.count; j-- > 0; ) {
            int i = q.hits[j].index, id = lying[i];
            CHECK(!seen[id]); seen[id] = true;
            active.push_back({id,t+2});
            lying[i] = lying.back(); lying.pop_back(); p.Erase(i);
        }
        budget.credit -= q.count; made += q.count;
        peak = std::max(peak, (int)active.size());
        CHECK(peak <= kActive && made <= kBatch + 256*t + .01);
    }
    CHECK(made == 2000 && active.empty() && peak == kActive && p.count == 2000 && checked == w.revision);
}

static void BenchWind(const char* name, float offset, float radius, bool tried, bool cached = false) {
    Wind w{};
    Positions p;
    int actors[10]{};
    for (int i = 0; i < 10; ++i) w.Remember(actors+i, BoxAt(offset + (i-5)*10, radius), 0);
    for (int j = 0; j < 8000; ++j) {
        int i = j*1931 % 8000;
        float at[] = {(i%100 - 50)*12.f, (i/100 - 40)*12.f, 0};
        p.Push(at, tried ? w.At(at) : 0);
    }
    const float lo[] = {-600,-480,-20}, hi[] = {600,480,20};
    unsigned checksum = 0;
    double samples[9];
    for (double& sample : samples) {
        auto start = std::chrono::steady_clock::now();
        for (int k = 0; k < 120; ++k) {
            unsigned checked = cached ? w.revision : 0;
            Nearest q(kBatch);
            w.Search(0, lo, hi, p, checked, q, All);
            CHECK(q.count == (offset || tried ? 0 : kBatch));
            checksum += checked;
            for (int i = 0; i < q.count; ++i) checksum += q.hits[i].index;
        }
        sample = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count()/120;
    }
    std::sort(samples, samples+9);
    std::printf("8000 pieces x 10 wind zones, %s, median %.3f us/search, worst batch %.3f us/search, check %u\n",
                name, samples[4], samples[8], checksum);
}

static void Bench(const char* name, float spacing, float offset, int stride = 1) {
    Positions p;
    for (int j = 0; j < 8000; ++j) {
        int i = j*stride % 8000;
        Point(p, (i%100 - 50)*spacing, (i/100 - 40)*spacing, 0);
    }
    float lo[] = { -50*spacing, -40*spacing, -20 }, hi[] = { 50*spacing, 40*spacing, 20 };
    unsigned checksum = 0;
    double samples[9];
    for (double& sample : samples) {
        auto start = std::chrono::steady_clock::now();
        for (int k = 0; k < 120; ++k) {
            Nearest q(kBatch);
            for (int i = 0; i < 10; ++i) {
                float at[] = { offset + .03f*k, (i-5)*spacing*6, 2 }, v[] = { 220, 30, 0 };
                Sweep s;
                if (s.Make(at, v, 30, 1.f/62) && s.Near(lo, hi)) q.Search(s, 0, p, All);
            }
            CHECK(q.count == (offset ? 0 : kBatch));
            for (int j = 0; j < q.count; ++j) checksum += q.hits[j].index;
        }
        sample = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count()/120;
    }
    std::sort(samples, samples + 9);
    std::printf("8000 pieces x 10 pawns, %s, median %.3f us/search, worst batch %.3f us/search, check %u\n", name, samples[4], samples[8], checksum);
}
int main() {
    for (int hz : {31, 62, 144, 500, 1000}) Geometry(hz);
    Limits(); Compare(); Zones();
    for (int hz : {30, 62, 144, 1000}) Pile(hz);
    BenchWind("outside", 2000, 50, false);
    BenchWind("spread", 0, 50, false);
    BenchWind("all tried", 0, 50, true);
    BenchWind("all tried, full overlap", 0, 800, true);
    BenchWind("unchanged after scan", 0, 800, true, true);
    Bench("outside box", 12, 2000);
    Bench("spread", 12, 0);
    Bench("interleaved", 12, 0, 1931);
    Bench("dense pile", .25f, 0, 1931);
    std::puts("wake checks passed");
}
