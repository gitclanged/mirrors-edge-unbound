// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
// Shadows of characters, everything that needs no graphics card: who gets one, the size of the shadow's space (with the game's own matrix function),
// where a place in the shadow picture lies in the mask of the world, the change between sun and shade, the setting, a light that is gone, the line
// checks per second, and that nothing is installed without the shared effects.
#include "game_image.h"
#define UNBOUND_OFFLINE_TEST
static const unsigned char g_sh_character_shadow[4]{};                                   // the compiled shader is not needed here
#include "../src/render/character_shadows.cpp"
#include <vector>

static char g_classes[3][16]; static double g_time = 100;                               // pawn, sun, lamp
static bool g_effectsOn = true; static int g_installed, g_registered; static void (*g_release)();
namespace ub {
int CfgInt(const char*, const char*, int def) { return def; }
bool CfgBool(const char* section, const char* key, bool def) { return !strcmp(section, "Modules") && !strcmp(key, "GraphicsEffects") ? g_effectsOn : def; }
bool HookFn(uintptr_t, void*, void**, const char*, size_t, const char*) { ++g_installed; return true; }
bool HookSlot(uintptr_t, unsigned, uintptr_t, void*, void**, const char*) { ++g_installed; return true; }
bool PatchCall(uintptr_t, uintptr_t, void*, const char*) { ++g_installed; return true; }
bool PatchBytes(uintptr_t, const void*, const void*, size_t, const char*) { ++g_installed; return true; }
void RegisterEffect(const EffectHooks& h) { ++g_registered; g_release = h.onReset; }
void SetSampler(IDirect3DDevice9*, DWORD, IDirect3DBaseTexture9*, bool) {}
void* FindObject(const char*, const char*) { return nullptr; }
int FieldOffset(void*, const char*) { return -1; }
bool EnsurePixelShader(IDirect3DDevice9*, IDirect3DDevice9*&, IDirect3DPixelShader9*&, const DWORD*) { return false; }
double Now() { return g_time; }
bool IsA(const void* o, const void* c) { return ClassOf(o) == c; }
}
static bool Near(float a, float b, float e) { return std::fabs(a - b) <= e; }
static Vec Direction() { Vec v; do v = { game::Uniform(-1, 1), game::Uniform(-1, 1), game::Uniform(-1, 1) }; while (!v.Unit()); return v; }

static int g_answer; static float g_part;
static int __fastcall Asked(void**, void*, void*, const float*, float* part) { *part = g_part; return g_answer; }
static int g_stock;
static int __fastcall Stock(void*, void*, const float*, void*) { ++g_stock; return 1; }
struct Thing { char b[0x200]{}; Thing(int kind) { ub::At<void*>(b, 0x34) = g_classes[kind]; } };
static Thing Sun(Vec to, float bright, unsigned flags = 0x19F) {
    Thing t(1); ub::At<unsigned>(t.b, 0x10C) = flags; ub::At<float>(t.b, 0x100) = bright;
    ub::At<float>(t.b, 0x68) = -to.x; ub::At<float>(t.b, 0x78) = -to.y; ub::At<float>(t.b, 0x88) = -to.z; return t;
}

// in place of D3DXMatrixInverse, for matrices that turn, stretch evenly and move, as here
static float* __stdcall Invert(float* out, float*, const float* m) {
    float r[16]{}; r[15] = 1; const float k = m[0] * m[0] + m[4] * m[4] + m[8] * m[8];
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) r[i * 4 + j] = m[j * 4 + i] / k;
    for (int j = 0; j < 3; ++j) r[12 + j] = -(m[12] * r[j] + m[13] * r[4 + j] + m[14] * r[8 + j]);
    memcpy(out, r, sizeof r); return out;
}

static void Settings() {
    CHECK(Mode(0) == 0 && Mode(1) == kAll && Mode(2) == kAll && (Mode(1) & 11) == 3);                  // 8, her own view of her body, stays off
}

static void Choice() {
    Thing pawn(0), box(2), other(0); std::vector<Thing> envs(100, Thing(2)); for (auto& e : envs) ub::At<void*>(e.b, 0x4C) = pawn.b;
    const Vec dir{ 0.6f, 0, 0.8f }; Thing sun = Sun(dir, 1), weak = Sun({ 0, 0, 1 }, 0.3f), lamp = Sun(dir, 1), noShadow = Sun(dir, 1, 0x19D), fill = Sun({ 0, 0, 1 }, 4, 0x49B); ub::At<void*>(lamp.b, 0x34) = g_classes[2];
    oVisible = Asked; g_answer = 1; g_part = 1; float part; const float at[4]{};
    auto ask = [&](void* env, Thing& light) { void* e = env; return Visible(&e, nullptr, light.b, at, &part); };
    CHECK(ask(nullptr, sun) == 1);                                                        // the game asks for nobody, too
    ask(envs[0].b, lamp); CHECK(Slot(envs[0].b) < 0); ask(envs[0].b, noShadow); CHECK(Slot(envs[0].b) < 0); ask(envs[0].b, fill); CHECK(Slot(envs[0].b) < 0);
    ub::At<void*>(envs[0].b, 0x4C) = box.b; ask(envs[0].b, sun); CHECK(Slot(envs[0].b) < 0);  // no box, only people
    ub::At<void*>(envs[0].b, 0x4C) = nullptr; ask(envs[0].b, sun); CHECK(Slot(envs[0].b) < 0);
    ub::At<void*>(envs[0].b, 0x4C) = pawn.b;
    for (int i = 0; i < kSlots; ++i) ask(envs[i].b, sun);                                  // as many as there is room for: each has a place of its own
    bool taken[kSlots]{}; for (int i = 0; i < kSlots; ++i) { const int k = Slot(envs[i].b); CHECK(k >= 0 && !taken[k]); taken[k] = true; CHECK(g_seen[k].sun && g_seen[k].x == dir.x && g_seen[k].z == dir.z); }
    g_time += 1; for (int i = 1; i < kSlots; ++i) ask(envs[i].b, sun);
    ask(envs[kSlots].b, sun); CHECK(Slot(envs[0].b) < 0 && Slot(envs[kSlots].b) >= 0);      // one more: the one not asked for the longest time goes
    for (int i = 1; i < kSlots; ++i) CHECK(Slot(envs[i].b) >= 0);
    Seen& s = g_seen[Slot(envs[1].b)];
    ask(envs[1].b, weak); CHECK(s.light == sun.b && s.x == dir.x);                          // the brightest counts
    g_time += 5; ask(envs[1].b, weak); CHECK(s.light == weak.b);                            // it left with its part of the level
    ask(envs[1].b, sun); CHECK(s.light == sun.b && s.x == dir.x);
    g_part = 0.25f; ask(envs[1].b, sun); CHECK(!s.sun); g_part = 1; g_answer = 0; ask(envs[1].b, sun); CHECK(!s.sun); g_answer = 1; ask(envs[1].b, sun); CHECK(s.sun);
    // another level: nobody is known, whatever lies at the old addresses
    static char world[2][16]; ub::Global<void*>(0x1FFBCA4) = world[0]; g_mode = 0; Tick(0.01f); CHECK(Slot(envs[1].b) < 0);
    ask(envs[1].b, weak); CHECK(g_seen[Slot(envs[1].b)].light == weak.b);
    // a mask that nobody keeps up any more is dropped, also when the setting goes to 0
    g_mode = kAll; g_masks[2].env = envs[1].b; g_masks[2].ready = envs[1].b; g_masks[2].used = Milliseconds(); Tick(0.01f); CHECK(Find(envs[1].b) == &g_masks[2]);
    g_time += 0.6; Tick(0.01f); CHECK(!Find(envs[1].b) && !g_masks[2].env);
    g_masks[2].env = envs[1].b; g_masks[2].ready = envs[1].b; g_masks[2].used = Milliseconds(); g_mode = 0; Tick(0.01f); CHECK(!Find(envs[1].b));
    Forget();
}

// The module may keep a light for a second after the game last asked with it. By then its part of the level can be gone, and its memory with it.
static int g_lines; static void* g_through;
static int __fastcall Line(void*, void*, void*, void*, const Vec*, const Vec*, unsigned, const Vec*, void* light) { ++g_lines; g_through = light; return 1; }
static void GoneLight() {
    static char world[0x200], level[0x100], info[0xD00]; static void* actors[1] = { info }; static void* places[9]; void** table = places + 1; constexpr int kAt = 5;
    ub::At<void*>(world, 0x50) = level; ub::At<void**>(level, 0x3C) = actors; ub::At<int>(level, 0x40) = 1;
    Thing pawn(0), env(2), other(1); ub::At<void*>(info, 0xCE4) = pawn.b; ub::At<void*>(env.b, 0x4C) = pawn.b;
    char* light = (char*)VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); CHECK(light); DWORD old;   // a page of its own, so that it can be taken away
    const Thing sun = Sun({ 0.6f, 0, 0.8f }, 1);
    ub::Global<void*>(0x1FFBCA4) = world; ub::Global<void**>(0x204A344) = table; g_mode = kAll; g_line = Line; oVisible = Asked; g_answer = 1; g_part = 1; Tick(0.01f);
    auto fresh = [&] {                                                                  // the light is there, the game asks with it, the shadow has been drawn
        memcpy(light, sun.b, sizeof sun.b); ub::At<int>(light, 0x4) = kAt; table[kAt] = light; ub::Global<int>(0x204A348) = 8;
        void* e = env.b; float part; const float at[4]{}; Visible(&e, nullptr, light, at, &part); const int k = Slot(env.b); CHECK(k >= 0); g_seen[k].drawn = Milliseconds();
    };
    auto asks = [&] { g_lines = 0; g_through = nullptr; g_time += 0.1; Tick(0.01f); return g_lines; };
    auto works = [&] { fresh(); CHECK(asks() > 0 && g_through == light && Slot(env.b) >= 0 && Find(env.b)); };
    auto dropped = [&](const char* what) {                                               // as before the first question, and it stays like that until the game asks again
        for (int i = 0; i < 3; ++i) if (asks()) { printf("FAIL %s: %d line checks through this light\n", what, g_lines); exit(1); }
        CHECK(Slot(env.b) < 0 && !Find(env.b)); for (auto& s : g_seen) CHECK(!s.light && !s.sun); for (auto& m : g_masks) CHECK(!m.env);
    };
    works();
    fresh(); table[kAt] = nullptr; CHECK(VirtualProtect(light, 4096, PAGE_NOACCESS, &old)); dropped("a light that is gone");      // any look at it would crash
    CHECK(VirtualProtect(light, 4096, PAGE_READWRITE, &old)); works();
    fresh(); table[kAt] = other.b; CHECK(VirtualProtect(light, 4096, PAGE_NOACCESS, &old)); dropped("a place that belongs to another object now");
    CHECK(VirtualProtect(light, 4096, PAGE_READWRITE, &old)); works();
    fresh(); ub::Global<int>(0x204A348) = kAt; CHECK(VirtualProtect(light, 4096, PAGE_NOACCESS, &old)); dropped("an index out of range");
    CHECK(VirtualProtect(light, 4096, PAGE_READWRITE, &old)); works();
    fresh(); g_seen[Slot(env.b)].index = -1; table[-1] = light; dropped("an index below zero"); works();
    fresh(); ub::Global<void**>(0x204A344) = nullptr; dropped("no table"); ub::Global<void**>(0x204A344) = table; works();
    fresh(); ub::At<void*>(light, 0x34) = g_classes[2]; dropped("another kind of object at the same address"); works();
    fresh(); ub::At<unsigned>(light, 0xC) |= 0x20000000; dropped("a light about to be deleted"); works();
    fresh(); ub::At<unsigned>(light, 0xC) |= 2; dropped("a light found to be unused"); works();
    // the person is never read through the stored address, only compared: gone from the list, no question for it
    fresh(); ub::At<void*>(info, 0xCE4) = nullptr; CHECK(!asks()); ub::At<void*>(info, 0xCE4) = pawn.b;
    ub::Global<void**>(0x204A344) = nullptr; ub::Global<int>(0x204A348) = 0; g_mode = 0; Forget(); VirtualFree(light, 0, MEM_RELEASE);
}

// As many line checks per second at every frame rate, however much there is to ask, and no more than that.
static void Budget() {
    static char world[0x200], level[0x100], info[0xD00]; static void* actors[1] = { info }; static void* table[8];
    ub::At<void*>(world, 0x50) = level; ub::At<void**>(level, 0x3C) = actors; ub::At<int>(level, 0x40) = 1; Thing pawn(0), env(2), sun = Sun({ 0.6f, 0, 0.8f }, 1);
    ub::At<void*>(info, 0xCE4) = pawn.b; ub::At<void*>(env.b, 0x4C) = pawn.b; ub::At<int>(sun.b, 0x4) = 5; table[5] = sun.b;
    ub::Global<void*>(0x1FFBCA4) = world; ub::Global<void**>(0x204A344) = table; ub::Global<int>(0x204A348) = 8; g_mode = kAll; g_line = Line; oVisible = Asked; g_answer = 1; g_part = 1; Tick(0.01f);
    for (int rate : { 30, 62, 144, 500, 1000 }) {
        g_lines = 0; g_rays = 0;
        for (int f = 0; f < rate * 4; ++f) {                                            // somewhere else in every picture: all columns are new
            g_time += 1. / rate; ub::At<Vec>(pawn.b, 0xE8) = Vec{ 0, (f & 1) * 5000.f, 0 }; void* e = env.b; float part; const float at[4]{};
            Visible(&e, nullptr, sun.b, at, &part); g_seen[Slot(env.b)].drawn = Milliseconds(); Tick(1.f / rate);
        }
        if (!Near(g_lines / 4.f, 6000, 60)) { printf("FAIL %d line checks per second at %d pictures per second\n", g_lines / 4, rate); exit(1); }
    }
    g_lines = 0; g_rays = 0; g_time += 0.01; { void* e = env.b; float part; const float at[4]{}; Visible(&e, nullptr, sun.b, at, &part); g_seen[Slot(env.b)].drawn = Milliseconds(); }
    ub::At<Vec>(pawn.b, 0xE8) = Vec{ 0, 9000, 0 }; Tick(2); CHECK(g_lines > 0 && g_lines <= 200);              // a long stop is not made longer
    ub::Global<void**>(0x204A344) = nullptr; ub::Global<int>(0x204A348) = 0; g_mode = 0; Forget();
}

// The masks are released before a device reset by the shared effects. Without these nothing may be installed.
static int g_released; static ULONG __stdcall Released(void*) { ++g_released; return 0; }
static void Gate() {
    g_effectsOn = false; CHECK(!Early()); CHECK(g_installed == 0 && g_registered == 0);
    g_effectsOn = true; CHECK(Early()); CHECK(g_installed == 5 && g_registered == 1 && g_release);
    static void* functions[3] = { nullptr, nullptr, (void*)Released }; static void* texture = functions; g_masks[3].tex = (IDirect3DTexture9*)&texture; g_release(); CHECK(g_released == 1 && !g_masks[3].tex);
}

static void Fading() {
    Now_ n{}; int env, other; double t = 50; Fade(n, &env, true, t); CHECK(n.sun && n.level == 1);
    for (int rate : { 30, 62, 144, 1000 }) {                                                  // the same time at every frame rate
        const double dt = 1.0 / rate; Fade(n, &env, true, t += 1); double gone = 0, back = 0; float before = n.level; CHECK(before == 1);
        while (n.sun) { Fade(n, &env, false, t += dt); gone += dt; CHECK(n.level <= before); before = n.level; CHECK(gone < 1); }
        CHECK(n.level == 0);                                                                  // it turns only while nothing of it is seen
        while (n.level < 1) { Fade(n, &env, false, t += dt); back += dt; CHECK(n.level >= before && back < 1); before = n.level; }
        CHECK(gone >= 0.099 && gone <= 0.101 + dt && back >= 0.149 && back <= 0.151 + dt);
        Fade(n, &env, true, t += 1); CHECK(n.sun && n.level == 1);                                   // not drawn for a while: at once
    }
    Fade(n, &other, false, t += 0.001); CHECK(n.env == &other && !n.sun && n.level == 1);
}

static void Space() {
    static char out[0x400], light[0x300], envs[2][16]; oInit = Stock; void* env = envs[0]; ub::At<void*>(light, 0x114) = env;
    float worstSide = 0, worstFront = 0, worstMask = 0, worstDepth = 0;
    for (int n = 0; n < 2000; ++n) {
        Forget(); const Vec dir = Direction(); const Axes a(dir); const bool sun = n & 1; alignas(16) const float ball[4] = { game::Uniform(-30000, 30000), game::Uniform(-30000, 30000), game::Uniform(-3000, 3000), game::Uniform(40, 130) };
        const Vec c{ ball[0], ball[1], ball[2] }; const float radius = ball[3];
        CHECK(Near(a.away.Dot(a.across), 0, 1e-5f) && Near(a.away.Dot(a.up), 0, 1e-5f) && Near(a.across.Dot(a.up), 0, 1e-5f) && Near(a.up.Dot(a.up), 1, 1e-4f));
        g_mode = 3; g_stock = 0; CHECK(Init(light, nullptr, ball, out) == 1 && g_stock == 1);      // unknown: the game's own
        Seen& s = g_seen[Place(env, 0)]; s.env = env; s.sun = sun; s.x = dir.x; s.y = dir.y; s.z = dir.z;
        for (int i = 0; i < 3; ++i) ub::At<float>(light, 0xB0 + 4 * i) = ball[i] + (&dir.x)[i] * 800;
        g_mode = 0; Init(light, nullptr, ball, out); CHECK(g_stock == 2);                            // 0: the game's own
        g_mode = 3; g_dpg = 2; Init(light, nullptr, ball, out); CHECK(g_stock == 3); g_dpg = 1;       // Faith's view of her own body as well
        g_time += 1; if (!sun) { Init(light, nullptr, ball, out); CHECK(g_stock == 4 && !g_now[Slot(env)].sun); continue; }      // in the shade: the game's own
        memset(out, 0, sizeof out); Init(light, nullptr, ball, out); CHECK(g_stock == 3); CHECK(ub::At<unsigned>(out, 0xC4) & 1);
        const float* m = (float*)out + 16;                                                               // the character's own matrix
        auto place = [&](Vec p) { return Vec{ p.x * m[0] + p.y * m[4] + p.z * m[8] + m[12], p.x * m[1] + p.y * m[5] + p.z * m[9] + m[13], p.x * m[2] + p.y * m[6] + p.z * m[10] + m[14] }; };
        CHECK(m[3] == 0 && m[7] == 0 && m[11] == 0 && Near(m[15], 1, 1e-6f));                              // parallel
        Vec q = place(c); worstSide = std::max({ worstSide, std::fabs(q.x), std::fabs(q.y) });
        q = place(c + a.across * radius); worstSide = std::max(worstSide, std::fabs(std::sqrt(q.x * q.x + q.y * q.y) - 1));          // the ball fills the picture
        q = place(c + a.up * radius); worstSide = std::max(worstSide, std::fabs(std::sqrt(q.x * q.x + q.y * q.y) - 1));
        worstFront = std::max({ worstFront, std::fabs(place(c + a.away * -radius).z), std::fabs(place(c + a.away * radius).z - 1) });
        // what the shadow falls on: from the front of the ball to its reach
        const float* far_ = (float*)out + 32; const float reach = radius + g_reach; const Vec end = c + a.away * reach;
        const float z = end.x * far_[2] + end.y * far_[6] + end.z * far_[10] + far_[14]; CHECK(Near(z, 1, 0.01f));
        // the same place, once through the shadow picture and once directly
        const float mx = game::Uniform(.2f, .8f), my = game::Uniform(.2f, .8f), hx = game::Uniform(.05f, .2f), hy = game::Uniform(.05f, .2f), origin = c.Dot(a.away) + game::Uniform(-200, 200);
        float to[2][4]; MaskMap(m, a, mx, my, hx, hy, origin, to); CHECK(to[1][3] == 1); const float length = std::sqrt(m[2] * m[2] + m[6] * m[6] + m[10] * m[10]);
        for (int i = 0; i < 8; ++i) {
            const Vec p = c + a.across * game::Uniform(-radius, radius) + a.up * game::Uniform(-radius, radius) + a.away * game::Uniform(-radius, 900); q = place(p);
            const float x = mx + q.x * hx, y = my - q.y * hy;
            const float u = to[0][0] * x + to[0][1] * y + to[1][0], v = to[0][2] * x + to[0][3] * y + to[1][1];
            worstMask = std::max({ worstMask, std::fabs(u * kCell * kSide - p.Dot(a.across)), std::fabs(v * kCell * kSide - p.Dot(a.up)) });
            worstDepth = std::max(worstDepth, std::fabs(q.z / length + to[1][2] - (p.Dot(a.away) - origin)));
        }
    }
    printf("space: sides %.4f, front and back %.4f; mask: place %.3f units, depth %.3f units\n", worstSide, worstFront, worstMask, worstDepth);
    CHECK(worstSide < 0.01f && worstFront < 0.01f && worstMask < 1 && worstDepth < 1);
    Forget();
}

static void MaskOfTheWorld() {
    Mask m{}; InitializeSRWLock(&m.lock); m.cx = -5; m.cy = 1003; const float middle = 700;
    auto cell = [&](int x, int y) -> Column& { return m.c[y & (kSide - 1)][x & (kSide - 1)]; };
    auto shown = [&](int x, int y) { return m.p.lit[y & (kSide - 1)][x & (kSide - 1)]; };
    Publish(m, middle); CHECK(!m.p.full && shown(-5, 1003) == 1 && m.version == 1);                          // nothing known yet: the whole shadow
    for (int y = -8; y < 8; ++y) for (int x = -8; x < 8; ++x) { Column& c = cell(m.cx + x, m.cy + y); c.x = m.cx + x; c.y = m.cy + y; c.known = true; c.lit = x < 0; c.hit = middle + 90 + (x == 3 && y == 3 ? 200 : 0); }
    Publish(m, middle); CHECK(m.p.full && m.p.deepest == middle + 290);
    CHECK(shown(m.cx - 1, m.cy) == 1 && shown(m.cx, m.cy) == 1 && shown(m.cx + 1, m.cy) == 0 && shown(m.cx + 7, m.cy) == 0);      // a wall's shade begins one column late, never early
    CHECK(m.p.hit[(m.cy + 4) & 15][(m.cx + 4) & 15] == 290 && m.p.hit[(m.cy - 4) & 15][(m.cx - 4) & 15] == 90);
    m.loaded = 1; m.full = true; m.deepest = m.p.deepest; m.atX = m.cx; m.atY = m.cy; const Axes a(Vec{ 0.6f, 0, 0.8f });
    const Vec at = a.across * (m.cx * kCell) + a.up * (m.cy * kCell);
    CHECK(Covers(m, a, at, 100) && Covers(m, a, at + a.up * 50, 100) && !Covers(m, a, at + a.up * 70, 100) && !Covers(m, a, at, 200));
    CHECK(Reach(100, middle, &m) == 390 && Reach(100, middle, nullptr) == 100 + g_reach);
    m.deepest = middle - 500; CHECK(Reach(100, middle, &m) == 100); m.deepest = middle + 9000; CHECK(Reach(100, middle, &m) == 100 + g_reach); m.full = false; CHECK(Reach(100, middle, &m) == 100 + g_reach);
}

int main() {
    game::Load(); game::Jump(0x148E49C, (void*)Invert); g_pawn = g_classes[0]; g_directional = g_classes[1];
    Settings(); Gate(); printf("gate\n"); Choice(); printf("choice\n"); GoneLight(); printf("gone light\n"); Budget(); printf("budget\n"); Fading(); printf("fading\n"); MaskOfTheWorld(); printf("mask\n"); Space(); printf("all good\n");
}
