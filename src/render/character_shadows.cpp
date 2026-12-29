// Better shadows of characters (docs/dev/CHARACTER_SHADOWS.md).
// The game gives every character a light of its own, a few steps away, whose shadow is over three body radii behind the character's middle and has the
// same edge everywhere. On a sunny roof next to nothing is left of it, beside deep baked shadows. Here a character that stands in the sun throws a
// parallel shadow along the sun, over its whole length and as dark as the game's own colour for it says; elsewhere the direction stays the game's.
// The edge is sharp at the feet and grows softer with the distance. The static world is asked by line checks, a few per picture, so that no shadow falls
// where the baked one of a wall lies already, nor through a floor.
#include "../core/script.h"
#include "effects.h"
#ifndef UNBOUND_OFFLINE_TEST
#include "shaders/character_shadow.h"
#endif                                                      // the test brings a g_sh_character_shadow of its own
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
using ub::At;
std::atomic<int> g_mode;                                    // 0 = the game's own. Bits: 1 direction, 2 edge, 4 not on faces turned away, 8 also Faith's own view of her body, 16 mask
constexpr int kAll = 1 | 2 | 16;                            // 4 waits for a picture: the depth it reads has 11 bits only
int Mode(int value) { return value ? kAll : 0; }
// lengths in units (1 unit = 1 cm)
float g_soft = 0.04f;                  // width of the soft edge per unit of distance from what throws the shadow
float g_wide = 16, g_bias = 2.5f, g_reach = 1100;
// The game leaves 31 to 77 % of the light in the shadow. A sunny roof is several times brighter than the screen can show, so that this is still white beside
// baked shade (about a tenth). The colour to this power: 0.31 0.35 0.40 becomes 0.08 0.10 0.13; 1 stays 1, so nothing turns negative.
float g_strength = 2.2f;

struct Vec {
    float x, y, z;
    Vec operator+(Vec b) const { return { x + b.x, y + b.y, z + b.z }; }
    Vec operator*(float k) const { return { x * k, y * k, z * k }; }
    Vec operator-() const { return { -x, -y, -z }; }
    float Dot(Vec b) const { return x * b.x + y * b.y + z * b.z; }
    Vec Cross(Vec b) const { return { y * b.z - z * b.y, z * b.x - x * b.z, x * b.y - y * b.x }; }
    bool Unit() { const float l = std::sqrt(Dot(*this)); if (!(l > 1e-4f)) return false; *this = *this * (1 / l); return true; }
};
// The light's own axes: away from the light, across, up. Both threads must get the same ones for the same direction.
struct Axes {
    Vec away, across, up;
    explicit Axes(Vec toLight) : away(-toLight) {
        across = std::fabs(away.z) < 0.98f ? Vec{ -away.y, away.x, 0 } : Vec{ 0, 1, 0 } + away * -away.y; across.Unit(); up = away.Cross(across);
    }
};

// ---- game thread: does the sun reach this character? The game asks that itself, some times per second, for every light and every moving character.
constexpr int kSlots = 64;
struct Seen { std::atomic<void*> env; void* owner; void* light; int index; float bright; unsigned asked; std::atomic<float> x, y, z; std::atomic<bool> sun; std::atomic<unsigned> drawn; };
Seen g_seen[kSlots];                                        // env and owner are only compared, never read through; the light is asked through, see Alive
void* g_directional; void* g_pawn;
// A light goes away with its part of the level, and its memory with the next search for unused objects. So the game's table of objects is asked first, and
// the light is read only if it is still in its place there. The flags: found to be unused, about to be deleted.
bool Alive(const Seen& s) {
    void** table = ub::Global<void**>(0x204A344); if (!s.light || !table || s.index < 0 || s.index >= ub::Global<int>(0x204A348) || table[s.index] != s.light) return false;
    return g_directional && ub::ClassOf(s.light) == g_directional && !(At<unsigned>(s.light, 0xC) & 0x20000002);
}
// -1 = not known. Two characters never share a place: they would take the sun from each other in turns, and the shadow would jump.
int Slot(const void* env) {
    const unsigned first = unsigned(uintptr_t(env) >> 4) * 2654435761u >> 26;
    for (unsigned i = 0; i < kSlots; ++i) if (g_seen[(first + i) % kSlots].env.load(std::memory_order_acquire) == env) return int((first + i) % kSlots);
    return -1;
}
int Place(const void* env, unsigned now) {                  // game thread: its own place, else an empty one, else the one not asked for the longest time
    int k = Slot(env); if (k >= 0) return k;
    const unsigned first = unsigned(uintptr_t(env) >> 4) * 2654435761u >> 26; k = int(first);
    for (unsigned i = 0; i < kSlots; ++i) { const int j = int((first + i) % kSlots); if (!g_seen[j].env) { k = j; break; } if (now - g_seen[j].asked > now - g_seen[k].asked) k = j; }
    g_seen[k].env = nullptr; g_seen[k].light = nullptr; g_seen[k].bright = 0; return k;
}
unsigned Milliseconds() { return unsigned(uint64_t(ub::Now() * 1000)); }
using VisibleFn = int(__fastcall*)(void**, void*, void*, const float*, float*);
VisibleFn oVisible;
int __fastcall Visible(void** env, void* edx, void* light, const float* at, float* part) {
    const int r = oVisible(env, edx, light, at, part);
    if (!g_directional || ub::ClassOf(light) != g_directional || (At<unsigned>(light, 0x10C) & 6) != 6) return r;      // casts shadows, also of the world: else it is a fill light (one in Escape's plaza is brighter than the sun) and the game asks no line check
    void* owner = *env ? At<void*>(*env, 0x4C) : nullptr; if (!owner || !ub::IsA(owner, g_pawn)) return r;
    const unsigned now = Milliseconds(); Seen& s = g_seen[Place(*env, now)]; const float bright = At<float>(light, 0x100);
    if (s.light && s.light != light && s.bright > bright && now - s.asked < 3000) return r;   // the brightest of several is the sun, as long as it is there
    s.owner = owner; s.light = light; s.index = At<int>(light, 0x4); s.bright = bright; s.asked = now;
    s.x = -At<float>(light, 0x68); s.y = -At<float>(light, 0x78); s.z = -At<float>(light, 0x88); s.sun = r && *part > 0.5f;
    s.env.store(*env, std::memory_order_release);
    return r;
}

// ---- what the static world lets through, for each character in the sun: a grid of columns along the light, fixed in the world, so that a walking
// character only needs the columns at its front edge. For each: does the sun come in, and how deep is the first surface behind the character?
constexpr int kSide = 16, kMasks = 8; constexpr float kCell = 24, kFront = 100;
struct Column { int x, y; bool known, lit; float hit, from; unsigned when; };
struct Picture { float origin; float deepest; int cx, cy; bool full; float lit[kSide][kSide], hit[kSide][kSide]; };         // hit: less the origin
struct Mask {
    void* env; Vec sun; unsigned used; Column c[kSide][kSide]; float deep; int cx, cy;                              // game thread
    SRWLOCK lock; std::atomic<void*> ready; std::atomic<unsigned> version; Picture p;                              // both
    IDirect3DTexture9* tex; void* loadedFor; unsigned loaded; float origin, deepest; int atX, atY; bool full;                       // render thread
};
Mask g_masks[kMasks];
struct Order { signed char at[kSide * kSide][2]; Order() {
    int n = 0; for (int y = -kSide / 2; y < kSide / 2; ++y) for (int x = -kSide / 2; x < kSide / 2; ++x) { at[n][0] = (signed char)x; at[n++][1] = (signed char)y; }
    std::stable_sort((short*)at, (short*)at + n, [](short a, short b) { auto d = [](short s) { const auto* q = (const signed char*)&s; return (2 * q[0] + 1) * (2 * q[0] + 1) + (2 * q[1] + 1) * (2 * q[1] + 1); }; return d(a) < d(b); });
} };
const Order g_order;
using LineFn = int(__fastcall*)(void* world, void* edx, void* hit, void* source, const Vec* end, const Vec* start, unsigned flags, const Vec* extent, void* light);
LineFn g_line = (LineFn)0xC14910;
constexpr unsigned kThrows = 0x2196, kAnyHit = 0x200;       // the game's flags for its own question (0x2397), without the characters; the nearest hit, or any
// 0 to 1 along the way, 1 = free
float Way(void* world, void* light, Vec from, Vec to, unsigned flags) {
    alignas(16) char hit[0x60] = {}; At<float>(hit, 0x20) = 1; At<int>(hit, 0x24) = At<int>(hit, 0x40) = -1;
    alignas(16) const Vec none{}; g_line(world, nullptr, hit, nullptr, &to, &from, flags, &none, light);
    return At<float>(hit, 0x20);
}
void Ask(void* world, void* light, const Axes& a, float middle, Column& c) {
    const Vec base = a.across * ((c.x + 0.5f) * kCell) + a.up * ((c.y + 0.5f) * kCell); auto at = [&](float d) { return base + a.away * d; };
    float from = middle - kFront; const float end = middle + g_reach;
    c.lit = Way(world, light, at(from), at(from - 60000), kThrows | kAnyHit) >= 1;
    for (int i = 0; ; ++i) {                                // a rail in front of the character is not what the shadow falls on
        const float t = Way(world, light, at(from), at(end), kThrows); c.hit = t < 1 ? from + t * (end - from) : end;
        if (c.hit >= middle - 20 || i == 3) break;
        from = c.hit + 8;
    }
    c.known = true; c.from = middle;
}
void Publish(Mask& m, float middle) {
    Picture& p = m.p; AcquireSRWLockExclusive(&m.lock);
    p.origin = middle; p.deepest = -1e6f; p.full = true; p.cx = m.cx; p.cy = m.cy;
    auto cell = [&](int x, int y) -> const Column& { return m.c[y & (kSide - 1)][x & (kSide - 1)]; };
    for (int j = 0; j < kSide; ++j) for (int i = 0; i < kSide; ++i) {
        const int x = m.cx + i - kSide / 2, y = m.cy + j - kSide / 2; bool lit = false; float hit = -1e6f;
        for (int v = -1; v <= 1; ++v) for (int u = -1; u <= 1; ++u) {                // the kindest of the neighbours: thin things do not count, in doubt the shadow stays
            if (i + u < 0 || i + u >= kSide || j + v < 0 || j + v >= kSide) continue;
            const Column& c = cell(x + u, y + v); const bool known = c.known && c.x == x + u && c.y == y + v;
            lit |= !known || c.lit; hit = std::max(hit, known ? c.hit : middle + g_reach); if (!known) p.full = false;
        }
        p.lit[y & (kSide - 1)][x & (kSide - 1)] = lit; p.hit[y & (kSide - 1)][x & (kSide - 1)] = std::clamp(hit - middle, -4000.f, 4000.f); p.deepest = std::max(p.deepest, hit);
    }
    ReleaseSRWLockExclusive(&m.lock); m.version.fetch_add(1, std::memory_order_release);
}
void* g_world; float g_rays;
void Forget(Seen& s) { s.env = nullptr; s.light = nullptr; s.bright = 0; s.sun = false; }
void Forget() {                                              // the next level may hold other things at the same addresses
    for (auto& m : g_masks) { m.ready = nullptr; m.env = nullptr; }
    for (auto& s : g_seen) Forget(s);
}
struct Spent { int k; double from; explicit Spent(int k) : k(k), from(ub::Shared().shadowWatch ? ub::Now() : 0) {} ~Spent() { if (from > 0) ub::Shared().shadowSpent[k] += ub::Now() - from; } };
void Tick(float dt) {
    Spent spent(0);
    void* world = ub::Global<void*>(0x1FFBCA4); const unsigned now = Milliseconds();
    if (world != g_world) { g_world = world; Forget(); return; }
    if (!world) return;
    const bool on = (g_mode.load(std::memory_order_relaxed) & 16) != 0;
    for (auto& m : g_masks) if (m.env && (!on || now - m.used > 500)) { m.ready = nullptr; m.env = nullptr; }       // dead, away or switched off: a mask left behind lies in the wrong place
    if (!on) return;
    const float more = std::min(dt, 1 / 30.f) * 6000;       // line checks per second, not per picture: what has been saved up may not pass 64, one picture's own share may
    g_rays = std::min(g_rays + more, std::max(more, 64.f));
    void* pawns = nullptr; bool looked = false;
    for (auto& s : g_seen) {
        void* env = s.env.load(std::memory_order_relaxed); if (!env || !s.sun || now - s.drawn.load(std::memory_order_relaxed) > 300) continue;
        if (!looked) { looked = true; void* level = At<void*>(world, 0x50); void** actors = level && At<int>(level, 0x40) > 0 ? At<void**>(level, 0x3C) : nullptr; pawns = actors && actors[0] ? At<void*>(actors[0], 0xCE4) : nullptr; }
        void* pawn = pawns; for (int i = 0; pawn && pawn != s.owner && i < 200; ++i) pawn = At<void*>(pawn, 0x1D0);
        if (!pawn || pawn != s.owner) continue;                                                    // gone, or no longer among the living: its shadow stays whole
        Vec sun{ s.x, s.y, s.z }; if (!sun.Unit()) continue;
        Mask* m = nullptr; for (auto& k : g_masks) if (k.env == env) m = &k;
        if (!m) { for (auto& k : g_masks) if (!k.env) { m = &k; break; } if (!m) continue; m->ready = nullptr; m->env = env; m->sun = {}; }
        m->used = now;
        if (!(sun.Dot(m->sun) > 0.999999f)) { m->ready = nullptr; m->sun = sun; for (auto& row : m->c) for (auto& c : row) c.known = false; }
        const Axes a(m->sun); const Vec p = At<Vec>(pawn, 0xE8); const float middle = p.Dot(a.away);
        const int cx = (int)std::floor(p.Dot(a.across) / kCell + 0.5f), cy = (int)std::floor(p.Dot(a.up) / kCell + 0.5f);
        bool changed = cx != m->cx || cy != m->cy || std::fabs(middle - m->deep) > 200 || !m->ready; m->cx = cx; m->cy = cy;
        Column* oldest = nullptr; if (now - s.asked > 1000) continue;                                 // standing still, or the light left with its part of the level
        if (!Alive(s)) { m->ready = nullptr; m->env = nullptr; Forget(s); continue; }                  // as before the game's first question
        for (auto& o : g_order.at) {
            const int x = cx + o[0], y = cy + o[1]; Column& c = m->c[y & (kSide - 1)][x & (kSide - 1)];
            if (c.known && c.x == x && c.y == y && std::fabs(c.from - middle) < 150 && middle < c.hit + 60) { if (!oldest || int(oldest->when - c.when) > 0) oldest = &c; continue; }
            if (g_rays < 2) break;
            g_rays -= 2; c.x = x; c.y = y; c.when = now; Ask(world, s.light, a, middle, c); changed = true;
        }
        if (oldest && now - oldest->when > 1500 && g_rays >= 2) {                                      // doors, lifts and trains move
            const bool lit = oldest->lit; const float hit = oldest->hit; g_rays -= 2; oldest->when = now; Ask(world, s.light, a, middle, *oldest); changed |= lit != oldest->lit || std::fabs(hit - oldest->hit) > 5;
        }
        if (changed) { m->deep = middle; Publish(*m, middle); m->ready.store(env, std::memory_order_release); }
    }
}

// ---- render thread
struct Now_ { void* env; Vec dir; bool sun; float level; double time; } g_now[kSlots];                 // level: 0 to 1, fades between sun and shade
int g_dpg = 1, g_dpgAt = -1, g_viewDpgAt = -1;
// Between sun and shade the shadow goes away in 0.1 s, turns, and comes back in 0.15 s. New or not drawn for half a second: there at once.
void Fade(Now_& n, void* env, bool sun, double now) {
    if (n.env != env || now - n.time > 0.5) { n.env = env; n.sun = sun; n.level = 1; }
    else { const float d = float(now - n.time); if (n.sun != sun) { if ((n.level -= d / 0.10f) <= 0) { n.level = 0; n.sun = sun; } } else n.level = std::min(1.f, n.level + d / 0.15f); }
    n.time = now;
}
bool Covers(const Mask& k, const Axes& a, Vec ball, float radius) {                                    // the mask repeats beyond its edges
    const float most = kCell * (kSide / 2 - 1.5f);
    return std::fabs(ball.Dot(a.across) - k.atX * kCell) + radius <= most && std::fabs(ball.Dot(a.up) - k.atY * kCell) + radius <= most;
}
// How far the shadow's space goes, from the middle of the character. No farther than the last thing it can fall on: fewer pixels to draw.
float Reach(float radius, float middle, const Mask* k) {
    const float reach = radius + g_reach;
    return k && k->loaded && k->full ? std::clamp(k->deepest - middle + 100, radius, reach) : reach;
}
struct M { float m[4][4]; };
using TransformsFn = void(__thiscall*)(void*, const M*, const float*, const float*, const float*, float, float, unsigned);
const TransformsFn Transforms = (TransformsFn)0x10687E0;     // the game's own, also for its directional lights: matrices of a shadow
Mask* Find(void* env) { for (auto& m : g_masks) if (m.ready.load(std::memory_order_acquire) == env) return &m; return nullptr; }

// The world on the light's axes: away from the light in units, across and up in radii.
M Light(const Axes& a, const float* ball) {
    M m{}; const Vec c{ ball[0], ball[1], ball[2] }; const Vec by[3] = { a.away, a.across * (1 / ball[3]), a.up * (1 / ball[3]) };
    for (int i = 0; i < 3; ++i) { m.m[0][i] = by[i].x; m.m[1][i] = by[i].y; m.m[2][i] = by[i].z; m.m[3][i] = -c.Dot(by[i]); }
    m.m[3][3] = 1; return m;
}
using InitFn = int(__fastcall*)(void*, void*, const float*, void*);
InitFn oInit;
// From a place in the shadow picture to a place in the mask. m: the game's matrix from the world into the shadow, middle and half: the shadow's part of the
// picture. to: two rows for (x, y), then their shifts, the depth of the front of the shadow's space less the mask's origin, 1 = there is a mask.
void MaskMap(const float* m, const Axes& a, float middleX, float middleY, float halfX, float halfY, float origin, float to[2][4]) {
    auto column = [&](int i) { return Vec{ m[i], m[i + 4], m[i + 8] }; };
    const float rx = 1 / std::sqrt(column(0).Dot(column(0))), ry = 1 / std::sqrt(column(1).Dot(column(1))), k = 1 / (kCell * kSide);
    const Vec ex = column(0) * rx, ey = column(1) * ry; const Vec by[2] = { a.across, a.up };
    for (int i = 0; i < 2; ++i) {
        const float x = ex.Dot(by[i]) * rx * k, y = ey.Dot(by[i]) * ry * k;                              // mask per unit of the shadow's own space (-1 to 1)
        to[0][i * 2] = x / halfX; to[0][i * 2 + 1] = -y / halfY;
        to[1][i] = -m[12] * x - m[13] * y - to[0][i * 2] * middleX - to[0][i * 2 + 1] * middleY;
    }
    const Vec z = column(2); to[1][2] = -m[14] / std::sqrt(z.Dot(z)) - origin; to[1][3] = 1;
}
int __fastcall Init(void* light, void* edx, const float* ball, void* out) {
    void* env = At<void*>(light, 0x114); const int mode = g_mode.load(std::memory_order_relaxed);
    if (!(mode & 1) || !env || ball[3] < 1 || (g_dpg != 1 && !(mode & 8))) return oInit(light, edx, ball, out);
    const int slot = Slot(env); if (slot < 0) return oInit(light, edx, ball, out);
    Seen& s = g_seen[slot];
    s.drawn.store(Milliseconds(), std::memory_order_relaxed);
    Now_& n = g_now[slot]; Fade(n, env, s.sun, ub::Now());
    Vec d{ s.x, s.y, s.z };
    if (!n.sun || !d.Unit()) return oInit(light, edx, ball, out);
    n.dir = d; const Axes a(d); alignas(16) const M m = Light(a, ball); alignas(16) const float face[4] = { 1, 0, 0, 0 }, w[4] = { 0, 0, 0, 1 };
    const Vec c{ ball[0], ball[1], ball[2] }; const Mask* k = (mode & 16) ? Find(env) : nullptr; if (k && !(k->tex && k->loadedFor == env && Covers(*k, a, c, ball[3]))) k = nullptr;
    const float reach = Reach(ball[3], c.Dot(a.away), k);
    Transforms(out, &m, face, ball, w, -262144.f, reach, 1);
    return 1;
}

IDirect3DDevice9* g_dev; IDirect3DPixelShader9* g_ps;
struct Known { IDirect3DPixelShader9* ps; int place, matrix, color; } g_known[32]; unsigned g_knownNext;
const Known* Find(IDirect3DPixelShader9* ps) {              // where the game's shader has its numbers. Each one is held, so that its address cannot come back as another one
    for (auto& k : g_known) if (k.ps == ps) return &k;
    static char code[65536]; UINT n = 0; if (FAILED(ps->GetFunction(nullptr, &n)) || n < 40 || n > sizeof code || FAILED(ps->GetFunction(code, &n))) return nullptr;
    Known k{ ps, -1, -1, -1 };
    if (*(DWORD*)(code + 8) == 0x42415443) {                                                          // CTAB
        const char* t = code + 12; const DWORD count = At<DWORD>(t, 12), info = At<DWORD>(t, 16);
        for (DWORD i = 0; i < count; ++i) {
            const char* e = t + info + i * 20; const char* name = t + At<DWORD>(e, 0); const int reg = At<WORD>(e, 6);
            if (!strcmp(name, "ScreenPositionScaleBias")) k.place = reg; else if (!strcmp(name, "ScreenToShadowMatrix")) k.matrix = reg; else if (!strcmp(name, "ShadowModulateColor")) k.color = reg;
        }
    }
    auto& to = g_known[g_knownNext++ % 32]; if (to.ps) to.ps->Release(); ps->AddRef(); to = k; return &to;
}
unsigned short Half(float f) {
    unsigned u; memcpy(&u, &f, 4); const unsigned sign = u >> 16 & 0x8000; const int e = int(u >> 23 & 255) - 112;
    return (unsigned short)(e <= 0 ? sign : e >= 31 ? sign | 0x7BFF : sign | e << 10 | (u >> 13 & 0x3FF));
}
bool Load(IDirect3DDevice9* d, Mask& m, void* env) {
    const unsigned v = m.version.load(std::memory_order_acquire); if (m.tex && m.loaded == v && m.loadedFor == env) return true;
    if (!m.tex) { m.loaded = 0; if (FAILED(d->CreateTexture(kSide, kSide, 1, D3DUSAGE_DYNAMIC, D3DFMT_G16R16F, D3DPOOL_DEFAULT, &m.tex, nullptr))) { m.tex = nullptr; return false; } }
    if (!TryAcquireSRWLockShared(&m.lock)) return m.loaded != 0 && m.loadedFor == env;                   // never the mask of whoever had this place before
    D3DLOCKED_RECT r; const bool ok = SUCCEEDED(m.tex->LockRect(0, &r, nullptr, D3DLOCK_DISCARD));
    if (ok) {
        for (int y = 0; y < kSide; ++y) { auto* t = (unsigned short*)((char*)r.pBits + y * r.Pitch); for (int x = 0; x < kSide; ++x) { t[2 * x] = Half(m.p.lit[y][x]); t[2 * x + 1] = Half(m.p.hit[y][x]); } }
        m.tex->UnlockRect(0); m.loaded = v; m.loadedFor = env; m.origin = m.p.origin; m.deepest = m.p.deepest; m.atX = m.p.cx; m.atY = m.p.cy; m.full = m.p.full;
    }
    ReleaseSRWLockShared(&m.lock); return m.loaded != 0 && m.loadedFor == env;
}

void* g_info; IDirect3DPixelShader9* g_before; IDirect3DBaseTexture9* g_beforeTex; bool g_texSet;
constexpr int kStates = 6; constexpr D3DSAMPLERSTATETYPE kState[kStates] = { D3DSAMP_MINFILTER, D3DSAMP_MAGFILTER, D3DSAMP_MIPFILTER, D3DSAMP_ADDRESSU, D3DSAMP_ADDRESSV, D3DSAMP_SRGBTEXTURE }; DWORD g_beforeState[kStates];
bool Size(IDirect3DDevice9* d, DWORD slot, float& w, float& h) {
    IDirect3DBaseTexture9* tex = nullptr; if (FAILED(d->GetTexture(slot, &tex)) || !tex) return false;
    D3DSURFACE_DESC q{}; const bool good = tex->GetType() == D3DRTYPE_TEXTURE && SUCCEEDED(((IDirect3DTexture9*)tex)->GetLevelDesc(0, &q)); tex->Release(); w = (float)q.Width; h = (float)q.Height; return good;
}
// Right before the game draws the shadow onto the picture, with everything set: only the pixel shader changes.
void Swap() {
    Spent spent(1); void* s = g_info; const int mode = g_mode.load(std::memory_order_relaxed); if (!s || !(mode & 2)) return;
    const unsigned flags = At<unsigned>(s, 0x154); void* light = At<void*>(s, 0); void* env = At<void*>(light, 0x114);
    if ((flags & 8) || !env) return;                                                                  // not the world's shade on the character
    const int slot = Slot(env); if (slot < 0) return;
    const Now_& n = g_now[slot]; if (n.env != env || (n.sun ? !(flags & 4) : n.level >= 1)) return;   // in the sun only what Init made; in the shade the game's own
    IDirect3DDevice9* d = ub::Global<IDirect3DDevice9*>(0x2079CCC); if (!d || !ub::EnsurePixelShader(d, g_dev, g_ps, (const DWORD*)g_sh_character_shadow)) return;
    IDirect3DPixelShader9* now = nullptr; if (FAILED(d->GetPixelShader(&now)) || !now) return;
    now->Release(); const Known* k = Find(now); if (!k || k->place < 0 || k->matrix < 0 || k->color < 0) return;
    if (!n.sun) {                                                                                     // it comes in softly after ours has gone
        float q[4]; d->GetPixelShaderConstantF(k->color, q, 1); for (int i = 0; i < 3; ++i) q[i] = 1 + (q[i] - 1) * n.level; d->SetPixelShaderConstantF(k->color, q, 1); return;
    }
    float aw, ah, sw, sh; if (!Size(d, 1, aw, ah) || !Size(d, 0, sw, sh)) return;
    float c[12][4]{}; d->GetPixelShaderConstantF(k->place, c[0], 1); d->GetPixelShaderConstantF(k->matrix, c[1], 4); d->GetPixelShaderConstantF(k->color, c[6], 1);
    const int x = At<int>(s, 0x144), y = At<int>(s, 0x148), res = At<int>(s, 0x14C);
    c[5][0] = (x + 1) / aw; c[5][1] = (y + 1) / ah; c[5][2] = (x + res + 9) / aw; c[5][3] = (y + res + 9) / ah;           // the game leaves 5 texels around it
    const float* m = &At<float>(s, 0x10); auto length = [&](int i) { return std::sqrt(m[i] * m[i] + m[i + 4] * m[i + 4] + m[i + 8] * m[i + 8]); };
    const float radius = 1 / length(0), range = At<float>(s, 0x110) / length(2);
    for (int i = 0; i < 3; ++i) c[6][i] = 1 + (std::pow(std::clamp(c[6][i], 0.f, 1.f), g_strength) - 1) * n.level;
    c[6][3] = mode & 4 ? 1.f : 0.f;
    c[7][0] = 0.5f * res / aw / radius; c[7][1] = 0.5f * res / ah / radius; c[7][2] = range; c[7][3] = g_soft;
    c[8][0] = g_reach * 0.55f; c[8][1] = g_reach; c[8][2] = radius; c[8][3] = g_wide;
    c[9][0] = 1 / sw; c[9][1] = 1 / sh; c[9][2] = c[9][0] / c[0][0]; c[9][3] = c[9][1] / c[0][1];
    // The game writes its depths a little too deep, against stripes. Parallel light on a character needs less.
    c[4][2] += At<float>(ub::Global<void*>(0x1FF8B20), 0x350) * 512 / res + 0.001f - g_bias / range;
    if (mode & 16) if (Mask* k2 = Find(env)) if (Load(d, *k2, env)) {
        const float* b = &At<float>(At<void*>(s, 4), 0x2C); const Axes a(n.dir);
        if (Covers(*k2, a, { b[0], b[1], b[2] }, radius)) {
            MaskMap(m, a, (x + 5 + res * 0.5f) / aw, (y + 5 + res * 0.5f) / ah, c[7][0] * radius, c[7][1] * radius, k2->origin, &c[10]);
            d->GetTexture(3, &g_beforeTex); g_texSet = true; for (int i = 0; i < kStates; ++i) d->GetSamplerState(3, kState[i], &g_beforeState[i]);
            ub::SetSampler(d, 3, k2->tex, true); d->SetSamplerState(3, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP); d->SetSamplerState(3, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
        }
    }
    d->SetPixelShaderConstantF(200, c[0], 12); d->SetPixelShader(g_ps); g_before = now;
}
__declspec(naked) void SwapThunk() { __asm { call Swap } __asm { mov ecx, dword ptr ds:[0x1FF8AF0] } __asm { ret } }

using CreateFn = int(__fastcall*)(void*, void*, float*, int*);
int __fastcall Create(void* scene, void* edx, float* pair, int* list) {
    void* prim = *(void**)(pair + 4); void* c = prim ? At<void*>(prim, 0xC) : nullptr;                // Faith's view of her own body lies on layers of its own
    g_dpg = c && g_dpgAt > 0 && g_viewDpgAt > 0 ? std::max(At<unsigned char>(c, g_dpgAt), At<unsigned char>(c, g_viewDpgAt)) : 1;
    const int r = ((CreateFn)0x106E8C0)(scene, edx, pair, list); g_dpg = 1; return r;
}
using ProjectFn = void(__fastcall*)(void*, void*, void*, unsigned);
ProjectFn oProject;
void __fastcall Project(void* s, void* edx, void* view, unsigned dpg) {
    if (ub::Shared().shadowWatch) ub::Shared().shadowWatch(s, view, dpg);
    g_info = s; oProject(s, edx, view, dpg); g_info = nullptr;
    if (g_before) { if (g_dev) { g_dev->SetPixelShader(g_before); if (g_texSet) { g_dev->SetTexture(3, g_beforeTex); for (int i = 0; i < kStates; ++i) g_dev->SetSamplerState(3, kState[i], g_beforeState[i]); } } if (g_beforeTex) g_beforeTex->Release(); g_beforeTex = nullptr; g_texSet = false; g_before = nullptr; }
}

void Reset() {
    if (g_ps) { g_ps->Release(); g_ps = nullptr; } g_dev = nullptr; for (auto& k : g_known) { if (k.ps) k.ps->Release(); k = {}; }
    for (auto& m : g_masks) { if (m.tex) { m.tex->Release(); m.tex = nullptr; } m.loaded = 0; m.loadedFor = nullptr; m.full = false; }
}

bool Early() {
    if (!ub::CfgBool("Modules", "GraphicsEffects", true)) return false;                                // nobody would call Reset, and the device could not be reset while a mask lives
    g_mode = Mode(ub::CfgInt("Graphics", "CharacterShadows", 0));
    bool ok = ub::HookFn(0xFF11E0, (void*)Visible, (void**)&oVisible, "\x55\x8B\xEC\x83\xE4\xF0", 6, "character shadows: sun");
    ok &= ub::HookSlot(0x1C99E28, 0x14, 0xF2B670, (void*)Init, (void**)&oInit, "character shadows: direction");
    ok &= ub::HookFn(0x106CD50, (void*)Project, (void**)&oProject, "\x55\x8B\xEC\x83\xE4\xF0\x6A\xFF", 8, "character shadows: drawing");
    ok &= ub::PatchCall(0x106F310, 0x106E8C0, (void*)Create, "character shadows: which body");
    unsigned char call[6] = { 0xE8, 0, 0, 0, 0, 0x90 }; const int rel = int(uintptr_t(SwapThunk) - (0x106D7EA + 5)); memcpy(call + 1, &rel, 4);
    ok &= ub::PatchBytes(0x106D7EA, call, "\x8B\x0D\xF0\x8A\xFF\x01", 6, "character shadows: edge");
    ub::EffectHooks e{}; e.onReset = Reset; ub::RegisterEffect(e);
    return ok;
}
void Ready() {
    g_directional = ub::FindObject("Class", "Engine.DirectionalLightComponent"); g_pawn = ub::FindObject("Class", "Engine.Pawn");
    if (void* k = ub::FindObject("Class", "Engine.PrimitiveComponent")) { g_dpgAt = ub::FieldOffset(k, "DepthPriorityGroup"); g_viewDpgAt = ub::FieldOffset(k, "ViewOwnerDepthPriorityGroup"); }
    if (!g_directional || !g_pawn || g_dpgAt < 0 || g_viewDpgAt < 0) { g_mode = 0; ub::Log("character shadows: off, a class or a field is missing"); return; }
    ub::RegisterMenuSetting("Graphics", "CharacterShadows", [](const char* v) { g_mode = Mode(atoi(v)); });
}
} // namespace
namespace ub { bool ShadowTune(const char* k, float v) {                                              // test runs
    struct { const char* n; float* p; } all[] = { {"soft",&g_soft},{"wide",&g_wide},{"reach",&g_reach},{"bias",&g_bias},{"strength",&g_strength} };
    if (!strcmp(k, "mode")) { g_mode = (int)v; return true; }
    for (auto& a : all) if (!strcmp(a.n, k)) { *a.p = v; return true; }
    return false; } }
UB_MODULE(characterShadows, "CharacterShadows", Early, Ready, nullptr, Tick);
