// Skeletal mesh detail distance ([Graphics] CharacterDetail: 0 = original, 1 = 2.5x distance, 2 = always finest).
//
// In MirrorsEdge.exe 1.0.1.0, every skeletal mesh render pass — main scene & captures (0x00D2D9D0),
// projected shadow depths (0x00D2ADB0), decals (0x00D2DEA0) and shadow volumes (0x00D2B060) — draws
// the LOD returned by FSkeletalMeshObject::GetLOD() (0x01089DC0 GPU / 0x01091640 CPU, reading
// DynamicData->LODIndex). That LOD originates from one render-thread choke point:
//   FSkeletalMeshSceneProxy::PreRenderView (0x00D25860)
//     -> FSkeletalMeshObject::UpdateMinDesiredLODLevel (0x01091BF0)
// which computes factor = ScreenRadiusPx / 320.0f (0x01AC54D8), compares it against each LOD's
// DisplayFactor (+ LODHysteresis when candidate < CurrentLOD), aggregates the finest LOD across all
// views in the frame into MinDesiredLODLevel (+0x04), and feeds USkeletalMeshComponent::UpdateLODStatus
// (0x00D1DDD0) on the game thread (PredictedLODLevel +0x2C0 -> bone evaluation & DynamicData).
//
// Replacing only the comparison loop (0x01091C80..0x01091CCF) scales the factor solely for the LOD
// threshold check (or picks LOD 0 directly in mode 2) while leaving xmm1 with the real unscaled
// factor for WorkingMaxDistanceFactor (+0x1C -> +0x08 -> component MaxDistanceFactor +0x2C8), so
// kinematic PhysX distance gating (0x00D236B6), cloth blend distance (0x00D1DF65) and scripted
// ForcedLodModel overrides (+0x2BC > 0 in 0x00D1DE0D) stay untouched.
#include "../core/core.h"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>

namespace {

constexpr uintptr_t kUpdateMinDesiredLod = 0x01091BF0;
constexpr unsigned  kUpdateMinDesiredLen = 0x175;
constexpr uint32_t  kUpdateMinDesiredFnv = 0x494C0C22u;
constexpr uintptr_t kSelectLodPatchSite  = 0x01091C80;
constexpr uintptr_t kSelectLodDone       = 0x01091CCF;
constexpr uintptr_t kGFrameCounter       = 0x020186D0;
constexpr float     kExtendedScale       = 2.5f;

struct LodEntry {
    float displayFactor;
    float hysteresis;
    char  rest[0x18];
};
static_assert(sizeof(LodEntry) == 0x20);

std::atomic<int> g_mode{ 1 };
bool             g_logLods = false;
ub::Counter      g_drawn[4], g_drawnMulti[4];
unsigned         g_prevDrawn[4], g_prevMulti[4];
uint32_t         g_lastFrames = 0;
double           g_lastLog    = 0.0;

int ParseCharacterDetail(const char* value, int fallback = 1) {
    if (!value) return fallback;
    while (*value == ' ' || *value == '\t') ++value;
    if (!*value) return fallback;
    if (!_stricmp(value, "original") || !_stricmp(value, "stock")) return 0;
    if (!_stricmp(value, "extended") || !_stricmp(value, "far")) return 1;
    if (!_stricmp(value, "maximum")  || !_stricmp(value, "always")) return 2;
    char* end = nullptr;
    const long v = std::strtol(value, &end, 10);
    if (end == value) return fallback;
    return std::clamp((int)v, 0, 2);
}

const char* ModeName(int mode) {
    return mode <= 0 ? "original" : (mode == 1 ? "2.5x distance" : "always finest");
}

int SelectLod(const LodEntry* info, int numLods, int currentLod, float factor, int mode) {
    if (numLods <= 1 || mode >= 2 || !info) return 0;
    const float scaled = mode == 1 ? factor * kExtendedScale : factor;
    for (int lod = numLods - 1; lod >= 1; --lod) {
        float thresh = info[lod].displayFactor;
        if (lod < currentLod) thresh += info[lod].hysteresis;
        if (thresh > scaled) return lod;
    }
    return 0;
}

int __fastcall EvalLod(const char* mesh, int currentLod, const char* view, float factor) {
    const int numLods = mesh ? ub::At<int>(mesh, 0xCC) : 0;
    const int infoNum = mesh ? ub::At<int>(mesh, 0x100) : 0;
    const auto* info  = mesh ? ub::At<const LodEntry*>(mesh, 0xFC) : nullptr;
    // Exclude 16x16 downward character-light probes (src/render/small_pictures.cpp) from per-second draw totals.
    if (g_logLods && view && ub::At<float>(view, 0x2C) > 32.0f) {
        const unsigned bucket = (unsigned)std::clamp(currentLod, 0, 3);
        g_drawn[bucket] += 1;
        if (numLods > 1) g_drawnMulti[bucket] += 1;
    }
    return SelectLod(info, std::min(numLods, infoNum), currentLod, factor,
                     g_mode.load(std::memory_order_relaxed));
}

// Entered at 0x01091C80 with:
//   EDI = USkeletalMesh*, EBX = FSceneView*, ESI = FSkeletalMeshObject*,
//   EAX = CurrentLOD (from GetLOD()), [ESP + 0x1C] = unscaled ScreenRadiusPx / 320.0f.
// Exits to 0x01091CCF with [ESP + 0x18] = NewLODLevel and XMM1 = unscaled factor.
__declspec(naked) void SelectLodSite() {
    __asm {
        push  dword ptr [esp + 0x1C]
        push  ebx
        mov   edx, eax
        mov   ecx, edi
        call  EvalLod
        mov   dword ptr [esp + 0x18], eax
        movss xmm1, dword ptr [esp + 0x1C]
        jmp   dword ptr [kSelectLodDone]
    }
}

bool Matches(uintptr_t at, unsigned length, uint32_t expected) {
    uint32_t h = 2166136261u;
    for (unsigned i = 0; i < length; ++i) h = (h ^ ub::Global<uint8_t>(at + i)) * 16777619u;
    if (h != expected) ub::Log("SKIP character_detail: unexpected code at %08X (%08X)", (unsigned)at, h);
    return h == expected;
}

void ApplyMenuSetting(const char* value) {
    const int mode = ParseCharacterDetail(value, 1);
    g_mode.store(mode, std::memory_order_relaxed);
    ub::Log("character_detail: CharacterDetail=%d (%s)", mode, ModeName(mode));
}

bool Early() {
    char raw[64];
    ub::CfgStr("Graphics", "CharacterDetail", "1", raw, sizeof raw);
    g_mode.store(ParseCharacterDetail(raw, 1), std::memory_order_relaxed);
    g_logLods = ub::CfgBool("Harness", "CharacterLodLog", false)
             || ub::CfgBool("Graphics", "CharacterLodLog", false);

    if (!Matches(kUpdateMinDesiredLod, kUpdateMinDesiredLen, kUpdateMinDesiredFnv)) return false;

    uint8_t jump[6] = { 0xE9, 0, 0, 0, 0, 0x90 };
    const int32_t rel = (int32_t)((uintptr_t)SelectLodSite - (kSelectLodPatchSite + 5));
    std::memcpy(jump + 1, &rel, 4);
    return ub::PatchBytes(0x01091C80, jump, "\x8B\x8F\xCC\x00\x00\x00", 6,
                          "FSkeletalMeshObject::UpdateMinDesiredLODLevel");
}

void Ready() {
    ub::RegisterMenuSetting("Graphics", "CharacterDetail", ApplyMenuSetting);
    const int mode = g_mode.load(std::memory_order_relaxed);
    ub::Log("character_detail: CharacterDetail=%d (%s), lodLog=%d", mode, ModeName(mode), (int)g_logLods);
}

void PostTick(float) {
    if (!g_logLods) return;
    const double now = ub::Now();
    if (g_lastLog == 0.0) {
        g_lastLog = now;
        g_lastFrames = ub::Global<uint32_t>(kGFrameCounter);
        for (int i = 0; i < 4; ++i) {
            g_drawn[i].Since(g_prevDrawn[i]);
            g_drawnMulti[i].Since(g_prevMulti[i]);
        }
        return;
    }
    if (now - g_lastLog < 1.0) return;
    const double dt = now - g_lastLog;
    g_lastLog = now;
    const uint32_t curFrames = ub::Global<uint32_t>(kGFrameCounter);
    const uint32_t frames = curFrames - g_lastFrames;
    g_lastFrames = curFrames;
    unsigned d[4], m[4];
    for (int i = 0; i < 4; ++i) {
        d[i] = g_drawn[i].Since(g_prevDrawn[i]);
        m[i] = g_drawnMulti[i].Since(g_prevMulti[i]);
    }
    const unsigned total = d[0] + d[1] + d[2] + d[3];
    ub::Log("character_detail: %.2fs (%u frames, mode=%d) skeletal draws=%u (%.1f/frame): "
            "lod0=%u lod1=%u lod2=%u lod3=%u | multi-lod: lod0=%u lod1=%u lod2=%u lod3=%u",
            dt, frames, g_mode.load(std::memory_order_relaxed), total,
            frames ? (double)total / frames : 0.0,
            d[0], d[1], d[2], d[3], m[0], m[1], m[2], m[3]);
}

} // namespace

UB_MODULE(characterDetail, "CharacterDetail", Early, Ready, nullptr, PostTick);
