// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
// The game's own walking (0x12BEF70), step-up and slide (0x12B7860), speed (0x12B3050) and sprint input (0x12BD920) over uneven ground, with and
// without src/rate/pawn_physics.cpp, at many rates. The original at 62 ticks per second is the reference for distance and speed, 1 %.
// Also the game's own code: MoveActor (0xC12050), the line checks (0xC14910, 0xC10F70) and the box sweeps against static meshes with simple
// collision (0xDBAEF0) and against BSP (0xF0C3B0). So the pull back of every sweep and Hit.Time are not rebuilt here but the real ones:
//   Time -= max(0.1, 0.1/D) limited to 1/D (mesh with simple collision, BSP) or 4/D (mesh by its triangles), D = length of the sweep.
// Stand-ins: the octree (which solids are near), notifications, the base of the pawn, the controller.
// KIND: 0 mesh, 1 bsp, 2 triangles. PLACE: 0 near the origin, 1 at 20000, 2 at 60000 units (a float holds steps of 0.002 and 0.004 there).
//   walk_test                                                        the check
//   walk_test all [KIND [PLACE]]                                     every ground, also the original at the other rates, with what was lost where
//   walk_test trace GROUND RATE KIND PLACE ours|stock [SECONDS [1 [X]]]  every sweep of the ticks with a hit, with 1 of every tick, started at X (-100)
#include "game_image.h"
#include "../src/rate/pawn_physics.cpp"
#include <string>
#include <vector>
extern "C" void _CIpow(); extern "C" void _CIfmod();

// ---- hooks as in the mod, but they can be switched off again
struct Patch { uintptr_t at; std::vector<uint8_t> stock, ours; };
static std::vector<Patch> g_patches;
static uint8_t* Code(size_t n) { static uint8_t* room = (uint8_t*)VirtualAlloc(nullptr, 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE); uint8_t* p = room; room += (n + 15) & ~15u; return p; }
static void Note(uintptr_t at, const void* stock, size_t n) { const uint8_t* s = (const uint8_t*)stock; g_patches.push_back({ at, { s, s + n }, { (uint8_t*)at, (uint8_t*)at + n } }); }
static void Ours(bool on) { for (auto& p : g_patches) memcpy((void*)p.at, (on ? p.ours : p.stock).data(), p.stock.size()); }
namespace ub {
bool HookFn(uintptr_t at, void* to, void** original, const char* expect, size_t n, const char* what) {
    if (memcmp((void*)at, expect, n)) { printf("FAIL %s: other bytes at %X\n", what, (unsigned)at); exit(1); }
    uint8_t stock[16]; memcpy(stock, (void*)at, n); uint8_t* t = Code(n + 5); memcpy(t, stock, n); game::Jump((uintptr_t)t + n, (void*)(at + n)); *original = t;
    memset((void*)at, 0x90, n); game::Jump(at, to); Note(at, stock, n); return true;
}
bool PatchBytes(uintptr_t at, const void* bytes, const void* expect, size_t n, const char* what) {
    if (memcmp((void*)at, expect, n)) { printf("FAIL %s: other bytes at %X\n", what, (unsigned)at); exit(1); }
    uint8_t stock[64]; memcpy(stock, (void*)at, n); memcpy((void*)at, bytes, n); Note(at, stock, n); return true;
}
bool PatchCall(uintptr_t at, uintptr_t target, void* to, const char* what) {
    if (*(uint8_t*)at != 0xE8 || at + 5 + *(int32_t*)(at + 1) != target) { printf("FAIL %s: other call at %X\n", what, (unsigned)at); exit(1); }
    uint8_t stock[5]; memcpy(stock, (void*)at, 5); game::Jump(at, to, 0xE8); Note(at, stock, 5); return true;
}
void* FindObject(const char*, const char*) { return nullptr; }
int FieldOffset(void*, const char*) { return -1; }
bool IsA(const void*, const void*) { return false; }
}

// ---- objects of the engine, only the fields this code reads
struct Hit { Hit* next; void* actor; float location[3], normal[3], time; int item; void *material, *physical, *component; char rest[0x18]; };
static_assert(sizeof(Hit) == 0x4C);
template <int N> struct alignas(16) Blob { char b[N]; };
static Blob<0xA00> g_pawn; static Blob<0x400> g_player; static Blob<0x200> g_world, g_owner[2]; static Blob<0x600> g_worldInfo; static Blob<0x300> g_volume; static Blob<0x1D0> g_cylinder;
static Blob<0x200> g_move; static Blob<0x100> g_physical; static Blob<0xC0> g_static; static void* g_class[3][0x20]; static Blob<0xA0> g_persistent;
static void* g_pawnTable[0x140]; static void* g_otherTable[0x140]; static void* g_cylinderTable[0x140]; static void* g_controllerTable[0x140]; static void* g_moveTable[0x140]; static void* g_hashTable[8];

static void __cdecl Missing(int slot) { printf("CRASH virtual function %X is missing\n", slot * 4); exit(3); }
static void Table(void** t, int n) { for (int i = 0; i < n; ++i) { uint8_t* c = Code(12); c[0] = 0x68; *(int*)(c + 1) = i; game::Jump((uintptr_t)c + 5, (void*)Missing, 0xE8); t[i] = c; } }
static int __fastcall One(void*, void*) { return 1; }
static int __fastcall Zero(void*, void*) { return 0; }
static void __fastcall None(void*, void*) {}
static void __fastcall None1(void*, void*, int) {}
static void __fastcall None2(void*, void*, int, int) {}
static void __fastcall None3(void*, void*, int, int, int) {}
static float __fastcall Gravity(void*, void*) { return -800; }
static float __fastcall Whole(void*, void*) { return 1; }
static void Bounds() { for (int i = 0; i < 3; ++i) At<float>(&g_cylinder, 0xCC + 4 * i) = At<float>(&g_pawn, 0xE8 + 4 * i); }
static void __fastcall Attach(void*, void*, int, int) { Bounds(); }
static void __fastcall SetBase(void* p, void*, void* to, float, float, float, int, int, int, int) { At<void*>(p, 0x74) = to; for (int i = 0; i < 3; ++i) At<float>(p, 0x13C + 4 * i) = At<float>(p, 0xE8 + 4 * i) - (to ? At<float>(to, 0xE8 + 4 * i) : 0); }
static void __fastcall SetPhysics(void* p, void*, uint8_t mode, void*, float, float, float) { At<uint8_t>(p, 0x68) = mode; }
static void __fastcall HitWall(void*, void*, float, float, float, void*, void*) {}
static void __fastcall SetLocation(void* p, void*, float x, float y, float z) { At<Vec>(p, 0xE8) = {{x, y, z}}; Bounds(); }
static void* __stdcall Inverse(float* out, float*, const float* in) { memcpy(out, in, 64); for (int i = 12; i < 15; ++i) out[i] = -in[i]; return out; }      // only moved, never turned

// ---- a convex solid, as a static mesh with simple collision and as BSP
enum Kind { Mesh, Bsp, Triangles };
static const char* kKinds[] = { "mesh", "bsp", "triangles" };
struct Point2 { double x, z; };
struct Solid {
    Blob<0x240> component; Blob<0x100> mesh, body; Blob<0x70> convex; Blob<0x100> level; Blob<0x580> model;
    std::vector<Vec> points, edges, normals; float (*lanes)[4]; std::vector<float> planes; std::vector<char> nodes; std::vector<int> hull; float lo[3], hi[3]; bool odd;
    // A convex outline, clockwise seen from -Y (x to the right, z up), stretched along Y.
    Solid(const std::vector<Point2>& o, double wide, const double (&at)[3], bool odd_) : odd(odd_) {
        memset(&component, 0, sizeof component); memset(&mesh, 0, sizeof mesh); memset(&body, 0, sizeof body); memset(&convex, 0, sizeof convex); memset(&level, 0, sizeof level); memset(&model, 0, sizeof model);
        const int n = (int)o.size(); struct Face { double x, y, z, w; }; std::vector<Face> faces;
        for (auto& p : o) for (double y : { -wide, wide }) points.push_back({{ (float)p.x, (float)y, (float)p.z }});
        for (int i = 0; i < n; ++i) {
            const Point2 a = o[i], b = o[(i + 1) % n]; const double dx = b.x - a.x, dz = b.z - a.z, l = std::hypot(dx, dz);
            edges.push_back({{ (float)(dx / l), 0, (float)(dz / l) }}); normals.push_back({{ (float)(-dz / l), 0, (float)(dx / l) }}); faces.push_back({ -dz / l, 0, dx / l, (-dz * a.x + dx * a.z) / l });
        }
        edges.push_back({{ 0, 1, 0 }}); normals.push_back({{ 0, 1, 0 }}); faces.push_back({ 0, 1, 0, wide }); faces.push_back({ 0, -1, 0, wide });
        for (int k = 0; k < 3; ++k) { lo[k] = hi[k] = points[0][k]; for (auto& p : points) { lo[k] = std::fmin(lo[k], p[k]); hi[k] = std::fmax(hi[k], p[k]); } }
        const int groups = ((int)points.size() + 3) / 4; lanes = (float(*)[4])_aligned_malloc(groups * 48, 16);
        for (int i = 0; i < groups * 4; ++i) for (int k = 0; k < 3; ++k) lanes[i / 4 * 3 + k][i % 4] = points[i < (int)points.size() ? i : 0][k];
        for (auto& f : faces) for (double v : { f.x, f.y, f.z, f.w }) planes.push_back((float)v);
        auto array = [](void* at, int off, const void* p, int count) { At<const void*>(at, off) = p; At<int>(at, off + 4) = At<int>(at, off + 8) = count; };
        array(&convex, 0, points.data(), (int)points.size()); array(&convex, 0xC, lanes, groups * 3); array(&convex, 0x18, points.data(), 3); array(&convex, 0x24, edges.data(), (int)edges.size());
        array(&convex, 0x30, normals.data(), (int)normals.size()); array(&convex, 0x3C, planes.data(), (int)faces.size());
        for (int k = 0; k < 3; ++k) { At<float>(&convex, 0x48 + 4 * k) = lo[k]; At<float>(&convex, 0x54 + 4 * k) = hi[k]; } At<int>(&convex, 0x60) = 1;
        array(&body, 0x48 + 0x24, &convex, 1); At<void*>(&body, 0x8C) = &g_physical;
        At<int>(&mesh, 0xC4) = At<int>(&mesh, 0xC8) = 1; At<void*>(&mesh, 0x8C) = &body;
        At<void*>(&component, 0x4C) = &g_owner[odd]; At<void*>(&component, 0x1D0) = &mesh; for (int i = 0; i < 4; ++i) At<float>(&component, 0x70 + 20 * i) = 1;
        for (int k = 0; k < 3; ++k) { At<float>(&component, 0xA0 + 4 * k) = (float)at[k]; At<float>(&component, 0x19C + 4 * k) = 1; } At<float>(&component, 0x198) = 1;
        At<int>(&component, 0x10C) = 0x3C; At<void*>(&component, 0x128) = &g_physical;
        for (int k = 0; k < 3; ++k) { lo[k] += (float)at[k]; hi[k] += (float)at[k]; }
        nodes.assign(faces.size() * 0x40, 0); hull.clear();
        for (int i = 0; i < (int)faces.size(); ++i) {
            char* c = nodes.data() + i * 0x40; const Face& f = faces[i]; At<float>(c, 0) = (float)f.x; At<float>(c, 4) = (float)f.y; At<float>(c, 8) = (float)f.z; At<float>(c, 12) = (float)(f.w + f.x * at[0] + f.y * at[1] + f.z * at[2]);
            At<int>(c, 0x20) = At<int>(c, 0x28) = At<int>(c, 0x2C) = -1; At<int>(c, 0x24) = i + 1 < (int)faces.size() ? i + 1 : -1; At<int>(c, 0x30) = i + 1 < (int)faces.size() ? -1 : 0; At<uint8_t>(c, 0x36) = 4; hull.push_back(i);
        }
        hull.push_back(-1); for (float v : { lo[0], lo[1], lo[2], hi[0], hi[1], hi[2] }) { int bits; memcpy(&bits, &v, 4); hull.push_back(bits); }
        At<void*>(&model, 0x40) = nodes.data(); At<int>(&model, 0x44) = (int)faces.size(); At<void*>(&model, 0x90) = hull.data(); At<int>(&model, 0x578) = 1; At<void*>(&level, 0x90) = &model;
    }
    ~Solid() { _aligned_free(lanes); }
    Solid(const Solid&) = delete;
};
static std::vector<Solid*> g_solids; static Kind g_kind; static std::vector<void*> g_near;

// The octree: every solid near the sweep answers for itself, with the game's own box sweep.
static Hit* __fastcall Octree(void*, void*, void*, const Vec* end, const Vec* start, const Vec* extent, unsigned flags, void*, void*) {
    static Hit hits[64]; int n = 0; if (g_kind == Bsp) return nullptr;
    for (Solid* s : g_solids) {
        bool near_ = true; for (int k = 0; k < 3; ++k) near_ &= std::fmin((*start)[k], (*end)[k]) - (*extent)[k] - 1 <= s->hi[k] && std::fmax((*start)[k], (*end)[k]) + (*extent)[k] + 1 >= s->lo[k];
        if (!near_) continue;
        CHECK(n < 64); Hit& h = hits[n]; memset(&h, 0, sizeof h); h.time = 1; h.item = -1; At<int>(&h, 0x40) = -1;
        if (g_kind == Mesh) { if (((int(__fastcall*)(void*, void*, Hit*, const Vec*, const Vec*, const Vec*, unsigned, int))0xDBAEF0)(&s->component, nullptr, &h, end, start, extent, flags, 0)) continue; }
        else {                                                              // the same solid, but with the longer pull back of a mesh that collides by its triangles
            float scale[3] = { 1, 1, 1 };
            if (((int(__fastcall*)(void*, void*, Hit*, const void*, const void*, const Vec*, const Vec*, const Vec*, int, int))0xDD3A30)(&s->body.b[0x48], nullptr, &h, &s->component.b[0x70], scale, end, start, extent, 0, 0)) continue;
            double d = 0; for (int k = 0; k < 3; ++k) d += ((double)(*end)[k] - (*start)[k]) * ((*end)[k] - (*start)[k]); d = std::sqrt(d);
            h.time = (float)std::fmin(1, std::fmax(0, h.time - std::fmin(4 / d, std::fmax(0.1, 0.1 / d)))); h.actor = &g_owner[s->odd]; h.component = &s->component;
        }
        if (n) hits[n - 1].next = &h; ++n;
    }
    return n ? hits : nullptr;
}
static void Near() {                                                        // BSP: the solids around the pawn, one level each
    g_near.clear(); Vec p = At<Vec>(&g_pawn, 0xE8); for (Solid* s : g_solids) if (g_kind == Bsp && p[0] + 200 > s->lo[0] && p[0] - 200 < s->hi[0]) g_near.push_back(&s->level);
    At<void*>(&g_world, 0x44) = g_near.data(); At<int>(&g_world, 0x48) = (int)g_near.size();
}

// ---- grounds
struct Ground { std::string name; double heading; double (*height)(double, double); double size, step; bool blocks, check; const char* like; double limit = 1; };      // like: the ground whose original result counts, when the original is a lottery on this one
static double Flat(double, double) { return 0; }
static double Ramp(double x, double tangent) { return x < 100 ? 0 : (x - 100) * tangent; }
static double Wave(double x, double high) { return high * std::sin(x * 6.283185307179586 / 200); }
static double Curb(double x, double high) { return std::fmod(x + 3000, 300) >= 150 ? high : 0; }                    // 150 long, up and down again
static double Ridge(double x, double high) { return std::fmod(x + 3000, 200) >= 190 ? high : 0; }                   // 10 long
static double Hump(double x, double high) { const double u = std::fmod(x + 3000, 250); return u < 40 ? high * (1 - std::abs(u - 20) / 20) : 0; }     // a roof, 40 long
static double Seam(double x, double high) { return ((int)((x + 12800) / 128) & 1) ? high : 0; }
static double Stairs(double x, double high) { return x < 100 ? 0 : (int)((x - 100) / 30 + 1) * high; }                   // 30 deep
// Edges a stock tick (10 units) mostly steps over and a short one always lands on: curbs of 16 with a 45 degree edge, pipes, and lips of 50 degrees
static double Bevel(double x, double wide) { const double u = std::fmod(x + 3000, 300); return u >= 150 ? 16 - std::fmax(0, std::fmax(wide - (u - 150), wide - (300 - u))) : 0; }
static double Pipe(double x, double r) { const double u = std::fmod(x + 3000, 300) - 200; return std::abs(u) < r ? r + std::sqrt(r * r - u * u) : 0; }
static double Block(double x, double r) { const double u = std::fmod(x + 3000, 300) - 200; return std::abs(u) < r ? 2 * r : 0; }
static double Lip(double x, double high) { const double u = std::fmod(x + 3000, 300), w = high / 1.19175; return u < 150 ? 0 : std::fmin(high, std::fmin(u - 150, 300 - u) / w * high); }
static double Wall_(double x, double high) { return x < 400 ? 0 : high ? high : 300; }
static std::vector<Ground> Grounds() {
    std::vector<Ground> g; auto rad = [](double d) { return std::tan(d * 3.14159265358979 / 180); }; char s[64];
    g.push_back({ "flat", 0, Flat, 0, 200, false, true });
    for (double d : { 5., 10., 15., 25., 35. }) { sprintf(s, "ramp up %.0f", d); g.push_back({ s, 0, Ramp, rad(d), 1000, false, d == 10 || d == 25 }); }
    for (double d : { 5., 10., 15., 25., 35. }) { sprintf(s, "ramp down %.0f", d); g.push_back({ s, 0, Ramp, -rad(d), 1000, false, d == 25 }); }
    g.push_back({ "ramp up 15 across 45", 45, Ramp, rad(15), 1000, false, true }); g.push_back({ "ramp up 25 across 45", 45, Ramp, rad(25), 1000, false, false }); g.push_back({ "ramp down 25 across 45", 45, Ramp, -rad(25), 1000, false, false });
    g.push_back({ "wave 3 high", 0, Wave, 3, 12.5, false, false }); g.push_back({ "wave 6 high", 0, Wave, 6, 12.5, false, true }); g.push_back({ "wave 12 high", 0, Wave, 12, 12.5, false, true });
    for (double h : { 0.5, 1. }) { sprintf(s, "seams %.1f", h); g.push_back({ s, 0, Seam, h, 128, true, h == 1 }); }
    for (double h : { 2., 5., 15., 30. }) { sprintf(s, "curbs %.0f", h); g.push_back({ s, 0, Curb, h, 150, true, h != 2 && h != 30 }); }
    g.push_back({ "curbs 5 across 30", 30, Curb, 5, 150, true, true }); g.push_back({ "curbs 15 across 60", 60, Curb, 15, 150, true, false });
    g.push_back({ "ridges 5", 0, Ridge, 5, 10, true, true }); g.push_back({ "humps 4", 0, Hump, 4, 10, false, false }); g.push_back({ "bumps 4", 0, Ridge, 4, 10, true, true }); g.push_back({ "humps 8", 0, Hump, 8, 10, false, true });
    g.push_back({ "stairs up 15", 0, Stairs, 15, 30, true, true }); g.push_back({ "stairs down 15", 0, Stairs, -15, 30, true, true });
    g.push_back({ "blocks 5", 0, Block, 5, 5, true, false }); g.push_back({ "curbs 15 across 30", 30, Curb, 15, 150, true, false });
    g.push_back({ "bevelled curbs 1", 0, Bevel, 1, 0, false, true, "curbs 15" }); g.push_back({ "bevelled curbs 4", 0, Bevel, 4, 0, false, true, "curbs 15" }); g.push_back({ "bevels 1 across 30", 30, Bevel, 1, 0, false, false, "curbs 15 across 30" });
    g.push_back({ "pipes 3", 0, Pipe, 3, 0, false, false, "blocks 5" }); g.push_back({ "pipes 5", 0, Pipe, 5, 0, false, true, "blocks 5" }); g.push_back({ "lips 3 high", 0, Lip, 3, 0, false, true, "flat" });
    g.push_back({ "wall at 60", 60, Wall_, 0, 100, true, true, nullptr, 2 }); g.push_back({ "wall at 30", 30, Wall_, 0, 100, true, false }); g.push_back({ "curb too high", 0, Wall_, 40.2, 100, true, false }); g.push_back({ "curb too high across 20", 20, Wall_, 40.2, 100, true, false });
    return g;
}
static void Build(const Ground& g, const double (&at)[3]) {
    for (Solid* s : g_solids) delete s; g_solids.clear(); const double deep = 300; std::vector<Point2> top;
    auto add = [&](double a, double b, double ha, double hb) { const double floor_ = std::fmin(ha, hb) - deep; g_solids.push_back(new Solid({ { a, floor_ }, { a, ha }, { b, hb }, { b, floor_ } }, 4000, at, false)); };
    if (g.height == Ramp) { add(-1000, 100, 0, 0); for (double x = 100; x < 4000; x += 1000) add(x, x + 1000, g.height(x, g.size), g.height(x + 1000, g.size)); return; }
    auto solid = [&](std::vector<Point2> o) { g_solids.push_back(new Solid(o, 4000, at, false)); }; const double w = g.size;
    if (g.height == Bevel || g.height == Pipe || g.height == Lip) {
        add(-1000, 4300, 0, 0);
        for (double x = -900; x < 4000; x += 300) {
            if (g.height == Bevel) solid({ { x + 150, -300 }, { x + 150, 16 - w }, { x + 150 + w, 16 }, { x + 300 - w, 16 }, { x + 300, 16 - w }, { x + 300, -300 } });
            else if (g.height == Lip) solid({ { x + 150, -1 }, { x + 150, 0 }, { x + 150 + w / 1.19175, w }, { x + 300 - w / 1.19175, w }, { x + 300, 0 }, { x + 300, -1 } });
            else { std::vector<Point2> o; for (int i = 0; i < 8; ++i) { const double a = -(i + 0.5) * 0.7853981633974483; o.push_back({ x + 200 + w * std::cos(a), w + w * std::sin(a) }); } solid(o); }
        }
        return;
    }
    double from = g.height == Stairs ? -1010 : -1000;
    for (double x = from + g.step; x <= 4000; x += g.step) {
        if (g.blocks) { if (x < 4000 && g.height(x + g.step / 2, g.size) == g.height(x - g.step / 2, g.size)) continue; const double h = g.height(x - g.step / 2, g.size); add(from, x, h, h); }
        else add(from, x, g.height(from, g.size), g.height(x, g.size));
        from = x;
    }
}

// ---- what every sweep really did, by the place that asked for it
enum Site { AtFirst, AtUp, AtOver, AtDown, AtSlide, AtFloor };              // told apart by what is asked, so a fix may sit in front of any of them
static const char* kSites[] = { "first", "up", "over", "down", "slide", "floor" };
struct Tally { int ticks, hit, skipped, derived; double pushed, stopped, round, step, ours; };      // speed lost, units per second, in the ticks that take the speed from the position
static Tally g_tally; static double g_dir[2]; static bool g_trace, g_every; static double g_pushedNow, g_roundNow; static int g_hitsNow;
static Move g_moveActor; static Vec g_wanted; static double g_asked; static bool g_askedNow;
static void __fastcall Speed_(void* p, void* edx, float* dir, float dt, float most, float friction, int a, int b, int c) {
    ((void(__fastcall*)(void*, void*, float*, float, float, float, int, int, int))0x12B3050)(p, edx, dir, dt, most, friction, a, b, c); g_wanted = At<Vec>(p, 0x100);
}
static int __fastcall Watch(void* world, void* edx, void* p, Vec* delta, void* rot, unsigned flags, void* hit) {
    const Vec was = At<Vec>(p, 0xE8), want = *delta; const int r = g_moveActor(world, edx, p, delta, rot, flags, hit); static int last;
    const int s = last = want[2] > 30 ? AtUp : want[2] < -30 ? AtDown : !want[0] && !want[1] ? AtFloor : !g_askedNow && last != AtUp ? AtFirst : last == AtUp ? AtOver : AtSlide;
    const float time = ((Hit*)hit)->time; const Vec now = At<Vec>(p, 0xE8); double got = 0, asked = 0; for (int i = 0; i < 2; ++i) { got += ((double)now[i] - was[i]) * g_dir[i]; asked += (double)want[i] * g_dir[i]; }
    if (time < 1 && s != AtFloor && s != AtDown) ++g_hitsNow; if (!g_askedNow && (s == AtFirst || s == AtOver)) { g_askedNow = true; g_asked = asked; g_tally.skipped += s == AtOver; }
    g_roundNow += asked * time - got; if (s == AtUp) g_pushedNow -= asked * time;
    if (g_trace && (g_every || g_hitsNow)) { const Hit* h = (Hit*)hit; printf("    %-5s asked %8.4f %8.4f %8.4f time %.4f normal %5.2f %5.2f %5.2f got %8.4f x %.4f z %.4f\n", kSites[s], want[0], want[1], want[2], time, h->normal[0], h->normal[1], h->normal[2], got, now[0], now[2]); }
    return r;
}

static std::vector<float> g_curve;
static void Setup() {
    game::Load();
    float* sine = (float*)0x2028088; for (int i = 0; i < 16384; ++i) sine[i] = (float)std::sin(i * 6.283185307179586 / 16384);
    At<void*>((void*)0x1A8B5E8, 0) = (void*)qsort; At<void*>((void*)0x1A8B79C, 0) = (void*)(double(__cdecl*)(double))floor; At<void*>((void*)0x1A8B798, 0) = (void*)(double(__cdecl*)(double))ceil;
    At<void*>((void*)0x1A8B7A4, 0) = (void*)_CIpow; At<void*>((void*)0x1A8B794, 0) = (void*)_CIfmod; At<void*>((void*)0x1A8BC4C, 0) = (void*)Inverse;
    for (uintptr_t a : { 0x1FFCF3C, 0x1FFC398, 0x205678C, 0x205694C }) *(void**)a = a == 0x1FFCF3C ? g_class[0] : g_class[1];            // classes: cylinder, everything else
    static Blob<0x40000> stack; *(char**)0x20186E0 = stack.b; *(char**)0x20186E4 = stack.b + sizeof stack.b;                            // the engine's scratch memory
    Table(g_pawnTable, 0x140); Table(g_otherTable, 0x140); Table(g_cylinderTable, 0x140); Table(g_controllerTable, 0x140); Table(g_moveTable, 0x140); Table(g_hashTable, 8);
    auto put = [](void** t, int at, const void* f) { t[at / 4] = (void*)f; }; void** v = g_pawnTable;
    for (void** t : { g_pawnTable, g_controllerTable, g_otherTable, g_moveTable }) put(t, 0xF4, (void*)None3); put(v, 0x114, (void*)Attach); put(v, 0x134, (void*)Gravity); put(v, 0x150, (void*)Zero); put(v, 0x1A4, (void*)None3); put(v, 0x1A8, (void*)None2); put(v, 0x1AC, (void*)SetBase); put(v, 0x1CC, (void*)None2); put(v, 0x1E0, (void*)SetPhysics);
    put(v, 0x1F0, (void*)HitWall); put(v, 0x410, (void*)Speed_); put(v, 0x1F8, (void*)None2); put(v, 0x244, (void*)None); for (auto [at, f] : { std::pair{0x1FC, 0x12BEF70}, {0x210, 0x12B7860}, {0x3E8, 0x12B0960}, {0x420, 0x12B4870}, {0x424, 0x12BA050}, {0x428, 0x12BA240}, {0x490, 0x12C3790}, {0x150, 0xF2DF90} }) put(v, at, (void*)(uintptr_t)f);
    put(g_cylinderTable, 0x134, (void*)One); put(g_controllerTable, 0x2C4, (void*)One); put(g_controllerTable, 0x37C, (void*)Zero); put(g_controllerTable, 0x3B4, (void*)None1); put(g_moveTable, 0x120, (void*)Whole); put(g_hashTable, 0x10, (void*)Octree);
    static void* hash = g_hashTable; static void* actors[] = { &g_worldInfo }; *(void**)0x1FFBCA4 = &g_world; At<void*>(&g_world, 0x11C) = &hash; At<void*>(&g_world, 0x50) = &g_persistent; At<void*>(&g_persistent, 0x3C) = actors; At<int>(&g_persistent, 0x40) = 1;
    for (char* a : { g_owner[0].b, g_owner[1].b, g_worldInfo.b }) { At<void*>(a, 0) = g_otherTable; At<unsigned>(a, 0x3C) = 0x408; At<unsigned>(a, 0x40) = 0xC0000000; At<unsigned>(a, 0x44) = 2; At<void*>(a, 0x34) = g_class[2]; for (int i = 0; i < 4; ++i) At<float>(a, 0x154 + 4 * i) = 1; }
    At<float>(&g_volume, 0x20C) = 8; At<void*>(&g_cylinder, 0) = g_cylinderTable; At<void*>(&g_cylinder, 0x34) = g_class[0]; At<float>(&g_cylinder, 0x1BC) = 90; At<float>(&g_cylinder, 0x1C0) = 30; At<int>(&g_cylinder, 0x10C) = 0x3C;
    At<void*>(&g_player, 0) = g_controllerTable; At<float>(&g_player, 0x1DC) = -1; At<void*>(&g_move, 0) = g_moveTable; At<float>(&g_move, 0x44) = At<float>(&g_move, 0x48) = 1;
    g_curve = {}; const float accel[] = { 1000, 1000, 1000, 1000, 1000, 674.839f, 200, 200, 52, 44.615f, 0 }; for (int i = 0; i < 11; ++i) for (float x : { 72.f * i, accel[i], 0.f, 0.f, 0.f }) g_curve.push_back(x);
    void* t = nullptr; const bool ok = ub::HookFn(0xC12050, (void*)Watch, &t, "\x55\x8B\xEC\x83\xE4\xF0", 6, "watch"); CHECK(ok); g_moveActor = (Move)t; g_patches.clear();
    game::Jump(0xEEDBF0, (void*)SetLocation);
    CHECK(Early()); Ours(false);
}

struct Result { double distance, speed; Tally t; bool fell; double best, bestSpeed; };
static double g_back;                                                       // the longest way back from the wall within one tick
static double g_hang;                                                       // seconds that the pawn hung more than 20 units above where it began
static Result Run_(const Ground& g, Kind kind, const double (&at)[3], int hz, bool ours, double phase, double seconds, double speed = 600) {
    static void* moves[0x100]; for (auto& m : moves) m = &g_move; memset(&g_pawn, 0, sizeof g_pawn); void* p = &g_pawn; static unsigned serial; Ours(ours); g_kind = kind; g_tally = {};
    At<void*>(p, 0) = g_pawnTable; At<unsigned>(p, 4) = ++serial; At<unsigned>(p, 0x40) = 0xC0100000; At<unsigned>(p, 0x44) = 2; At<uint8_t>(p, 0x68) = 1; At<void*>(p, 0x9C) = &g_worldInfo; At<void*>(p, 0xE4) = &g_volume; At<void*>(p, 0x170) = At<void*>(p, 0x368) = &g_cylinder;
    At<float>(p, 0x1C0) = 35; At<float>(p, 0x1C8) = 0.71f; At<void*>(p, 0x1CC) = &g_player; At<unsigned>(p, 0x1E0) = 0x400600; At<float>(p, 0x208) = At<float>(p, 0x20C) = 1; At<float>(p, 0x264) = 720; At<float>(p, 0x274) = 6144; At<Vec>(p, 0x2A0) = {{0, 0, 1}};
    At<float>(p, 0x4E8) = 1; At<uint8_t>(p, 0x4FE) = 1; At<void*>(p, 0x5FC) = moves; At<int>(p, 0x600) = 0x100; const float tuning[] = { 400, 10, 10, 7, 30, 3, 0.5f, 10 }; memcpy(&At<float>(p, 0x6B4), tuning, sizeof tuning); At<void*>(p, 0x6D4) = At<void*>(p, 0x6E4) = g_curve.data(); At<int>(p, 0x6D8) = At<int>(p, 0x6E8) = 11;
    const float slope[] = { 1.1f, 0.8f, 0.4f, 2, 5, 1.8f, 0.5f }; memcpy(&At<float>(p, 0x6F8), slope, sizeof slope);
    const int yaw = (int)std::lround(g.heading * 65536 / 360); At<int>(p, 0xF8) = yaw; g_dir[0] = std::cos(yaw * 6.283185307179586 / 65536); g_dir[1] = std::sin(yaw * 6.283185307179586 / 65536);
    const float x = (float)(at[0] + phase); double high = -1e9; for (double u = -30; u <= 30; u += 0.5) high = std::fmax(high, g.height(phase + u, g.size)); At<Vec>(p, 0xE8) = {{ x, (float)at[1], (float)(at[2] + high + 93.2) }}; Bounds();
    At<Vec>(p, 0x100) = {{ (float)(speed * g_dir[0]), (float)(speed * g_dir[1]), 0 }};
    const float dt = 1.f / hz; const int ticks = (int)std::lround(seconds * hz); auto along = [&](const Vec& v) { return v[0] * g_dir[0] + v[1] * g_dir[1]; }; const Vec start = At<Vec>(p, 0xE8); auto far_ = [&](const Vec& v) { return ((double)v[0] - start[0]) * g_dir[0] + ((double)v[1] - start[1]) * g_dir[1]; };
    g_hang = g_back = 0; for (int i = 0; i < ticks; ++i) {
        const double wasX = At<Vec>(p, 0xE8)[0]; const struct Back { void* p; double was; ~Back() { g_back = std::fmax(g_back, was - At<Vec>(p, 0xE8)[0]); } } backwards{ p, wasX };
        if (At<Vec>(p, 0xE8)[2] > start[2] + 20) g_hang += dt;
        if (ours) PreTick(dt); Near(); Vec a; ((Vec*(__fastcall*)(void*, void*, Vec*, float, float, int, float))0x12BD920)(p, nullptr, &a, 1, 0, 0, dt); At<Vec>(p, 0x10C) = a;
        const double was = far_(At<Vec>(p, 0xE8)); g_pushedNow = g_roundNow = g_asked = 0; g_hitsNow = 0; g_askedNow = false; g_wanted = {};
        ((void(__fastcall*)(void*, void*, float, int))0x12B0960)(p, nullptr, dt, 0);
        if (At<uint8_t>(p, 0x68) != 1) { if (g_trace) printf("left the ground at %.1f\n", far_(At<Vec>(p, 0xE8))); At<uint8_t>(p, 0x68) = 1; return { far_(At<Vec>(p, 0xE8)), along(At<Vec>(p, 0x100)), g_tally, true, 0, 0 }; }
        const double moved = far_(At<Vec>(p, 0xE8)) - was, now = along(At<Vec>(p, 0x100)), wanted = along(g_wanted), byPlace = moved / dt; Tally& t = g_tally; ++t.ticks; t.hit += g_hitsNow > 0;
        if (!ours || std::abs(now - wanted) > 1e-3) { ++t.derived; t.pushed += g_pushedNow / dt; t.round += g_roundNow / dt; t.stopped += (g_asked - moved - g_pushedNow - g_roundNow) / dt; t.step += wanted - g_asked / dt; t.ours += byPlace - now; }
        if (g_trace && (g_every || g_hitsNow)) printf("tick %d at %.3f z %.3f: wanted speed %.3f, moved with %.3f, by place %.3f, kept %.3f\n", i, was, At<Vec>(p, 0xE8)[2] - at[2] - 90, wanted, g_asked / dt, byPlace, now);
    }
    return { far_(At<Vec>(p, 0xE8)), along(At<Vec>(p, 0x100)), g_tally, false, 0, 0 };
}
// The mean of several starts, so that it does not matter where a tick happens to fall on an edge. A start of the original that begins to fall is
// left out: this test only knows walking. Ours must never fall where the original can stay on the ground.
static Result Mean(const Ground& g, Kind kind, const double (&at)[3], int hz, bool ours, int starts, double seconds) {
    Result r{}; std::vector<Result> all; for (int i = 0; i < starts; ++i) all.push_back(Run_(g, kind, at, hz, ours, i * 11.6 * 7 / starts - 100, seconds));
    int kept = 0; for (auto& o : all) kept += !o.fell; r.fell = kept < starts;
    for (const Result& o : all) {
        if (!o.fell) { r.distance += o.distance / kept; r.speed += o.speed / kept; r.best = std::fmax(r.best, o.distance); r.bestSpeed = std::fmax(r.bestSpeed, o.speed); }
        Tally& t = r.t; const Tally& q = o.t; t.ticks += q.ticks; t.hit += q.hit; t.skipped += q.skipped; t.derived += q.derived; t.pushed += q.pushed / starts; t.stopped += q.stopped / starts; t.round += q.round / starts; t.step += q.step / starts; t.ours += q.ours / starts;
    }
    return r;
}
// After a step the view eases from the old height to the new one (0x12BA2E0): the same way down at any rate
static int Easing() {
    static Blob<0x200> body; int bad = 0; double ref[3] = {}; At<void*>(&g_pawn, 0x5D8) = &body; At<void*>(&g_pawn, 0x5DC) = nullptr; At<float>(&g_pawn, 0x5D4) = 3;
    for (bool ours : { false, true }) for (int hz : { 62, 144, 500, 1000, 2000 }) {
        Ours(ours); At<float>(&body, 0x188) = 3 - 24; double at[3] = {}; int k = 0; const double marks[] = { 12, 4, 0.5 };
        for (int i = 1; i < hz && k < 3; ++i) { ((void(__fastcall*)(void*, void*, float))0x12BA2E0)(&g_pawn, nullptr, 1.f / hz); while (k < 3 && 3 - At<float>(&body, 0x188) <= marks[k]) at[k++] = 1000. * i / hz; }
        const bool ref_ = !ours && hz == 62; if (ref_) memcpy(ref, at, sizeof ref); bool ok = true; for (int i = 0; i < 3; ++i) ok &= std::abs(at[i] - ref[i]) <= 1000. / 62 + 0.1;
        printf("view after a step of 24, %-8s %5d Hz: 12 left after %3.0f ms, 4 after %3.0f, 0.5 after %3.0f%s\n", ours ? "ours" : "original", hz, at[0], at[1], at[2], ok || !ours ? "" : "  <<"); bad += ours && !ok;
    }
    Ours(false); At<void*>(&g_pawn, 0x5D8) = nullptr; return bad;
}
// Running into a wall and pushing on: nobody gets through, into or up it, nobody hangs in the air or begins to fall, and nobody drifts along it
// faster than the original. The same at a curb of 40.2, just too high to step onto. Only short, but from many places: what goes wrong here depends
// on where rounding leaves the pawn in front of the wall.
static int Walls(int kind, int place, const double (&at)[3], bool all) {
    int bad = 0; const int starts = all ? 24 : 6; printf("\n%s, ground at %.0f units: into a wall and pushing on for 1.5 s, worst of %d starts\n", kKinds[kind], at[0], starts);
    for (double high : { 0., 40.2 }) for (double turn : { 0., 0.5, 2., 5., 12., 20., 40., 60., 70. }) {
        if (high && turn != 0 && turn != 20) continue;
        const Ground g{ "wall", turn, Wall_, high, 100, true, true, nullptr }; Build(g, at); double most = 0, mean = 0, limit = 370 + 1e-3 + 3e-7 * at[0], air = 0.02;
        for (int hz : { 62, 144, 240, 300, 360, 500, 600, 1000, 2000 }) {
            const bool ours = hz != 62; double deep = 0, flow = 0, along = 0, hang = 0, back = 0; int fell = 0;
            for (int i = 0; i < starts; ++i) {
                const Result o = Run_(g, (Kind)kind, at, hz, ours, 330 + i * 0.61, 1.5, 600); const Vec b = At<Vec>(&g_pawn, 0xE8); fell += o.fell; hang = std::fmax(hang, g_hang); back = std::fmax(back, g_back);
                deep = std::fmax(deep, b[0] - at[0]); const double v = std::abs(At<float>(&g_pawn, 0x104)); flow = std::fmax(flow, v); along += std::abs(b[1] - at[1]) / starts;
            }
            if (hz == 62) most = flow, mean = along;
            if (hz == 62 && high && kind == Triangles) limit = deep + 1, air = hang + 0.02;            // on a triangle mesh the original climbs it, too
            const bool ok = deep < limit && !fell && hang < air && back < 0.35 && (turn < 30 ? flow <= most * 1.25 + 12 && along <= mean * 1.1 + 3 : std::abs(along / mean - 1) < 0.07); bad += !ok;
            if (!ok || hz == 62 || all) printf("  %4.0f high %4.1f degrees %5d Hz: stops at %7.2f, %6.1f along, %5.1f per second at most, back %.2f, hangs %3.0f ms, falls %d%s\n", high ? high : 300, turn, hz, deep, along, flow, back, hang * 1000, fell, ok ? "" : "  <<");
        }
    }
    return bad;
}
int main(int argc, char** argv) {
    Setup(); const auto grounds = Grounds(); const int rates[] = { 30, 62, 144, 500, 1000, 2000 }; const double places[][3] = { { 0, 0, 0 }, { 20000, 20000, 2000 }, { 60000, 60000, 6000 } };
    if (argc > 1 && !strcmp(argv[1], "trace")) { g_trace = true; g_every = argc > 8 && atoi(argv[8]); for (auto& g : grounds) if (g.name == argv[2]) { Build(g, places[atoi(argv[5])]); const Result r = Run_(g, (Kind)atoi(argv[4]), places[atoi(argv[5])], atoi(argv[3]), !strcmp(argv[6], "ours"), argc > 9 ? atof(argv[9]) : -100, argc > 7 ? atof(argv[7]) : 1); printf("distance %.2f speed %.2f\n", r.distance, r.speed); } return 0; }
    const bool all = argc > 1 && !strcmp(argv[1], "all"); const int starts = 8; const double seconds = 4; int bad = 0, checked = 0;
    for (int kind = 0; kind < 3; ++kind) for (int place = 0; place < 3; ++place) {
        if (all ? (argc > 2 && atoi(argv[2]) != kind) || (argc > 3 && atoi(argv[3]) != place) : kind == Triangles || place != 1) continue;
        printf("\n%s, ground at %.0f units: distance in %.0f s and speed at the end, mean of %d starts\n%-24s %5s %17s %17s   ours against 62\n", kKinds[kind], places[place][0], seconds, starts, "ground", "rate", "original", "ours");
        for (auto& g : grounds) {
            if (!all && !g.check) continue;
            const Ground* like = &g; if (g.like) for (auto& o : grounds) if (o.name == g.like) like = &o;
            Build(*like, places[place]); const Result ref = Mean(*like, (Kind)kind, places[place], 62, false, starts, seconds); if (g.like) Build(g, places[place]);
            for (int hz : rates) {
                const Result a = hz == 62 && !g.like ? ref : all || hz == 62 ? Mean(g, (Kind)kind, places[place], hz, false, starts, seconds) : Result{}, b = Mean(g, (Kind)kind, places[place], hz, true, starts, seconds);
                const double d = (b.distance / ref.distance - 1) * 100, s = (b.speed / ref.speed - 1) * 100; 
                // Distance within 1 % (2 along a wall), the speed at the very end within 2.5 %. 30 Hz is shown only: there a tick is longer than the original's.
                // At 62 Hz the original runs as it is, so an edge with a lottery cannot fail there.
                const bool counts = hz > 62 || (hz == 62 && !g.like), ok = std::abs(d) <= g.limit && std::abs(s) <= 2.5 && !(b.fell && hz > 62); if (counts) { ++checked; bad += !ok; }
                printf("%-24s %5d ", g.name.c_str(), hz); if (all || hz == 62) printf("%8.1f %8.1f ", a.distance, a.speed); else printf("%18s", ""); printf("%8.1f %8.1f %+7.2f%% %+7.2f%%%s\n", b.distance, b.speed, d, s, ok ? "" : !counts ? "  not counted" : b.fell ? "  << fell" : "  <<");
                if (all) for (const Result* r : { &a, &b }) { const Tally& t = r->t; printf("  %-8s ticks %6d hit %5d no first sweep %6d speed from place %6d | speed lost: pushed back %9.1f stopped %9.1f rounding %9.1f mean step %9.1f our wall code %9.1f\n", r == &a ? "original" : "ours", t.ticks / starts, t.hit / starts, t.skipped / starts, t.derived / starts, t.pushed, t.stopped, t.round, t.step, t.ours); }
            }
        }
    }
    for (int kind = 0; kind < 3; ++kind) for (int place = 0; place < 3; ++place) if (all ? !((argc > 2 && atoi(argv[2]) != kind) || (argc > 3 && atoi(argv[3]) != place)) : kind != Triangles) bad += Walls(kind, place, places[place], all);
    printf("\n%d checks, %d not like the original at 62\n", checked, bad); return bad + Easing() ? 1 : 0;
}
