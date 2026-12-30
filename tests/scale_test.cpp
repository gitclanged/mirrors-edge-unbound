// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
// Original rectangle helpers in a private test image. No game or graphics device.
#include "game_image.h"
#include "../src/render/scene_targets.cpp"
#include "../src/render/scale.cpp"

namespace ub {
void* FindObject(const char*, const char*) { return nullptr; }
bool IsA(const void* obj, const void* cls) { return obj == cls; }
}

namespace {
using StockScale = void(__thiscall*)(void*, int*, int*, int*, int*);

Rect Stock(Rect r, float percent) {
    Global<float>(0x1FFA890) = percent;
    ((StockScale)0xB31C70)((void*)0x1FFA718, &r.x, &r.y, &r.w, &r.h);
    return r;
}
Rect Inverse(Rect r) {
    Rect dst{};
    Destination((void*)0x1FFA718, nullptr, &dst.x, &dst.y, &dst.w, &dst.h,
                float(r.x), float(r.y), float(r.w), float(r.h));
    return dst;
}

constexpr Rect modes[] = {{0,0,2560,1440}, {0,0,1920,1080}, {0,0,3440,1440}, {0,0,1280,720}};
void Rectangles() {
    CHECK(Early() && !installed && !fps && fixedPercent == 100);
    CHECK(Compatible());
    Global<unsigned char>(0xCE762A) ^= 1;
    CHECK(!Compatible());
    Global<unsigned char>(0xCE762A) ^= 1;
    Global<int>(0x1FFA894) = 1;
    int misses = 0;
    for (Rect r : modes) {
        Ladder l = Sizes(r, 67);
        CHECK(l.Scene(l.units) == r);
        CHECK(l.floor * 100 >= l.units * 67 && (l.floor - l.stride) * 100 < l.units * 67);
        for (int i = l.units; ; i = std::max(i - l.stride, l.floor)) {
            Rect s = l.Scene(i);
            CHECK(s.w * r.h == r.w * s.h && s.w >= 100 && s.h >= 100);
            CHECK(s.w % 4 == 0 && s.h % 4 == 0);
            CHECK(s.x == (r.w - s.w) / 2 && s.y == (r.h - s.h) / 2);
            if (i == l.floor) break;
        }
        for (float percent : {67.f, 70.f, 75.f, 80.f, 85.f, 92.5f, 100.f}) {
            Rect stock = Stock(r, percent);
            float fraction = percent * .01f;
            CHECK(stock.w == int(r.w * fraction) && stock.h == int(r.h * fraction));
            CHECK(stock.x == (r.w - stock.w) / 2 && stock.y == (r.h - stock.h) / 2);
            Rect old = Inverse(stock);
            if (!(old == r)) ++misses;
            if (r == modes[0] && percent == 80) {
                CHECK(stock.w == 2047 && stock.h == 1151 && old.w == 2558 && old.h == 1438);
            }
            int size = Sizes(r, 0).Fixed(percent);
            Rect scene = l.Scene(size);
            CHECK(scene.w * r.h == scene.h * r.w);
            if (percent == 75) CHECK(stock == scene);
            if (percent == 80) CHECK(scene.w * 5 == r.w * 4 && scene.h * 5 == r.h * 4);
            drawing = {l, size, 1};
            activeView = &stock;
            Global<float>(0x1FFA890) = 100;
            CHECK(Inverse(scene) == r);
            activeView = nullptr;
        }
    }
    CHECK(misses > 0);
    CHECK(Sizes({0,0,101,101}, 1).floor >= 100);
    CHECK(Sizes({0,0,1921,1080}, 1).floor == 1); // no smaller exact aspect
    printf("28 original round trips, %d with rounding loss. All saved destinations exact.\n", misses);
}

int __fastcall Width(void*, void*) { return 2560; }
int __fastcall Height(void*, void*) { return 1440; }
void* __fastcall Scene(void* self, void*) { return self; }
alignas(16) char rendererImage[0x110];
void __cdecl Construct(void*, void* family) {
    using Constructor = void*(__thiscall*)(void*, void*, void*, void*, int, int);
    float matrix[16]{};
    CHECK(((Constructor)0xCE7AB0)(rendererImage, family, nullptr, matrix, 0, 0) == rendererImage);
}

void Renderer() {
    // Run the real renderer and view constructors on a synthetic gameplay family.
    // Skip the canvas flush, command enqueue and graphics calls.
    game::Jump(0xCE8160, (void*)Construct);
    game::Call(0xCE7C1E, (void*)Copy);
    void* sceneVT[23]{};
    sceneVT[22] = (void*)Scene;
    void* scene = sceneVT;
    void* targetVT[] = {nullptr, nullptr, (void*)Width, (void*)Height};
    void* target = targetVT;
    char world[0x60]{}, level[0x54]{}, info[0xD00]{}, engine[0x460]{}, player[0x48]{}, pc[0x310]{};
    void *actors[] = {info}, *players[] = {player};
    Global<void*>(0x1FFBCA4) = world;
    Global<void*>(0x1FF8B20) = engine;
    At<void*>(world, 0x40) = &scene;
    At<void*>(world, 0x50) = level;
    At<void*>(level, 0x3C) = actors;
    At<int>(level, 0x40) = 1;
    At<unsigned>(info, 0x1D0) = 0x200;
    At<float>(info, 0xC34) = 5;
    At<void*>(engine, 0x2BC) = players;
    At<int>(engine, 0x2C0) = 1;
    At<void*>(player, 0x40) = pc;
    At<void*>(pc, 0x1C0) = playerClass = pc;
    Global<int>(0x1FFCC1C) = 2560;
    Global<int>(0x1FFCC20) = 1440;
    alignas(16) char source[0x250]{}, state[0x100]{}, family[0x40]{}, canvas[0x40]{};
    void* views[] = {source};
    At<void*>(family, 0) = views;
    At<int>(family, 4) = At<int>(family, 8) = At<int>(family, 0x38) = 1;
    At<void*>(family, 0xC) = &target;
    At<void*>(family, 0x10) = &scene;
    At<unsigned>(family, 0x14) = 0x13003202;
    At<float>(family, 0x20) = .01f;
    At<void*>(source, 0) = family;
    At<void*>(source, 4) = state;
    At<float>(source, 0x90) = At<float>(source, 0xA4) = 1;
    SetRectangle(source, modes[0]);
    Rect r{};
    CHECK(MainView(canvas, family, r) == source && r == modes[0]);
    for (auto field : {&At<int>(family, 4), &At<int>(family, 0x38), &At<int>(info, 0x1D0),
                       &At<int>(pc, 0x1C0), &At<int>(source, 4)}) {
        int saved = *field;
        *field = 0;
        CHECK(!MainView(canvas, family, r));
        *field = saved;
    }
    At<void*>(info, 0xC54) = pc;
    CHECK(!MainView(canvas, family, r));
    At<void*>(info, 0xC54) = nullptr;
    At<int>(family, 4) = 2;
    CHECK(!MainView(canvas, family, r));
    At<int>(family, 4) = 1;
    char part[0x80]{};
    void* parts[] = {part};
    At<void*>(info, 0xBEC) = parts;
    At<int>(info, 0xBF0) = At<int>(info, 0xBF4) = 1;
    At<unsigned>(part, 0x60) = 0x180;
    CHECK(!MainView(canvas, family, r));
    At<void*>(part, 0x44) = level;
    CHECK(!MainView(canvas, family, r));
    At<unsigned>(part, 0x60) |= 1;
    fixedPercent = 75;
    Submit(canvas, family);
    void* v = At<void*>(rendererImage, 0x44);
    CHECK(v && v != source && views[0] == source && At<float>(source, 0x2C) == 2560);
    CHECK(At<int>(rendererImage, 0xA0) == 1920 && At<int>(rendererImage, 0xA4) == 1080);
    CHECK(At<int>(v, 0x34) == 0 && At<int>(v, 0x38) == 0 && At<int>(v, 0x3C) == 1920 && At<int>(v, 0x40) == 1080);
    CHECK(At<float>(v, 0x230) == .375f && At<float>(v, 0x234) == -.375f);
    InitViews(rendererImage, nullptr);
    CHECK(activeView == v && Inverse(drawing.sizes.Scene(drawing.size)) == r);
    Finish(rendererImage, nullptr, v);
    CHECK(At<float>(v, 0x2C) == 2560 && At<float>(v, 0x30) == 1440);
    puts("stock renderer: native source, 1920x1080 at 0,0, bias and 2560x1440 post-scene rectangle passed");
}

struct Query : IDirect3DQuery9 {
    UINT64 value{};
    HRESULT status = S_OK;
    int calls{};
    HRESULT WINAPI QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    ULONG WINAPI AddRef() override { return 1; }
    ULONG WINAPI Release() override { return 0; }
    HRESULT WINAPI GetDevice(IDirect3DDevice9**) override { return E_NOTIMPL; }
    D3DQUERYTYPE WINAPI GetType() override { return D3DQUERYTYPE_TIMESTAMP; }
    DWORD WINAPI GetDataSize() override { return sizeof value; }
    HRESULT WINAPI Issue(DWORD) override { return S_OK; }
    HRESULT WINAPI GetData(void* data, DWORD n, DWORD flags) override {
        CHECK(!flags && n <= sizeof value);
        ++calls;
        memcpy(data, &value, n);
        return status;
    }
};

void Queries() {
    Query a, b, hz, lost;
    a.value = 10; b.value = 2010; hz.value = 1000000;
    fps = 1000;
    Ladder l = Sizes(modes[0], 67);
    Timer t{};
    t.generation = 1;
    t.control.size = l.units;
    for (auto& s : t.ring) s = {&a, &b, &hz, &lost, {l, l.units, 1}, 1, 0, true};
    b.status = S_FALSE;
    t.pending = capacity;
    t.Poll(1.01);
    CHECK(t.pending == capacity && b.calls == 1 && !a.calls && !requested.load());
    b.status = S_OK;
    t.Poll(1.01);
    int down = l.units - 2 * l.stride;
    CHECK(!t.pending && t.control.size == down && t.revision == 1 && int(requested.load()) == down);
    Sample& s = t.ring[0];
    s.picture.size = down;
    s.revision = 1;
    double ms = 0;
    lost.value = 1;
    CHECK(s.Poll(ms) == S_OK && !ms);
    lost.value = 0;
    hz.value = 0;
    CHECK(s.Poll(ms) == S_OK && !ms);
    hz.value = 1000000;
    b.value = a.value;
    CHECK(s.Poll(ms) == S_OK && !ms);
    b.value += 2000;
    s.picture.generation = 2;
    t.pending = 1;
    t.Poll(1.01);
    CHECK(!t.pending && t.control.size == down);
    t.ring[1] = s;
    t.ring[1].picture.generation = 1;
    t.pending = 1;
    t.Poll(2);
    CHECK(!t.pending && t.control.size == down);
    b.status = E_FAIL;
    t.pending = 1;
    t.Poll(1.01);
    CHECK(!requested.load() && t.failed && !t.pending);
    puts("GPU ring: pending, duplicate, stale, disjoint, invalid and failed queries passed");
}

void __fastcall NoFinish(void*, void*, void*) {}
void Ownership() {
    // Reuse the actual wrappers with just the two downstream calls stubbed.
    game::Jump(0xCE32F0, (void*)game::Nothing);
    game::Jump(0x10660F0, (void*)NoFinish);
    char views[9][0x50]{}, renderer[0x50]{};
    Ladder l = Sizes(modes[0], 67);
    for (int i = 0; i < 9; ++i) {
        SetRectangle(views[i], l.output);
        Publish(views[i], {l, l.units - (i + 1) * l.stride, 7});
    }
    CHECK(At<float>(views[8], 0x2C) == l.output.w);
    for (int i = 7; i >= 0; --i) {
        At<void*>(renderer, 0x44) = views[i];
        InitViews(renderer, nullptr);
        CHECK(activeView == views[i] && drawing.size == l.units - (i + 1) * l.stride);
        CHECK(Upscale(nullptr, nullptr) == 1);
        CHECK(Inverse(l.Scene(drawing.size)) == l.output);
        Finish(renderer, nullptr, views[i]);
        CHECK(!activeView && At<float>(views[i], 0x2C) == l.output.w && At<float>(views[i], 0x24) == 0);
    }
}

void Simulate(Rect r, double target, int delay) {
    Ladder l = Sizes(r, 67);
    Controller c{l.units};
    struct Reading { int size; double ms; } queued[3]{};
    int ignored = 0, changes = 0;
    double budget = 940 / target;
    // A CPU-limited section, sudden GPU load, steady load, then recovery.
    double time = 0;
    for (int i = 0; time < 13; ++i) {
        double fixed = .22, pixels = time < 1 ? .35 : time < 6 ? 1.12 : .42;
        double fraction = double(c.size) / l.units;
        double cost = fixed + fraction * fraction * pixels;
        double dt = time < 1 ? 3 / target : std::max(1.0, cost) / target;
        Reading sample = queued[i % delay];
        queued[i % delay] = {c.size, cost * budget * game::Uniform(.985f, 1.015f)};
        if (sample.size) {
            int before = c.size;
            bool changed = c.Measure(l, sample.size, sample.ms, dt, target);
            if (sample.size != before) { CHECK(!changed && before == c.size); ++ignored; }
            if (changed) {
                ++changes;
                CHECK(time >= 1 && (time < 3 || time >= 6));
                CHECK(time < 6 ? c.size < before : c.size > before);
            }
        }
        CHECK(c.size >= l.floor && c.size <= l.units);
        if (time < 1 || time > 12) CHECK(c.size == l.units);
        if (time > 3 && time < 6) CHECK(cost <= 1.01 && cost >= .85);
        time += dt;
    }
    CHECK(ignored && changes >= 2);
    for (int i = 0; i < 60; ++i) c.Measure(l, c.size, 3 * budget, .016, target);
    CHECK(c.size == l.floor);
    CHECK(!c.Measure(l, c.size, NAN, .001, target) && !c.Measure(l, c.size, 0, .001, target));
}
} // namespace

int main() {
    game::Load();
    Rectangles();
    Ownership();
    Renderer();
    Queries();
    for (Rect r : modes) for (double hz : {30.,62.,144.,240.,700.,1000.,2000.})
        for (int delay : {1,2,3}) Simulate(r, hz, delay);
    puts("scale: 84 GPU traces passed, including CPU headroom, sudden load, noise, stale samples, recovery and floor");
}
