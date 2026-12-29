#pragma once
#include <algorithm>
#include <cfloat>
#include <climits>
#include <cmath>
#include <cstddef>
#include <vector>
#include <emmintrin.h>

namespace wake {
// A brief burst when first entering a pile, then a time budget shared by all bodies and sets.
constexpr int kBatch = 16, kActive = 192;
constexpr float kMovingSq = 10 * 10;                         // ignore idle drift below 0.2 m/s
inline float SpeedSq(const float* v) { return v[0]*v[0] + v[1]*v[1] + v[2]*v[2]; }
inline bool SolidContact(unsigned channel, unsigned accepts) {
    // PhysX lets two shapes touch when one of them accepts the other. The fluid is on channel 6 and accepts 0, 2, 5 and 12 (0xE86C9A).
    return channel == 0 || channel == 2 || channel == 5 || channel == 12 || (accepts & (1 << 6));
}
struct Budget {
    float credit = kBatch;
    int Allow(float dt, int active) {
        if (!(dt > 0)) return 0;
        credit = std::min(float(kBatch), credit + dt * 256);
        return std::clamp(kActive - active, 0, int(credit));
    }
};

struct Sweep {
    float start[3], delta[3], radius, invLengthSq;
    // Unreal units. Reach through the next step and allow one more for sampling and submission.
    bool Make(const float* at, const float* speed, float bodyRadius, float dt) {
        float v2 = SpeedSq(speed);
        if (!(v2 > kMovingSq && dt > 0 && bodyRadius > 0)) return false;
        radius = bodyRadius + 6;                                      // clearance for contact
        for (int k = 0; k < 3; ++k) { start[k] = at[k]; delta[k] = speed[k] * (2 * dt); }
        invLengthSq = 1 / (v2 * (2 * dt) * (2 * dt));
        return true;
    }
    bool Near(const float* lo, const float* hi) const {
        for (int k = 0; k < 3; ++k) {
            float end = start[k] + delta[k];
            if (std::max(start[k], end) + radius < lo[k] || std::min(start[k], end) - radius > hi[k]) return false;
        }
        return true;
    }
};

// Four adjacent positions in each block. No transforms or lifetimes in the search loop.
struct Four { float x[4], y[4], z[4]; unsigned triedWind[4]; };
struct Positions {
    std::vector<Four> blocks;
    int count = 0;
    void Push(const float* p, unsigned triedWind = 0) {
        int k = count % 4;
        if (!k) blocks.emplace_back();
        ++count;
        Four& b = blocks.back();
        b.x[k] = p[0]; b.y[k] = p[1]; b.z[k] = p[2];
        b.triedWind[k] = triedWind;
    }
    void Erase(int i) {
        int k = --count % 4;
        Four& b = blocks[i/4]; const Four& last = blocks.back();
        b.x[i%4] = last.x[k]; b.y[i%4] = last.y[k]; b.z[i%4] = last.z[k];
        b.triedWind[i%4] = last.triedWind[k];
        if (!k) blocks.pop_back();
    }
};

struct Hit { int set, index; float distanceSq; };
struct Nearest {
    Hit hits[kBatch];
    int count = 0, limit;
    explicit Nearest(int n) : limit(std::clamp(n, 0, kBatch)) {}

    void Offer(Hit h) {
        int i = 0;
        while (i < count && (hits[i].set != h.set || hits[i].index != h.index)) ++i;
        if (i < count && hits[i].distanceSq <= h.distanceSq) return;
        if (i == limit) {
            if (!i || hits[i-1].distanceSq <= h.distanceSq) return;
            --i;
        } else if (i == count) ++count;
        while (i && hits[i-1].distanceSq > h.distanceSq) { hits[i] = hits[i-1]; --i; }
        hits[i] = h;
    }

    template<class Eligible>
    void Search(const Sweep& s, int set, const Positions& pos, Eligible eligible) {
        if (!limit) return;
        const __m128 dx = _mm_set1_ps(s.delta[0]), dy = _mm_set1_ps(s.delta[1]), dz = _mm_set1_ps(s.delta[2]);
        const __m128 inv = _mm_set1_ps(s.invLengthSq);
        const float radiusSq = s.radius * s.radius;
        auto cutoff = [&] { return _mm_set1_ps(count < limit ? radiusSq : std::min(radiusSq, hits[limit-1].distanceSq)); };
        __m128 bound = cutoff();
        const __m128 low = _mm_min_ps(dy, _mm_setzero_ps()), high = _mm_max_ps(dy, _mm_setzero_ps());
        for (int i = 0; i < pos.count; i += 4) {
            const Four& b = pos.blocks[i/4];
            __m128 y = _mm_sub_ps(_mm_loadu_ps(b.y), _mm_set1_ps(s.start[1]));
            // Distance on just one axis can rule out all four, especially once the queue fills.
            __m128 gap = _mm_max_ps(_mm_setzero_ps(), _mm_max_ps(_mm_sub_ps(y, high), _mm_sub_ps(low, y)));
            if (!_mm_movemask_ps(_mm_cmplt_ps(_mm_mul_ps(gap, gap), bound))) continue;
            __m128 x = _mm_sub_ps(_mm_loadu_ps(b.x), _mm_set1_ps(s.start[0]));
            __m128 z = _mm_sub_ps(_mm_loadu_ps(b.z), _mm_set1_ps(s.start[2]));
            __m128 dot = _mm_add_ps(_mm_add_ps(_mm_mul_ps(x, dx), _mm_mul_ps(y, dy)), _mm_mul_ps(z, dz));
            __m128 t = _mm_min_ps(_mm_set1_ps(1), _mm_max_ps(_mm_setzero_ps(), _mm_mul_ps(dot, inv)));
            x = _mm_sub_ps(x, _mm_mul_ps(t, dx));
            y = _mm_sub_ps(y, _mm_mul_ps(t, dy));
            z = _mm_sub_ps(z, _mm_mul_ps(t, dz));
            __m128 d = _mm_add_ps(_mm_add_ps(_mm_mul_ps(x, x), _mm_mul_ps(y, y)), _mm_mul_ps(z, z));
            int mask = _mm_movemask_ps(_mm_cmplt_ps(d, bound));
            if (!mask) continue;
            float dist[4]; _mm_storeu_ps(dist, d);
            for (int k = 0; k < 4 && i+k < pos.count; ++k)
                if ((mask & (1 << k)) && eligible(i+k)) Offer({ set, i+k, dist[k] });
            bound = cutoff();
        }
    }
};

// UE3 FBox, in the same Unreal units as Positions. The actor owns the force and box only for the call.
struct WindBox {
    float lo[3], hi[3];
    unsigned char valid;

    bool Meets(const float* low, const float* high) const {
        for (int k = 0; k < 3; ++k) if (hi[k] < low[k] || lo[k] > high[k]) return false;
        return true;
    }
    bool Moved(const WindBox& from, float tolerance) const {
        for (int k = 0; k < 3; ++k)
            if (std::fabs(lo[k] - from.lo[k]) > tolerance || std::fabs(hi[k] - from.hi[k]) > tolerance) return true;
        return false;
    }
};
static_assert(offsetof(WindBox, valid) == 24);
constexpr float kWindRank = FLT_MAX; // even a body in a later set displaces wind when the shared queue fills
struct Wind {
    static constexpr int capacity = 32;
    static constexpr double linger = .08;
    struct Zone {
        const void* actor;                  // identity only
        WindBox box, anchor;
        double last;
        unsigned stamp, changed;
    } zones[capacity];
    int count = 0;
    unsigned stamp = 0, revision = 0;

    void Expire(double now) {
        for (int i = count; i-- > 0; )
            if (now - zones[i].last > linger) zones[i] = zones[--count];
    }
    void Remember(const void* actor, const WindBox& box, double now) {
        if (!box.valid) return;
        for (int k = 0; k < 3; ++k)
            if (!(box.lo[k] <= box.hi[k] && box.lo[k] >= -FLT_MAX && box.hi[k] <= FLT_MAX)) return;
        int oldest = 0;
        for (int i = 0; i < count; ++i) {
            Zone& z = zones[i];
            if (z.actor == actor) {
                // Follow every edge exactly. Only substantial travel (since the last trial, not per frame)
                // gives an unmoved piece still inside the box another chance.
                if (now - z.last > linger || box.Moved(z.anchor, 32)) {
                    z.anchor = box; z.stamp = ++stamp; z.changed = ++revision;
                } else if (box.Moved(z.box, 0)) z.changed = ++revision;
                z.last = now; z.box = box;
                return;
            }
            if (z.last < zones[oldest].last) oldest = i;
        }
        zones[count < capacity ? count++ : oldest] = { actor, box, box, now, ++stamp, ++revision };
    }
    unsigned At(const float* p) const {
        unsigned newest = 0;
        for (int i = 0; i < count; ++i)
            if (zones[i].box.Meets(p, p)) newest = std::max(newest, zones[i].stamp);
        return newest;
    }

    // A set with no candidates stays finished until a box changes. Removals cannot make a new
    // candidate, and newly laid pieces have just tried every wind at their position.
    template<class Eligible>
    void Search(int set, const float* lo, const float* hi, const Positions& pos, unsigned& checked,
                Nearest& queue, Eligible eligible) const {
        if (!count || checked == revision || queue.count == queue.limit || !pos.count) return;
        bool found = false;
        for (int j = 0; j < count; ++j) {
            const auto& b = zones[j].box;
            if (zones[j].changed <= checked || !b.Meets(lo, hi)) continue;
            // Flip the sign bit for unsigned comparison on SSE2.
            const __m128i sign = _mm_set1_epi32(INT_MIN);
            const __m128i stampHere = _mm_xor_si128(_mm_set1_epi32((int)zones[j].stamp), sign);
            auto inside = [&](const float* v, int k) {
                __m128 a = _mm_loadu_ps(v);
                return _mm_and_ps(_mm_cmpge_ps(a, _mm_set1_ps(b.lo[k])), _mm_cmple_ps(a, _mm_set1_ps(b.hi[k])));
            };
            for (int i = 0; i < pos.count; i += 4) {
                const Four& p = pos.blocks[i/4];
                __m128i tried = _mm_loadu_si128((const __m128i*)p.triedWind);
                __m128 fresh = _mm_castsi128_ps(_mm_cmpgt_epi32(stampHere, _mm_xor_si128(tried, sign)));
                if (!_mm_movemask_ps(fresh)) continue;
                int mask = _mm_movemask_ps(_mm_and_ps(_mm_and_ps(fresh, inside(p.x, 0)), _mm_and_ps(inside(p.y, 1), inside(p.z, 2))));
                if (!mask) continue;
                for (int k = 0; k < 4 && i+k < pos.count; ++k) {
                    if (!(mask & (1 << k)) || !eligible(i+k)) continue;
                    found = true; // retry even if this submission is refused or displaced
                    queue.Offer({set, i+k, kWindRank});
                    if (queue.count == queue.limit) return;
                }
            }
        }
        if (!found) checked = revision;
    }
};
} // namespace wake
