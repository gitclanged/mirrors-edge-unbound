// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
// Offline tests for src/render/character_detail.cpp against the real 0x01091BF0 in MirrorsEdge.exe.
#include "game_image.h"
#include <cmath>
#include <limits>

static uint8_t g_stockAt1091C80[6];
static uint8_t g_patchedAt1091C80[6];
static bool    g_havePatched = false;

namespace ub {
bool PatchBytes(uintptr_t at, const void* bytes, const void* expect, size_t len, const char*) {
    if (std::memcmp((void*)at, expect, len) != 0) return false;
    std::memcpy((void*)at, bytes, len);
    if (at == 0x01091C80 && len == 6) {
        std::memcpy(g_patchedAt1091C80, bytes, 6);
        g_havePatched = true;
    }
    return true;
}
} // namespace ub

#include "../src/render/character_detail.cpp"

namespace {

struct FakeMesh {
    uint8_t bytes[0x110]{};
    void Init(const LodEntry* entries, int count) {
        std::memset(bytes, 0, sizeof bytes);
        ub::At<int>(bytes, 0xCC)            = count;
        ub::At<const LodEntry*>(bytes, 0xFC) = entries;
        ub::At<int>(bytes, 0x100)           = count;
    }
};

struct FakeMeshObject {
    void*    vtable;
    int      minDesiredLod;          // +0x04
    float    maxDistanceFactor;      // +0x08
    float    lastViewOrigin[3];      // +0x0C
    int      workingMinDesiredLod;   // +0x18
    float    workingMaxDistFactor;   // +0x1C
    int      updatedAtLeastOnce;     // +0x20
    void*    skeletalMesh;           // +0x24
    uint32_t lastFrameNumber;        // +0x28
    int      activeLod;              // test-controlled return value of GetLOD() (+0x30)
};
static_assert(offsetof(FakeMeshObject, minDesiredLod)        == 0x04);
static_assert(offsetof(FakeMeshObject, maxDistanceFactor)    == 0x08);
static_assert(offsetof(FakeMeshObject, lastViewOrigin)       == 0x0C);
static_assert(offsetof(FakeMeshObject, workingMinDesiredLod) == 0x18);
static_assert(offsetof(FakeMeshObject, workingMaxDistFactor) == 0x1C);
static_assert(offsetof(FakeMeshObject, skeletalMesh)         == 0x24);
static_assert(offsetof(FakeMeshObject, lastFrameNumber)      == 0x28);

int __fastcall FakeGetLod(const FakeMeshObject* self, void*) { return self->activeLod; }

void* g_fakeMeshObjVtable[16]{};

struct FakeBounds {
    float origin[3];
    float boxExtent[3];
    float sphereRadius;
};
static_assert(offsetof(FakeBounds, sphereRadius) == 0x18);

struct FakeView {
    uint8_t bytes[0x200]{};
    // Sets up a forward-looking (+Z) perspective view at the origin where clip W == world Z.
    void InitPerspective(float width, float height, float p00, float p11, float ox = 0.f, float oy = 0.f, float oz = 0.f) {
        std::memset(bytes, 0, sizeof bytes);
        ub::At<float>(bytes, 0x2C)  = width;
        ub::At<float>(bytes, 0x30)  = height;
        ub::At<float>(bytes, 0x90)  = p00;
        ub::At<float>(bytes, 0xA4)  = p11;
        // ViewProjectionMatrix (+0x110, 4x4 row-major): M[0][0]=p00, M[1][1]=p11, M[2][2]=1, M[2][3]=1 (so W = Z - oz).
        ub::At<float>(bytes, 0x110) = p00;
        ub::At<float>(bytes, 0x124) = p11;
        ub::At<float>(bytes, 0x138) = 1.0f;
        ub::At<float>(bytes, 0x13C) = 1.0f;
        ub::At<float>(bytes, 0x140) = -ox * p00;
        ub::At<float>(bytes, 0x144) = -oy * p11;
        ub::At<float>(bytes, 0x148) = -oz;
        ub::At<float>(bytes, 0x14C) = -oz;
        ub::At<float>(bytes, 0x1D0) = ox;
        ub::At<float>(bytes, 0x1D4) = oy;
        ub::At<float>(bytes, 0x1D8) = oz;
    }
};

using UpdateLodFn = void(__thiscall*)(FakeMeshObject*, const void* view, const FakeBounds* bounds, uint32_t frameNumber);
const UpdateLodFn CallReal1091BF0 = (UpdateLodFn)0x01091BF0;

void UseStockCode()   { std::memcpy((void*)0x01091C80, g_stockAt1091C80, 6); }
void UsePatchedCode() { std::memcpy((void*)0x01091C80, g_patchedAt1091C80, 6); }

void TestParsing() {
    CHECK(ParseCharacterDetail("0")        == 0);
    CHECK(ParseCharacterDetail("1")        == 1);
    CHECK(ParseCharacterDetail("2")        == 2);
    CHECK(ParseCharacterDetail(" -3 ")     == 0);
    CHECK(ParseCharacterDetail(" 99 ")     == 2);
    CHECK(ParseCharacterDetail("Original") == 0);
    CHECK(ParseCharacterDetail("stock")    == 0);
    CHECK(ParseCharacterDetail("Extended") == 1);
    CHECK(ParseCharacterDetail("far")      == 1);
    CHECK(ParseCharacterDetail("Maximum")  == 2);
    CHECK(ParseCharacterDetail("always")   == 2);
    CHECK(ParseCharacterDetail("", 1)      == 1);
    CHECK(ParseCharacterDetail("???", 0)   == 0);
    CHECK(ParseCharacterDetail(nullptr, 2) == 2);
}

void TestByteGuardAndInstall() {
    std::memcpy(g_stockAt1091C80, (const void*)0x01091C80, 6);
    // Corrupt one byte inside 0x01091BF0..0x01091D65 -> Early() must refuse and leave 0x01091C80 untouched.
    uint8_t saved = ub::Global<uint8_t>(0x01091CBA);
    ub::Global<uint8_t>(0x01091CBA) ^= 0xFF;
    CHECK(!Early());
    CHECK(std::memcmp((const void*)0x01091C80, g_stockAt1091C80, 6) == 0);
    ub::Global<uint8_t>(0x01091CBA) = saved;

    CHECK(Early() && g_havePatched);
    CHECK(std::memcmp((const void*)0x01091C80, g_patchedAt1091C80, 6) == 0);
}

void TestBitExactStockMode() {
    const LodEntry presets[][4] = {
        { {0.0f, 0.02f}, {0.30f, 0.02f}, {0.15f, 0.02f}, {0.0f, 0.0f} }, // SWAT / Patrol / Support (3 LODs)
        { {0.0f, 0.02f}, {0.20f, 0.02f}, {0.10f, 0.02f}, {0.0f, 0.0f} }, // Riot (3 LODs)
        { {0.0f, 0.02f}, {0.30f, 0.02f}, {0.08f, 0.02f}, {0.0f, 0.02f} }, // Pursuit (4 LODs, 0.0 last threshold)
        { {0.0f, 0.02f}, {0.10f, 0.02f}, {0.05f, 0.02f}, {0.0f, 0.0f} }, // Patrol Head (3 LODs)
        { {0.0f, 0.02f}, {0.07f, 0.02f}, {0.0f,  0.0f},  {0.0f, 0.0f} }, // SCAR-L / G36C / MP5K (2 LODs)
        { {0.0f, 0.02f}, {0.0f,  0.0f},  {0.0f,  0.0f},  {0.0f, 0.0f} }, // Faith / story characters (1 LOD)
    };
    const int presetCounts[] = { 3, 3, 4, 3, 2, 1 };

    ApplyMenuSetting("0");
    FakeMesh mesh;
    FakeView view;
    FakeMeshObject stockObj{}, patchedObj{};
    stockObj.vtable = patchedObj.vtable = g_fakeMeshObjVtable;
    stockObj.skeletalMesh = patchedObj.skeletalMesh = mesh.bytes;

    uint32_t frame = 1;
    for (int i = 0; i < 100000; ++i) {
        const int p = (int)(game::Random() % 6);
        mesh.Init(presets[p], presetCounts[p]);
        const int curLod = (int)(game::Random() % 4);
        stockObj.activeLod = patchedObj.activeLod = curLod;

        const float w = (i % 7 == 0) ? 16.0f : game::Uniform(320.0f, 3840.0f);
        const float h = (i % 7 == 0) ? 16.0f : game::Uniform(240.0f, 2160.0f);
        view.InitPerspective(w, h, game::Uniform(0.5f, 2.0f), game::Uniform(0.5f, 2.5f),
                             game::Uniform(-500.f, 500.f), game::Uniform(-500.f, 500.f), game::Uniform(-500.f, 500.f));

        FakeBounds b{};
        b.origin[0] = game::Uniform(-1000.f, 1000.f);
        b.origin[1] = game::Uniform(-1000.f, 1000.f);
        b.origin[2] = (i % 25 == 0) ? game::Uniform(-500.f, 10.f) : game::Uniform(50.f, 25000.f);
        b.sphereRadius = (i % 97 == 0) ? 0.0f : game::Uniform(10.0f, 300.0f);
        if (i == 99998) b.sphereRadius = std::numeric_limits<float>::quiet_NaN();
        if (i == 99999) b.sphereRadius = std::numeric_limits<float>::infinity();

        // Advance frame on ~70% of steps; stay on same frame on ~30% to exercise multi-view aggregation (0x01091D3A).
        if (game::Random() % 10 < 7) ++frame;

        UseStockCode();
        CallReal1091BF0(&stockObj, view.bytes, &b, frame);
        UsePatchedCode();
        CallReal1091BF0(&patchedObj, view.bytes, &b, frame);

        CHECK(std::memcmp(&stockObj, &patchedObj, sizeof(FakeMeshObject)) == 0);
    }
}

void TestDistancesModesAndMaxDistanceFactor() {
    UsePatchedCode();
    const LodEntry swat[3] = { {0.0f, 0.02f}, {0.30f, 0.02f}, {0.15f, 0.02f} };
    FakeMesh mesh;
    mesh.Init(swat, 3);

    // 2560x1440, 90 deg horizontal FOV: P00 = 1.0, P11 = 2560/1440 -> ScreenMult = max(1280, 1280) = 1280.
    // SWAT SphereRadius = 194.44 -> ScreenRadiusPx = 194.44 * 1280 / dist = 248883.2 / dist.
    // Stock cutoffs:  LOD 0->1 at 96.0 px (2592.53 units), LOD 1->2 at 48.0 px (5185.07 units).
    // 2.5x cutoffs:   LOD 0->1 at 38.4 px (6481.33 units), LOD 1->2 at 19.2 px (12962.67 units).
    FakeView view;
    view.InitPerspective(2560.0f, 1440.0f, 1.0f, 2560.0f / 1440.0f);

    auto evalAt = [&](int mode, float dist, int activeLod, float* outFactor = nullptr) {
        ApplyMenuSetting(mode == 0 ? "0" : (mode == 1 ? "1" : "2"));
        FakeMeshObject obj{};
        obj.vtable       = g_fakeMeshObjVtable;
        obj.skeletalMesh = mesh.bytes;
        obj.activeLod    = activeLod;
        FakeBounds b{ {0.f, 0.f, dist}, {50.f, 50.f, 95.f}, 194.44f };
        CallReal1091BF0(&obj, view.bytes, &b, 1); // frame 1 records into working fields
        CallReal1091BF0(&obj, view.bytes, &b, 2); // frame 2 publishes frame 1 to minDesiredLod / maxDistanceFactor
        if (outFactor) *outFactor = obj.maxDistanceFactor;
        CHECK(obj.minDesiredLod == obj.workingMinDesiredLod);
        return obj.minDesiredLod;
    };

    // Stock (mode 0)
    CHECK(evalAt(0, 2500.0f, 0) == 0);
    CHECK(evalAt(0, 2700.0f, 0) == 1);
    CHECK(evalAt(0, 5100.0f, 1) == 1);
    CHECK(evalAt(0, 5300.0f, 1) == 2);

    // 2.5x distance (mode 1): LOD 0 down to ~38.4 px radius (6481 units), LOD 1 down to ~19.2 px (12963 units).
    CHECK(evalAt(1, 2700.0f,  0) == 0);
    CHECK(evalAt(1, 5300.0f,  0) == 0);
    CHECK(evalAt(1, 6450.0f,  0) == 0);
    CHECK(evalAt(1, 6520.0f,  0) == 1);
    CHECK(evalAt(1, 12900.0f, 1) == 1);
    CHECK(evalAt(1, 13050.0f, 1) == 2);

    // Hysteresis in mode 1 when approaching from LOD 2 (activeLod = 2):
    // candidate 1 < activeLod 2 adds 0.02 -> 0.32 * 320 / 2.5 = 40.96 px (6076.25 units).
    CHECK(evalAt(1, 6200.0f, 2) == 1); // stays LOD 1 inside hysteresis band [6076.25, 6481.33]
    CHECK(evalAt(1, 6000.0f, 2) == 0); // promotes to LOD 0 once closer than 6076.25 units

    // Always finest (mode 2)
    CHECK(evalAt(2, 2700.0f,   2) == 0);
    CHECK(evalAt(2, 13050.0f,  2) == 0);
    CHECK(evalAt(2, 500000.0f, 2) == 0);

    // Simulation invariant: MaxDistanceFactor (+0x08) must remain bit-identical across modes 0, 1 and 2.
    for (float dist : { 800.0f, 3500.0f, 8000.0f, 20000.0f }) {
        float f0 = 0, f1 = 0, f2 = 0;
        evalAt(0, dist, 0, &f0);
        evalAt(1, dist, 0, &f1);
        evalAt(2, dist, 0, &f2);
        CHECK(std::memcmp(&f0, &f1, sizeof(float)) == 0);
        CHECK(std::memcmp(&f0, &f2, sizeof(float)) == 0);
    }
}

void TestCountersExcludeSmallProbes() {
    UsePatchedCode();
    g_logLods = true;
    unsigned baseD[4], baseM[4];
    for (int i = 0; i < 4; ++i) {
        g_drawn[i].Since(baseD[i]);
        g_drawnMulti[i].Since(baseM[i]);
    }

    const LodEntry swat[3]  = { {0.0f, 0.02f}, {0.30f, 0.02f}, {0.15f, 0.02f} };
    const LodEntry faith[1] = { {0.0f, 0.02f} };
    FakeMesh swatMesh, faithMesh;
    swatMesh.Init(swat, 3);
    faithMesh.Init(faith, 1);

    FakeView mainView, probeView;
    mainView.InitPerspective(2560.0f, 1440.0f, 1.0f, 2560.0f / 1440.0f);
    probeView.InitPerspective(16.0f, 16.0f, 0.1763f, 0.1763f);

    FakeBounds b{ {0.f, 0.f, 2000.f}, {50.f, 50.f, 95.f}, 194.44f };
    FakeMeshObject obj{};
    obj.vtable = g_fakeMeshObjVtable;

    // 2 single-LOD draws at LOD 0, 3 multi-LOD draws at LOD 0, 2 at LOD 1, 1 at LOD 2.
    obj.skeletalMesh = faithMesh.bytes; obj.activeLod = 0;
    CallReal1091BF0(&obj, mainView.bytes, &b, 10);
    CallReal1091BF0(&obj, mainView.bytes, &b, 11);

    obj.skeletalMesh = swatMesh.bytes;
    obj.activeLod = 0; for (int k = 0; k < 3; ++k) CallReal1091BF0(&obj, mainView.bytes, &b, 20 + k);
    obj.activeLod = 1; for (int k = 0; k < 2; ++k) CallReal1091BF0(&obj, mainView.bytes, &b, 30 + k);
    obj.activeLod = 2; CallReal1091BF0(&obj, mainView.bytes, &b, 40);

    // 16x16 character-light capture probe must NOT increment draw totals.
    obj.activeLod = 2;
    for (int k = 0; k < 5; ++k) CallReal1091BF0(&obj, probeView.bytes, &b, 50 + k);

    CHECK(g_drawn[0].Since(baseD[0]) == 5);
    CHECK(g_drawn[1].Since(baseD[1]) == 2);
    CHECK(g_drawn[2].Since(baseD[2]) == 1);
    CHECK(g_drawn[3].Since(baseD[3]) == 0);

    CHECK(g_drawnMulti[0].Since(baseM[0]) == 3);
    CHECK(g_drawnMulti[1].Since(baseM[1]) == 2);
    CHECK(g_drawnMulti[2].Since(baseM[2]) == 1);
    CHECK(g_drawnMulti[3].Since(baseM[3]) == 0);
    g_logLods = false;
}

} // namespace

int main() {
    game::Load();
    g_fakeMeshObjVtable[0x30 / 4] = (void*)FakeGetLod;

    TestParsing();
    TestByteGuardAndInstall();
    TestBitExactStockMode();
    TestDistancesModesAndMaxDistanceFactor();
    TestCountersExcludeSmallProbes();

    std::puts("character_detail tests passed (100000 stock comparisons + modes 0/1/2 + invariants + counters)");
    return 0;
}
