// Debris persistence, smooth shrink-fade, cap eviction, and resting fast path.
//
// Stock: PhysX mesh debris (glass, wood, plaster, paper, cloth) has short lifetimes (typically 2-5 s),
// RelativeFadeoutTime = 0 (hard pop at RelativeTime > 1), and expensive per-particle work in 0x10D0780
// (repeating collision alignment, quaternion->matrix->FRotator->matrix with 3x atan2 + 12 trig/LUT ops,
// and virtual SizeMultiplyLife evaluation for every shard every frame even when lying still on the floor).
// Pooled emitters are also capped at TdEmitterPool.MaxActiveEffects = 20 and PhysX packet/LOD caps can
// hard-pop pieces early.
//
// Here:
// - Stretches the time a piece may fly and slide by [Physics] DebrisLifetime (default 4, 1 = stock) for physics debris only
//   (PhysX mesh debris, explicitly classified PhysX sprite debris, CPU-colliding mesh debris, and
//   FracturedStaticMeshPart chunks), leaving smoke, muzzle flashes, sparks, blood, water, and gameplay
//   effects untouched.
// - Remaps curves over life (size, colour, rotation) so the start plays at stock speed, the extended
//   linger holds steady, and only the end segment moves to the new end.
// - Takes pieces that lie still out of the simulation for [Physics] DebrisLies seconds (default 60). Moving bodies and wind can wake them.
// - A piece whose time is over goes only when nobody sees it: outside the picture, or smaller than two pixels (sight.h). It shrinks over
//   DebrisFade seconds (default 3), one that never came to rest within one second.
// - Keeps at most [Physics] DebrisMax pieces (default 4000), counted separately for lying and flying ones. Those nobody sees go first, then the
//   smallest in the picture.
// - Accelerates 0x10D0780 via direct Quat->basis (removing FQuat->FRotator->FMatrix), cached
//   SizeMultiplyLife LUT, a time-based resting-shard fast path, and a whole-buffer memcpy on dt == 0
//   frames (7/8 frames at 500 FPS with 62 Hz effects physics).
#include "glide.h"
#include "sight.h"
#include "wake.h"
#include "../core/script.h"
#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <vector>
#include <memory>

namespace ub { int DebrisPieces(); }
namespace {

// ---- settings
float g_lifetimeFactor = 4.0f;
float g_fadeSeconds = 3.0f, g_lieSeconds = 60.0f;
int g_debrisMax = 4000;
bool g_smooth = true, g_layDown = true;
bool g_wakes, g_wakeLog;

// ---- pure helpers (unit-tested in tests/debris_test.cpp)

constexpr float kRefDt = (float)ub::kStockDt;
constexpr float kRestVelSq = 0.04f;       // (0.20 m/s)^2 = (10 UU/s)^2 in PhysX meters
constexpr float kWakeVelSq = 0.16f;       // (0.40 m/s)^2 = (20 UU/s)^2 hysteresis
constexpr float kRestAngVelSq = 0.04f;    // (0.20 rad/s)^2
constexpr float kWakeAngVelSq = 0.25f;    // (0.50 rad/s)^2
constexpr float kRestAlignSin = 0.01f;    // ~0.57 deg from flat
constexpr float kRestDelaySec = 0.25f;    // real seconds at rest before sleeping
constexpr float kDefaultTauHold = 0.75f;  // stock curve hold point when no earlier drop is detected

inline float StretchedLifetime(float stockLife, float factor) {
    if (!(stockLife > 0.0f)) return stockLife;
    return stockLife * (factor > 0.0f ? factor : 1.0f);
}

// Maps elapsed age (seconds) within [0, totalLife] back to stock normalized curve time [0, 1].
// When totalLife > stockLife:
//   [0, tauHold * stockLife]                        -> exact 1:1 stock speed [0, tauHold]
//   (tauHold * stockLife, totalLife - tailDuration) -> holds tauHold during extended linger
//   [totalLife - tailDuration, totalLife]           -> exact 1:1 stock speed [tauHold, 1] at moved end
// At factor == 1 (totalLife == stockLife), reduces identically to clamp(age / stockLife, 0, 1).
inline float CurveTime(float age, float stockLife, float totalLife, float tauHold) {
    if (!(totalLife > 0.0f) || !(stockLife > 0.0f)) return 0.0f;
    if (age <= 0.0f) return 0.0f;
    if (age >= totalLife) return 1.0f;
    if (totalLife <= stockLife * 1.00001f) {
        return std::clamp(age / totalLife, 0.0f, 1.0f);
    }
    float hold = std::clamp(tauHold, 0.05f, 0.95f);
    float headSec = hold * stockLife;
    if (age <= headSec) return age / stockLife;
    float tailSec = (1.0f - hold) * stockLife;
    float tailStart = totalLife - tailSec;
    if (age < tailStart) return hold;
    return std::clamp(1.0f - (totalLife - age) / stockLife, hold, 1.0f);
}

// Inspects uniform samples of a SizeMultiplyLife curve on [0, 1] to find the last sample before
// an end-of-life shrink drops below 90% of peak. Falls back to kDefaultTauHold if constant/rising.
inline float DetectCurvePlateau(const float* magSamples, int count) {
    if (!magSamples || count < 3) return kDefaultTauHold;
    float peak = 0.0f;
    for (int i = 0; i < count; ++i) {
        if (magSamples[i] > peak) peak = magSamples[i];
    }
    if (!(peak > 1e-5f)) return kDefaultTauHold;
    float thresh = peak * 0.90f;
    if (magSamples[count - 1] >= thresh) return kDefaultTauHold;
    int lastHigh = count - 1;
    while (lastHigh > 0 && magSamples[lastHigh] < thresh) --lastHigh;
    float tau = (float)lastHigh / (float)(count - 1);
    return std::clamp(tau, 0.125f, 0.90f);
}

// Smooth C1 shrink factor over the final effectiveFade = min(fadeSeconds, 0.5 * totalLife) seconds.
// Returns 1.0 before the fade window, smoothstep r^2*(3-2r) inside it, and 0.0 at expiry.
inline float FadeScale(float remainingSeconds, float fadeSeconds, float totalLife) {
    if (!(fadeSeconds > 0.0f) || !(totalLife > 0.0f)) return 1.0f;
    float effFade = std::min(fadeSeconds, 0.5f * totalLife);
    if (!(effFade > 0.0f)) return 1.0f;
    if (remainingSeconds >= effFade) return 1.0f;
    if (remainingSeconds <= 0.0f) return 0.0f;
    float r = remainingSeconds / effFade;
    return r * r * (3.0f - 2.0f * r);
}

// Pulls a particle's RelativeTime forward so it has at most effectiveFade seconds left,
// initiating a smooth FadeScale shrink from 1.0 -> 0.0 with no visual jump.
inline float EvictRelativeTime(float curRelTime, float oneOverLife, float fadeSeconds) {
    if (!(oneOverLife > 0.0f)) return 1.0f;
    float totalLife = 1.0f / oneOverLife;
    float effFade = (fadeSeconds > 0.0f) ? std::min(fadeSeconds, 0.5f * totalLife) : 0.0f;
    float target = 1.0f - effFade * oneOverLife;
    if (target < 0.0f) target = 0.0f;
    if (target > 1.0f) target = 1.0f;
    return (curRelTime > target) ? curRelTime : target;
}

// The limit only takes from the time we added: no piece leaves before it would have in the original game.
inline bool MayLeaveEarly(float ageSeconds, float oneOverLife, float factor) {
    return oneOverLife > 0.0f && ageSeconds * oneOverLife * std::max(factor, 1.0f) >= 1.0f;
}

// Higher score = evict sooner. Combines age (seconds) and viewer distance (500 UU = 10 m adds 1 s).
inline float EvictionScore(float ageSeconds, float distSqUnreal) {
    float dist = (distSqUnreal > 0.0f) ? std::sqrt(distSqUnreal) : 0.0f;
    return ageSeconds + dist * (1.0f / 500.0f);
}

// PhysX computes a lying piece exactly like a flying one: 6000 pieces cost it 13 ms per step, and meanwhile nothing else in the physics moves.
// So a piece that lies still leaves the simulation and is only drawn from then on.
constexpr float kStillVelSq = 0.25f;       // (0.5 m/s)^2
inline bool MayBeLaidDown(bool resting, float stillSeconds) { return stillSeconds > (resting ? 0.6f : 2.0f); }

// Seconds before its end in which a flying piece is still at full size: before our own shrinking and before that of the asset's size curve.
inline float FullUntil(float fadeSeconds, float totalLife, float stockLife, bool sizeIsConstant, float hold) {
    return std::max(std::min(fadeSeconds, 0.5f * totalLife), sizeIsConstant ? 0.0f : (1 - hold) * stockLife);
}

// Only a piece at its full size: one that already shrinks, or that the asset's own size curve is taking away, would lie there small for a minute.
inline bool FullSize(float left, float total, float fadeSeconds, bool sizeIsConstant, float curveTime, float hold) {
    return FadeScale(left, std::min(fadeSeconds, 1.0f), total) >= 1.0f && (sizeIsConstant || curveTime <= hold + 1e-4f);
}

// Engine limits are raised in the loaded asset, which outlives the object made from it. So the result must not grow when it is raised again.
inline int RaisedLimit(int now, int debrisMax) { return now <= 0 ? now : std::max(now, debrisMax > 0 ? std::min(debrisMax + 1024, 32767) : 16384); }

// How many lying pieces may start to shrink at once: 40 for each effects step, at any frame rate.
inline int MayShrinkNow(float dt) { return std::clamp((int)std::lround(40 * dt / kRefDt), 1, 160); }

// All effects of one kind share their pieces, and the first one that runs keeps the lying ones. Two kinds in the list never get an update: those the
// engine put to sleep off screen, and those it only created in advance. Chosen once, such an effect let all others end, and the glass vanished with them.
constexpr uint32_t kIsActive = 0x80, kAsleep = 0x4000;                     // ParticleSystemComponent +0x1E4: bIsActive, bForcedInActive
inline bool Runs(uint32_t flags) { return (flags & (kIsActive | kAsleep)) == kIsActive; }
template<class Running> inline void* Keeper(void* const* all, int n, void* self, Running running) {
    for (int i = 0; i < n; ++i) if (all[i] && running(all[i])) return all[i];
    return self;                                                         // the one being updated right now
}

// Shards of a skyscraper's window fall down its front for many seconds and were two thirds of all computed pieces. They go once nobody sees them
// (sight.h): in the picture a shard 20 m away is still up to 60 pixels large.
inline bool FellFar(float age, float speedSq, float distanceSqMeters) { return age > 1 && speedSq > 64 && distanceSqMeters > 400; }

// Time-based sleep/wake hysteresis for resting mesh debris (real dt, frame-rate independent).
inline void StepRestState(bool& resting, float& restTimer, float velSq, float angVelSq, bool aligned, float dt) {
    if (!(dt > 0.0f)) return;
    if (resting) {
        if (velSq >= kWakeVelSq || angVelSq >= kWakeAngVelSq || !aligned) {
            resting = false;
            restTimer = 0.0f;
        }
        return;
    }
    if (velSq < kRestVelSq && angVelSq < kRestAngVelSq && aligned) {
        restTimer += dt;
        if (restTimer >= kRestDelaySec) resting = true;
    } else {
        restTimer = 0.0f;
    }
}

// Direct quaternion -> scaled 3x3 row-basis matching UE3 FQuatRotationTranslationMatrix (0x4814E0).
inline void QuatToScaledBasis(const float q[4], float sx, float sy, float sz, float out9[9]) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float x2 = x + x, y2 = y + y, z2 = z + z;
    const float xx = x * x2, yy = y * y2, zz = z * z2;
    const float xy = x * y2, xz = x * z2, yz = y * z2;
    const float wx = w * x2, wy = w * y2, wz = w * z2;
    out9[0] = (1.0f - (yy + zz)) * sx;
    out9[1] = (xy + wz) * sx;
    out9[2] = (xz - wy) * sx;
    out9[3] = (xy - wz) * sy;
    out9[4] = (1.0f - (xx + zz)) * sy;
    out9[5] = (yz + wx) * sy;
    out9[6] = (xz + wy) * sz;
    out9[7] = (yz - wx) * sz;
    out9[8] = (1.0f - (xx + yy)) * sz;
}

// UE3 left-handed quaternion multiply matching 0x10D0780 (dq applied to q).
inline void QuatApplyDelta(float q[4], float dx, float dy, float dz, float dw) {
    const float qx = q[0], qy = q[1], qz = q[2], qw = q[3];
    q[0] = (qz * dy + qx * dw + qw * dx) - qy * dz;
    q[1] = (qx * dz + qw * dy + qy * dw) - qz * dx;
    q[2] = (qw * dz + qz * dw + qy * dx) - qx * dy;
    q[3] = ((qw * dw - qx * dx) - qy * dy) - qz * dz;
}

// UE3 FQuat::FindBetween((1, 0, 0), normalize(v)) matching 0x10D0ABA (PMRM_Velocity).
inline void QuatFromUnitXToDir(const float v[3], float outQ[4]) {
    float lenSq = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    if (!(lenSq > 1e-12f)) {
        outQ[0] = 0.0f; outQ[1] = 0.0f; outQ[2] = 0.0f; outQ[3] = 1.0f;
        return;
    }
    float inv = 1.0f / std::sqrt(lenSq);
    float vx = v[0] * inv, vy = v[1] * inv, vz = v[2] * inv;
    float w = 1.0f + vx;
    if (w < 1e-6f) {
        outQ[0] = 0.0f; outQ[1] = 0.0f; outQ[2] = 1.0f; outQ[3] = 0.0f;
        return;
    }
    float qx = 0.0f, qy = -vz, qz = vy, qw = w;
    float qInv = 1.0f / std::sqrt(qy * qy + qz * qz + qw * qw);
    outQ[0] = qx;
    outQ[1] = qy * qInv;
    outQ[2] = qz * qInv;
    outQ[3] = qw * qInv;
}

// Rate-independent box-mode alignment matching src/phys/rate.cpp (P11) so our 0x10D0780 replacement
// remains invariant across 31..3968 Hz.
inline double BoxAlignmentAngle(double sine, double correction, double r) {
    if (!(correction > 0.0) || !(r > 0.0)) return 0.0;
    double initial = std::asin(std::clamp(sine, 0.0, 1.0));
    double angle = initial, cap = correction;
    while (r >= 1.0 && angle > 0.0) {
        angle -= std::min(cap, std::sin(angle));
        r -= 1.0;
    }
    if (r > 0.0 && angle > 0.0) {
        double step = std::sin(angle);
        if (cap < step * (1.0 - 1e-6)) angle -= r * cap;
        else angle *= std::pow(std::max(0.0, 1.0 - step / angle), r);
    }
    return initial - angle;
}

inline float BoxSpinStep(float axis[3], const float omega[3], float sine, float dt) {
    if (!(dt > 0.0f)) return 0.0f;
    double r = (double)dt / ub::kStockDt;
    double ref2 = 0.0, align2 = 0.0;
    for (int i = 0; i < 3; ++i) {
        double delta = (double)axis[i] + (double)omega[i] * ub::kStockDt;
        ref2 += delta * delta;
        align2 += (double)axis[i] * (double)axis[i];
    }
    if (ref2 <= 1e-6) return 0.0f;
    double len = std::sqrt(align2);
    double scale = (len > 0.0) ? BoxAlignmentAngle((double)sine, len, r) / len : 0.0;
    double mag2 = 0.0;
    for (int i = 0; i < 3; ++i) {
        axis[i] = (float)((double)omega[i] * (double)dt + (double)axis[i] * scale);
        mag2 += (double)axis[i] * (double)axis[i];
    }
    if (!(mag2 > 0.0)) return 0.0f;
    double mag = std::sqrt(mag2);
    for (int i = 0; i < 3; ++i) axis[i] = (float)((double)axis[i] / mag);
    return (float)std::min(mag, 2.5 * r);
}

// ---- debris classification (pure string + structural helpers, tested offline)

inline bool ContainsAsciiCI(const char* hay, const char* needle) {
    if (!hay || !needle || !*needle) return false;
    for (const char* p = hay; *p; ++p) {
        const char* a = p;
        const char* b = needle;
        while (*a && *b && std::tolower((unsigned char)*a) == std::tolower((unsigned char)*b)) {
            ++a; ++b;
        }
        if (!*b) return true;
    }
    return false;
}

inline bool HasExcludedEffectToken(const char* name) {
    static const char* const kDeny[] = {
        "smoke", "steam", "mist", "fog", "dust", "puff", "cloud",
        "muzzle", "flash", "spark", "ember", "fire", "flame",
        "blood", "water", "splash", "rain", "drop", "liquid",
        "flare", "tracer", "glow", "beam", "laser", "hud", "checkpoint", "wind", "breath"
    };
    for (const char* tok : kDeny) if (ContainsAsciiCI(name, tok)) return true;
    return false;
}

inline bool HasDebrisToken(const char* name) {
    static const char* const kAllow[] = {
        "glass", "glas", "shard", "debris", "splinter", "wood", "plaster",
        "paper", "cloth", "fabric", "brick", "concrete", "tile", "ceramic",
        "chunk", "chip", "rubble", "shatter", "shell", "casing", "trash", "leaf", "leaves", "cardboard"
    };
    for (const char* tok : kAllow) if (ContainsAsciiCI(name, tok)) return true;
    return false;
}

// PhysX mesh emitter: solid 3D static mesh simulated with NO_PARTICLE_INTERACTION (not SPH fluid),
// static world collision enabled, gravity enabled, and mesh/emitter names free of excluded tokens.
// Litter in the wind is not debris: the levels give it an upward push of 760 to 800 against a gravity of 800, so it drifts wherever a wind zone
// blows it, and new pieces keep coming. Kept longer and laid down like glass, it piled up by the thousand and no wind could move it any more.
constexpr float kCarriedByAir = 700.0f;
inline bool ClassifyMeshPhysX(bool hasMesh, int simMethod, bool staticCollision, bool disableGravity, float extAccelZ,
                              const char* meshName, const char* emitterName) {
    if (!hasMesh || simMethod != 1 || !staticCollision || disableGravity || extAccelZ > kCarriedByAir) return false;
    if (HasExcludedEffectToken(meshName) || HasExcludedEffectToken(emitterName)) return false;
    return true;
}

// PhysX sprite emitter: stricter — must be non-SPH, colliding, gravity-bound, non-rising, AND
// explicitly match a solid-debris token in emitter or material name (never smoke/dust/sparks/blood/water).
inline bool ClassifySpritePhysX(int simMethod, bool staticCollision, bool disableGravity, float extAccelZ,
                                const char* emitterName, const char* materialName) {
    if (simMethod != 1 || !staticCollision || disableGravity || extAccelZ > 0.0f) return false;
    if (HasExcludedEffectToken(emitterName) || HasExcludedEffectToken(materialName)) return false;
    return HasDebrisToken(emitterName) || HasDebrisToken(materialName);
}

// Non-PhysX CPU mesh emitter: must have StaticMesh + ParticleModuleCollision / TdParticleModuleCollision.
// TdParticleModuleCollision (glass shatter & bullet shells) always qualifies unless denied by name;
// plain ParticleModuleCollision qualifies when it freezes/halts on impact (not EPCC_Kill = 0) and isn't denied.
inline bool ClassifyCpuMesh(bool hasMesh, bool hasTdCollision, bool hasBaseCollision, int collisionCompletion,
                            const char* meshName, const char* emitterName) {
    if (!hasMesh) return false;
    if (!hasTdCollision && !(hasBaseCollision && collisionCompletion != 0)) return false;
    if (HasExcludedEffectToken(meshName) || HasExcludedEffectToken(emitterName)) return false;
    return true;
}

// Simple pieces without collision, among them some of the biggest of a broken window. They would fall through the floor, so they keep their
// original lifetime, but they shrink away at its end like all others instead of vanishing in mid-air.
constexpr float kLooseFade = 0.4f;
inline bool IsLoosePiece(const char* meshName, const char* emitterName) {
    if (HasExcludedEffectToken(meshName) || HasExcludedEffectToken(emitterName) || ContainsAsciiCI(emitterName, "spawn")) return false;
    for (const char* n : { meshName, emitterName }) for (const char* tok : { "piece", "shard", "splinter", "debris", "chip", "chunk" }) if (ContainsAsciiCI(n, tok)) return true;
    return false;
}

// ---- engine object name lookup (zero allocations, game thread only)

constexpr uintptr_t kGObjects = 0x204A344;
constexpr uintptr_t kGNames = 0x204E7D8;
constexpr uintptr_t kVtblMeshPhysX = 0x1CBF0C8;
constexpr uintptr_t kVtblSpritePhysX = 0x1CBF1B0;
constexpr uintptr_t kVtblCpuMesh = 0x1CBE130;
constexpr uintptr_t kVtblTypeDataMesh = 0x1C631B0;
constexpr uintptr_t kVtblTypeDataMeshPhysX = 0x1CA88C8;
constexpr uintptr_t kVtblTypeDataPhysX = 0x1CA8748;
constexpr uintptr_t kVtblCollision = 0x1C9F5D8;
constexpr uintptr_t kVtblTdCollision = 0x1D2B7C0;
constexpr uintptr_t kVtblSetMesh = 0x1CC13D0;
constexpr uintptr_t kVtblSetSprite = 0x1CC1D40;

void ReadFNameAscii(int nameIdx, char* out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = 0;
    int count = ub::Global<int>(kGNames + 4);
    if (nameIdx < 0 || nameIdx >= count) return;
    char* entry = ub::Global<char**>(kGNames)[nameIdx];
    if (!entry) return;
    const wchar_t* w = (const wchar_t*)(entry + 0x10);
    size_t i = 0;
    while (i + 1 < cap && w[i]) {
        wchar_t ch = w[i];
        out[i] = (ch < 128) ? (char)ch : '?';
        ++i;
    }
    out[i] = 0;
}

void ReadObjName(const void* obj, char* out, size_t cap) {
    if (!obj) { if (out && cap) out[0] = 0; return; }
    ReadFNameAscii(ub::At<int>(obj, 0x2C), out, cap);
}

// ---- per-emitter classification cache (fixed hash table, zero heap allocs)

// Levels are streamed in and out, and memory is used again: the address alone does not prove that it is still the same emitter.
struct EmitterId {
    const void* at; int index, name, number, emitterName; const void *outer, *levels;
    bool operator==(const EmitterId&) const = default;
};
EmitterId IdOf(const void* e) { return { e, ub::At<int>(e, 0x04), ub::At<int>(e, 0x2C), ub::At<int>(e, 0x30), ub::At<int>(e, 0x3C), ub::At<void*>(e, 0x28), ub::At<void*>(e, 0x94) }; }
struct EmitterCacheEntry {
    EmitterId key;
    uint8_t kind; // 0 = not debris, 1 = MeshPhysX, 2 = SpritePhysX, 3 = CpuMesh, 4 = loose piece, only shrinks
};
EmitterCacheEntry g_emitterCache[512];

uint8_t ClassifyEmitterInstance(void* inst) {
    if (!inst) return 0;
    uintptr_t vt = *(uintptr_t*)inst;
    void* tmpl = ub::At<void*>(inst, 0x04); // UParticleEmitter* SpriteTemplate
    if (!tmpl) return 0;
    auto& slot = g_emitterCache[((uintptr_t)tmpl >> 4) % _countof(g_emitterCache)];
    const EmitterId id = IdOf(tmpl);
    if (slot.key == id) return slot.kind;

    char emName[64] = {};
    ReadFNameAscii(ub::At<int>(tmpl, 0x3C), emName, sizeof emName); // ParticleEmitter.EmitterName

    uint8_t result = 0;
    if (vt == kVtblMeshPhysX) {
        void* td = ub::At<void*>(inst, 0x158); // UParticleModuleTypeDataMeshPhysX*
        void* ps = td ? ub::At<void*>(td, 0x60) : nullptr;
        void* mesh = td ? ub::At<void*>(td, 0x54) : nullptr;
        char meshName[64] = {};
        ReadObjName(mesh, meshName, sizeof meshName);
        if (ps && ClassifyMeshPhysX(mesh != nullptr,
                                    (int)ub::At<uint8_t>(ps, 0x6C),
                                    (ub::At<uint32_t>(ps, 0x54) & 4u) != 0,
                                    (ub::At<uint32_t>(ps, 0x54) & 2u) != 0,
                                    ub::At<float>(ps, 0x68),
                                    meshName, emName)) {
            result = 1;
        }
    } else if (vt == kVtblSpritePhysX) {
        void* td = ub::At<void*>(inst, 0x138); // UParticleModuleTypeDataPhysX*
        void* ps = td ? ub::At<void*>(td, 0x54) : nullptr;
        void* lod = ub::At<void*>(inst, 0x10);
        void* req = lod ? ub::At<void*>(lod, 0x48) : nullptr;
        void* mat = req ? ub::At<void*>(req, 0x54) : nullptr;
        char matName[64] = {};
        ReadObjName(mat, matName, sizeof matName);
        if (ps && ClassifySpritePhysX((int)ub::At<uint8_t>(ps, 0x6C),
                                      (ub::At<uint32_t>(ps, 0x54) & 4u) != 0,
                                      (ub::At<uint32_t>(ps, 0x54) & 2u) != 0,
                                      ub::At<float>(ps, 0x68),
                                      emName, matName)) {
            result = 2;
        }
    } else if (vt == kVtblCpuMesh) {
        void* lod = ub::At<void*>(inst, 0x10);
        void* td = lod ? ub::At<void*>(lod, 0x58) : nullptr;
        if (td && *(uintptr_t*)td == kVtblTypeDataMesh) {
            void* mesh = ub::At<void*>(td, 0x54);
            char meshName[64] = {};
            ReadObjName(mesh, meshName, sizeof meshName);
            bool hasTdCol = false, hasBaseCol = false;
            int compOpt = 0;
            void** upd = ub::At<void**>(lod, 0x78);
            int updNum = ub::At<int>(lod, 0x7C);
            for (int i = 0; i < updNum; ++i) {
                void* m = upd[i];
                if (!m || (ub::At<uint8_t>(m, 0x3C) & 0x20) == 0) continue; // bEnabled
                uintptr_t mvt = *(uintptr_t*)m;
                if (mvt == kVtblTdCollision) { hasTdCol = true; break; }
                if (mvt == kVtblCollision) {
                    hasBaseCol = true;
                    compOpt = (int)ub::At<uint8_t>(m, 0xA8);
                }
            }
            if (ClassifyCpuMesh(mesh != nullptr, hasTdCol, hasBaseCol, compOpt, meshName, emName)) {
                result = 3;
            }
        }
    }
    if (!result && vt != kVtblMeshPhysX && vt != kVtblSpritePhysX) {
        void* lod = ub::At<void*>(inst, 0x10); void* td = lod ? ub::At<void*>(lod, 0x58) : nullptr; char meshName[64] = {};
        if (vt == kVtblCpuMesh && td && *(uintptr_t*)td == kVtblTypeDataMesh) ReadObjName(ub::At<void*>(td, 0x54), meshName, sizeof meshName);
        if (IsLoosePiece(meshName, emName)) result = 4;
    }
    slot = { id, result };
    static const bool list = ub::CfgBool("Harness", "DebrisKinds", false);          // test runs: every kind of effect once, and whether its pieces stay
    if (list) {
        char path[160]; ub::ObjectPath(tmpl, path, sizeof path); void* lod = ub::At<void*>(inst, 0x10); void* td = lod ? ub::At<void*>(lod, 0x58) : nullptr; char mesh[80] = "-";
        if (vt == kVtblMeshPhysX || vt == kVtblCpuMesh) if (void* m = td ? ub::At<void*>(td, 0x54) : nullptr) ReadObjName(m, mesh, sizeof mesh);
        if (void* m = (vt == kVtblMeshPhysX || vt == kVtblCpuMesh) && td ? ub::At<void*>(td, 0x54) : nullptr) { char l[500]; int n = 0; for (int o = 0x74; o < 0xC4; o += 4) n += sprintf_s(l + n, sizeof l - n, "%X:%.3g ", o, ub::At<float>(m, o)); ub::Log("mesh numbers %s: %s", mesh, l); }
        ub::Log("effect kind %d %s %s | %s | mesh %s", result, vt == kVtblMeshPhysX ? "PhysX mesh" : vt == kVtblSpritePhysX ? "PhysX flat" : vt == kVtblCpuMesh ? "mesh" : "other", emName, path, mesh);
    }

    // Ensure MaxDrawCount on classified debris emitters does not silently clip lingering shards.
    if (result != 0 && result != 4 && g_lifetimeFactor > 1.0f) {
        void* lod = ub::At<void*>(inst, 0x10);
        void* req = lod ? ub::At<void*>(lod, 0x48) : nullptr;
        if (req && (ub::At<uint32_t>(req, 0x5C) & 0x200u) != 0) {
            int& maxDraw = ub::At<int>(req, 0xA8);
            maxDraw = RaisedLimit(maxDraw, g_debrisMax);
        }
    }
    return result;
}

// ---- per-FPhysXParticleSet sidecar (tracks rest state, cached transforms, SizeMultiplyLife LUT)

constexpr int kMaxDebrisSets = 512;  // solid pieces share one set per kind, but every effect with flat ones has its own
constexpr int kSizeLutSamples = 65; // [0..64] -> t = k / 64.0f

struct MeshSlotState {
    float restTimer;
    float lastPos[3];
    float lastCurveT;
    uint8_t resting;
    uint8_t hasCached;
    uint8_t moving;     // from differs from the newest transform
    uint8_t woken;      // 0 original, 1 woken, 2 and up also identify a harness probe
    uint8_t homed;      // test runs: home is set
    uint8_t windWake, windSample;
    float home[3];      // test runs: where it lay, in metres
    float kicked[3], kickAge, kickSpeed;     // test runs: where the last kick began, seconds since (0 = none open), and its first speed
    float still;        // seconds without real movement
    float from[12];     // drawn transform when the newest step arrived (sprites: position only)
};
struct Laid { float left, total; };         // seconds until it is gone, and its whole lifetime
struct WakePose { float q[4], scale[3]; uint8_t probe, homed; float home[3]; };
struct Box { float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f }; };

struct DebrisSetState {
    void* set;          // FPhysXParticleSetMesh* or FPhysXParticleSetSprite*
    bool isMesh;
    bool classified;
    bool isDebris;
    bool dirty;
    bool cacheValid;
    int cachedCount;

    // Cached SizeMultiplyLife LUT (eliminates per-particle virtual 0x116A380 calls)
    void* sizeMod;
    uint32_t sizeMask;
    bool sizeIsConstant;
    float tauHold;
    float sizeLut[kSizeLutSamples][3];

    // Contiguous arrays mirrored 1:1 with FPhysXParticleSet::RenderParticles
    int capacity;
    MeshSlotState* slots;
    float* flatTransforms; // newest transforms, 12 floats (48 bytes) per particle

    double stepAt;         // glide clock when the newest step arrived
    float stepLength;
    int movingCount, restingCount;

    // Pieces taken out of the simulation. `laidFull` is their full-size transform, `laidDrawn` the one to draw (smaller while they fade).
    std::vector<Laid> laid; std::vector<float> laidFull, laidDrawn; Box laidBox;
    wake::Positions positions;
    std::vector<WakePose> poses;
    unsigned windChecked;
    int woken;
    double ticked;         // glide clock when one of the effects was updated last
    const void* keeper;    // component of the effect that draws the lying pieces
};

DebrisSetState g_sets[kMaxDebrisSets];
void* g_setKeys[kMaxDebrisSets]; int g_setTop;       // g_sets[i].set once more, close together for the search, and the end of the used part
float g_stepped;                                     // length of the effects step that arrived in this frame, 0 if none did
float g_wakeDt;                                      // one search due at the next safe submission point
int g_wakeActive, g_sleepers;
wake::Budget g_budget;
wake::Wind g_wind;
void* g_windManager;
struct WakeStats { int total, most, wind; double us, worst; } g_wakeStats;
int g_ways[4]; float g_waySpeed[4];                  // test runs: one second after a kick, less than 10 cm, 50 cm, 2 m away, farther
int g_shifted; float g_shiftedBy;                    // test runs: pieces that lie at least 10 cm from where they lay before, and all these ways together (m)
int g_kicked;                                        // pieces that lay still and move again, with and without DebrisRests

void FreeSetState(DebrisSetState& st) {
    g_wakeActive -= st.woken;
    g_sleepers -= st.positions.count;
    if (size_t i = &st - g_sets; i < kMaxDebrisSets) { g_setKeys[i] = nullptr; while (g_setTop > 0 && !g_setKeys[g_setTop - 1]) --g_setTop; }
    if (st.slots) { delete[] st.slots; st.slots = nullptr; }
    if (st.flatTransforms) { delete[] st.flatTransforms; st.flatTransforms = nullptr; }
    st = {};
}

DebrisSetState* FindSetState(void* set) {
    if (set) for (int i = 0; i < g_setTop; ++i) if (g_setKeys[i] == set) return &g_sets[i];
    return nullptr;
}

DebrisSetState* GetOrCreateSetState(void* set) {
    if (auto* st = FindSetState(set)) return st;
    for (int i = 0; i < kMaxDebrisSets; ++i) {
        if (!g_setKeys[i]) {
            DebrisSetState& st = g_sets[i]; g_setKeys[i] = set; g_setTop = std::max(g_setTop, i + 1);
            st = {};
            st.set = set;
            st.isMesh = (*(uintptr_t*)set == kVtblSetMesh);
            st.dirty = true;
            st.tauHold = kDefaultTauHold;
            return &st;
        }
    }
    return nullptr;
}

ub::MemoryWarning noDebrisMemory;
bool EnsureSetCapacity(DebrisSetState& st, int want) {
    if (want <= st.capacity) return true;
    int cap = std::max(want, st.capacity ? st.capacity * 2 : 64);
    if (size_t(cap) > SIZE_MAX / std::max(sizeof(MeshSlotState), sizeof(float) * 12)) {
        noDebrisMemory("debris"); return false;
    }
    std::unique_ptr<MeshSlotState[]> newSlots(new(std::nothrow) MeshSlotState[cap]());
    std::unique_ptr<float[]> newTrans(newSlots ? new(std::nothrow) float[size_t(cap) * 12]() : nullptr);
    if (!newTrans) { noDebrisMemory("debris"); return false; }
    if (st.slots) {
        std::memcpy(newSlots.get(), st.slots, (size_t)st.capacity * sizeof(MeshSlotState));
        delete[] st.slots;
    }
    if (st.flatTransforms) {
        std::memcpy(newTrans.get(), st.flatTransforms, (size_t)st.capacity * 12 * sizeof(float));
        delete[] st.flatTransforms;
    }
    st.slots = newSlots.release();
    st.flatTransforms = newTrans.release();
    st.capacity = cap;
    return true;
}

// One line for each kind of piece, so that a log tells what stays on the floor and what the wind keeps.
void SayKind(void* td, bool debris) {
    static void* said[64]; static int n; if (n >= 64) return;
    for (int i = 0; i < n; ++i) if (said[i] == td) return;
    said[n++] = td; char mesh[64] = {}, system[64] = {}; void* ps = ub::At<void*>(td, 0x60); ReadObjName(ub::At<void*>(td, 0x54), mesh, sizeof mesh); ReadObjName(ps, system, sizeof system);
    ub::Log("debris: %s of %s, upward push %.0f: %s", mesh, system, ps ? ub::At<float>(ps, 0x68) : 0.f, debris ? "stays where it falls" : "left to the game");
}
bool ClassifySet(DebrisSetState& st) {
    if (st.classified) return st.isDebris;
    void* set = st.set;
    if (!set) return false;
    if (st.isMesh) {
        void* td = ub::At<void*>(set, 0x40); // UParticleModuleTypeDataMeshPhysX*
        void* renderInst = ub::At<void*>(set, 0x44);
        if (!td || !renderInst) return false;
        void* firstEm = (ub::At<int>(renderInst, 0x0C) > 0 && ub::At<void**>(renderInst, 0x08))
            ? *ub::At<void**>(renderInst, 0x08) : nullptr;
        if (firstEm) {
            st.isDebris = (ClassifyEmitterInstance(firstEm) == 1);
            st.classified = true; SayKind(td, st.isDebris);
            return st.isDebris;
        }
        // Fallback if EmitterInstances not yet populated at AddParticle time
        void* ps = ub::At<void*>(td, 0x60);
        void* mesh = ub::At<void*>(td, 0x54);
        char meshName[64] = {};
        ReadObjName(mesh, meshName, sizeof meshName);
        if (ps) {
            st.isDebris = ClassifyMeshPhysX(mesh != nullptr,
                                            (int)ub::At<uint8_t>(ps, 0x6C),
                                            (ub::At<uint32_t>(ps, 0x54) & 4u) != 0,
                                            (ub::At<uint32_t>(ps, 0x54) & 2u) != 0,
                                            ub::At<float>(ps, 0x68),
                                            meshName, "");
            st.classified = true; SayKind(td, st.isDebris);
        }
    } else if (*(uintptr_t*)set == kVtblSetSprite) {
        void* em = ub::At<void*>(set, 0x44); // FParticleSpritePhysXEmitterInstance*
        if (em) {
            st.isDebris = (ClassifyEmitterInstance(em) == 2);
            st.classified = true;
        }
    } else {
        st.classified = true;
        st.isDebris = false;
    }
    return st.isDebris;
}

void BuildSizeLut(DebrisSetState& st, void* sizeMod, void* component) {
    st.sizeMod = sizeMod;
    if (!sizeMod) {
        st.sizeMask = 0;
        st.sizeIsConstant = true;
        st.tauHold = kDefaultTauHold;
        return;
    }
    auto getVec = (void*(__fastcall*)(void*, void*, float*, float, void*, int))0x116A380;
    st.sizeMask = ub::At<uint32_t>(sizeMod, 0x70);
    float mags[kSizeLutSamples];
    bool same = true;
    for (int k = 0; k < kSizeLutSamples; ++k) {
        float t = (float)k / (float)(kSizeLutSamples - 1);
        float v[3] = { 1.0f, 1.0f, 1.0f };
        getVec((char*)sizeMod + 0x54, nullptr, v, t, component, 0);
        st.sizeLut[k][0] = (st.sizeMask & 1u) ? v[0] : 1.0f;
        st.sizeLut[k][1] = (st.sizeMask & 2u) ? v[1] : 1.0f;
        st.sizeLut[k][2] = (st.sizeMask & 4u) ? v[2] : 1.0f;
        mags[k] = std::max({ std::fabs(st.sizeLut[k][0]), std::fabs(st.sizeLut[k][1]), std::fabs(st.sizeLut[k][2]) });
        if (k > 0) {
            for (int c = 0; c < 3; ++c) {
                if (std::fabs(st.sizeLut[k][c] - st.sizeLut[0][c]) > 1e-4f) same = false;
            }
        }
    }
    st.sizeIsConstant = same;
    st.tauHold = same ? kDefaultTauHold : DetectCurvePlateau(mags, kSizeLutSamples);
}

inline void SampleSizeLut(const DebrisSetState& st, float tau, float out[3]) {
    if (!st.sizeMod) { out[0] = out[1] = out[2] = 1.0f; return; }
    if (st.sizeIsConstant) {
        out[0] = st.sizeLut[0][0]; out[1] = st.sizeLut[0][1]; out[2] = st.sizeLut[0][2];
        return;
    }
    float f = std::clamp(tau, 0.0f, 1.0f) * (float)(kSizeLutSamples - 1);
    int i0 = (int)f;
    if (i0 >= kSizeLutSamples - 1) {
        out[0] = st.sizeLut[kSizeLutSamples - 1][0];
        out[1] = st.sizeLut[kSizeLutSamples - 1][1];
        out[2] = st.sizeLut[kSizeLutSamples - 1][2];
        return;
    }
    float a = f - (float)i0;
    for (int c = 0; c < 3; ++c) {
        out[c] = st.sizeLut[i0][c] + (st.sizeLut[i0 + 1][c] - st.sizeLut[i0][c]) * a;
    }
}

// ---- the picture
Sight g_sight;
void UpdateSight() {                                         // PlayerController.PlayerCamera.CameraCache.POV: place, rotation, field of view
    g_sight.on = false; char* e = ub::Global<char*>(0x1FF8B20); if (!e || ub::At<int>(e, 0x2C0) < 1) return;
    char* lp = **(char***)(e + 0x2BC); char* pc = lp ? ub::At<char*>(lp, 0x40) : nullptr; char* cam = pc ? ub::At<char*>(pc, 0x2D0) : nullptr; if (!cam) return;
    g_sight.Set(&ub::At<float>(cam, 0x4D4), &ub::At<int>(cam, 0x4E0), ub::Shared().shownFov > 0 ? ub::Shared().shownFov : ub::At<float>(cam, 0x4EC), (float)ub::Global<unsigned>(0x1FFCC1C), (float)ub::Global<unsigned>(0x1FFCC20));
}

// ---- test runs, UNBOUND_Harness_DebrisSight=1: how large are pieces in the picture when they begin to go, and why do they go?
bool g_tally; enum Why { Fell, FlyingLimit, LyingLimit, FlyingAge, LyingAge, whys };
int g_tallied[whys][7];                                      // outside the picture, below 1, 2, 4, 8, 16 pixels, larger
int Class(float px) { int k = 0; if (px > 0) for (k = 1; k < 6 && px >= (float)(1 << (k - 1)); ++k) {} return k; }
// Radius of a piece from its transform: the ball around its mesh (UStaticMesh.Bounds) times the largest scale.
float MeshRadius(const void* set) { void* td = set ? ub::At<void*>(set, 0x40) : nullptr; void* m = td ? ub::At<void*>(td, 0x54) : nullptr; return m ? ub::At<float>(m, 0xA8) : 0; }
float Radius(const void* set, const float* t) { float s = 0; for (int r = 3; r < 12; r += 3) s = std::max(s, t[r]*t[r] + t[r+1]*t[r+1] + t[r+2]*t[r+2]); return MeshRadius(set) * std::sqrt(s); }
float CpuMeshRadius(void* inst) { void* lod = ub::At<void*>(inst, 0x10); void* td = lod ? ub::At<void*>(lod, 0x58) : nullptr; void* m = td ? ub::At<void*>(td, 0x54) : nullptr; return m ? ub::At<float>(m, 0xA8) : 0; }
char* GetWorldInfo();
void Tally(Why w, const void* set, const float* t) {
    if (!g_tally) return; float px = g_sight.on ? g_sight.Size(t, Radius(set, t)) : 0; ++g_tallied[w][Class(px)]; if (px < 2) return;
    float x, y; g_sight.Place(t, x, y); char* wi = GetWorldInfo(); float d = 0; for (int i = 0; i < 3; ++i) d += (t[i] - g_sight.eye[i]) * (t[i] - g_sight.eye[i]);
    ub::Log("gone: %.3f s why %d at %.3f %.3f size %.1f distance %.1f m", wi ? ub::At<float>(wi, 0xC34) : 0, w, x, y, px, std::sqrt(d) / 50);
}
struct Simple { const void* tmpl; uint8_t kind; int n[7]; float life, speed; char name[150]; } g_simple[128];
void TallySimple(void* inst, float dt, uint8_t kind) {       // everything that is not in PhysX
    if (!g_tally || dt <= 0) return;
    const void* tmpl = ub::At<void*>(inst, 0x04); Simple* s = nullptr; for (auto& x : g_simple) if (x.tmpl == tmpl || !x.tmpl) { s = &x; break; } if (!s) return;
    if (!s->tmpl) { s->tmpl = tmpl; s->kind = kind; ub::ObjectPath(tmpl, s->name, sizeof s->name); }
    int active = ub::At<int>(inst, 0xC4), stride = ub::At<int>(inst, 0xC0); uint16_t* ix = ub::At<uint16_t*>(inst, 0x34); uint8_t* data = ub::At<uint8_t*>(inst, 0x30); if (!ix || !data) return;
    const bool mesh = *(uintptr_t*)inst == kVtblCpuMesh;
    for (int i = 0; i < active; ++i) {
        const uint8_t* p = data + (size_t)ix[i] * (size_t)stride; float inv = ub::At<float>(p, 0x1C); if (inv <= 0) continue;
        float left = (1 - ub::At<float>(p, 0x0C)) / inv; if (left > .4f || left + dt <= .4f) continue;       // begins its last 0.4 s now
        const float* v = &ub::At<float>(p, 0x30); ++s->n[ub::At<float>(p, 0x6C) < .1f && !mesh ? 0 : Class(g_sight.on ? g_sight.Size(&ub::At<float>(p, 0x10), std::fabs(ub::At<float>(p, 0x50)) * (mesh ? CpuMeshRadius(inst) : .5f)) : 0)];
        s->life = 1 / inv; s->speed = std::sqrt(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]) / 50;
    }
}
void SayTally() {
    if (!g_tally) return;
    static const char* names[whys] = { "far and falling", "limit of flying ones", "limit of lying ones", "old, flying", "old, lying" };
    for (int w = 0; w < whys; ++w) { int* n = g_tallied[w]; ub::Log("sight: %-22s out %d | <1 %d | <2 %d | <4 %d | <8 %d | <16 %d | larger %d", names[w], n[0], n[1], n[2], n[3], n[4], n[5], n[6]); }
    for (auto& s : g_simple) if (s.tmpl) { int* n = s.n; if (n[1] + n[2] + n[3] + n[4] + n[5] + n[6] || (n[0] && strstr(s.name, "Glass"))) ub::Log("sight: simple, kind %d, life %.1f s, %.0f m/s: out %d | <1 %d | <2 %d | <4 %d | <8 %d | <16 %d | larger %d | %s", s.kind, s.life, s.speed, n[0], n[1], n[2], n[3], n[4], n[5], n[6], s.name); }
}

// ---- pieces that disappear while they are still visible, and why. This must stay at 0.
bool g_layingDown; int g_popped, g_poppedLying;
constexpr float kLastMoment = 0.9999f;               // shrunk to nothing, and gone with the next effects step
double g_cleared;                                     // when that was. Without effects physics no step ever comes
int g_clear;                                         // a restart takes every piece with it: 1 = asked for, 2 = until the next effects step has passed
void Popped(DebrisSetState& st, void* set, int i) {
    if (g_layingDown || g_clear || !st.isMesh || !st.isDebris || !st.slots || i < 0 || i >= st.capacity || !st.slots[i].hasCached) return;
    const uint8_t* p = ub::At<uint8_t*>(set, 0x08) + (size_t)i * (size_t)ub::At<int>(set, 0x04); const float* t = st.flatTransforms + (size_t)i * 12u;
    float drawn = std::sqrt(t[3]*t[3] + t[4]*t[4] + t[5]*t[5]), full = std::fabs(ub::At<float>(p, 0x34)); if (full <= 0 || drawn < .25f * full) return;
    static int said; float inv = ub::At<float>(p, 0x08), rel = ub::At<float>(p, 0x0C); const float* v = st.slots[i].lastPos;
    if (++g_popped && said < 40) { ++said; ub::Log("debris: a piece vanished at %.0f %% size, age %.2f of %.2f s, still %.2f s, resting %d, at %.0f %.0f %.0f", 100 * drawn / full, inv > 0 ? rel / inv : 0, inv > 0 ? 1 / inv : 0, st.slots[i].still, st.slots[i].resting, v[0]*50, v[1]*50, v[2]*50); }
}
void PoppedLying(DebrisSetState& st, const char* why) {
    if (st.laid.empty()) return;
    g_poppedLying += (int)st.laid.size(); ub::Log("debris: %d lying pieces vanished: %s", (int)st.laid.size(), why);
}

// EmitterPool +0x1D0: the effects in use, oldest first. When MaxActiveEffects of them are, the next one takes the place of the first (0xEF4710).
// Whoever draws lying pieces goes to the end of the line.
template<class Keeps> inline int Protect(void** line, int n, Keeps keeps) {
    int free = 0; while (free < n && !keeps(line[free])) ++free;
    const int first = free;
    for (int i = free; i < n; ++i) if (!keeps(line[i])) std::rotate(line + free, line + i, line + i + 1), ++free;
    return free == n ? 0 : free - first;                                 // effects that moved ahead
}
void ProtectKeepers(char* wi) {
    void* pool = ub::At<void*>(wi, 0xD90); if (!pool) return;
    void** line = ub::At<void**>(pool, 0x1D0); const int n = ub::At<int>(pool, 0x1D4);
    if (!line || n < ub::At<int>(pool, 0x1DC) - 16) return;
    Protect(line, n, [](const void* c) { for (int i = 0; i < g_setTop; ++i) if (g_sets[i].set && g_sets[i].keeper == c && !g_sets[i].laid.empty()) return true; return false; });
}

void ForgetLaid(DebrisSetState& st) {
    g_sleepers -= st.positions.count; st.laid.clear(); st.laidFull.clear(); st.laidDrawn.clear(); st.positions = {}; st.poses.clear(); st.laidBox = {}; st.dirty = true;
}

// Lying pieces are drawn by an effect of their kind. Is there still one? A sleeping one counts: it wakes up as soon as it is in the picture.
void CountOrphans() {
    for (int i = 0; i < g_setTop; ++i) if (auto& st = g_sets[i]; st.set && !st.laid.empty() && ub::Shared().glideClock - st.ticked > .25) {
        void* render = ub::At<void*>(st.set, 0x44); void** all = render ? ub::At<void**>(render, 0x08) : nullptr; bool sleeps = false;
        for (int k = 0; all && k < ub::At<int>(render, 0x0C); ++k) if (void* c = all[k] ? ub::At<void*>(all[k], 0x08) : nullptr) sleeps |= (ub::At<uint32_t>(c, 0x1E4) & (kIsActive | kAsleep)) == (kIsActive | kAsleep);
        if (sleeps) continue;
        PoppedLying(st, "no effect of their kind runs any more");
        ForgetLaid(st);
    }
}

void KickEnds(MeshSlotState& s, float x, float y, float z);
// ---- lying pieces
int g_held; float g_heldSpeed, g_heldStill;
int g_laidDown, g_lost;                                            // for the log
void RemoveLaid(DebrisSetState& st, size_t i) {
    size_t last = st.laid.size() - 1;
    if (i != last) {
        st.laid[i] = st.laid[last];
        memcpy(&st.laidFull[i*12], &st.laidFull[last*12], 48);
        memcpy(&st.laidDrawn[i*12], &st.laidDrawn[last*12], 48);
    }
    if (st.positions.count) {
        st.positions.Erase((int)i); --g_sleepers;
        st.poses[i] = st.poses[last]; st.poses.pop_back();
    }
    st.laid.pop_back(); st.laidFull.resize(last*12); st.laidDrawn.resize(last*12);
    if (!last && !st.woken) st.laidBox = {};
}
void AgeLaid(DebrisSetState& st, float dt) {
    for (size_t i = 0; i < st.laid.size(); ) {
        Laid& l = st.laid[i]; l.left -= dt;
        if (l.left <= g_fadeSeconds && l.left + dt > g_fadeSeconds) {         // its time is over: it goes when nobody looks
            if (g_sight.Sees(&st.laidFull[i*12], Radius(st.set, &st.laidFull[i*12]))) l.left = g_fadeSeconds + 0.25f;
            else Tally(LyingAge, st.set, &st.laidFull[i*12]);
        }
        if (l.left <= 0) { RemoveLaid(st, i); continue; }
        if (float f = FadeScale(l.left, g_fadeSeconds, l.total); f < 1) for (int k = 3; k < 12; ++k) st.laidDrawn[i*12 + k] = st.laidFull[i*12 + k] * f;
        ++i;
    }
}
void LayDown(DebrisSetState& st, void* set, float dt, const uint8_t* phys) {
    int stride = ub::At<int>(set, 0x04);
    auto remove = (void(__fastcall*)(void*, void*, int, int))ub::VT(set, 0x0C);   // FPhysXParticleSet::RemoveParticle(index, delete from PhysX)
    for (int i = ub::At<int>(set, 0x10) - 1; i >= 0; --i) {
        MeshSlotState& slot = st.slots[i];
        const uint8_t* p = ub::At<uint8_t*>(set, 0x08) + (size_t)i * (size_t)stride;
        float invLife = ub::At<float>(p, 0x08), left = invLife > 0 ? (1 - ub::At<float>(p, 0x0C)) / invLife : 0;
        if (!slot.hasCached || !MayBeLaidDown(slot.resting, slot.still) || left <= 0) continue;
        if (!FullSize(left, 1 / invLife, g_fadeSeconds, st.sizeIsConstant || slot.woken, slot.lastCurveT, st.tauHold)) continue;
        const float* t = st.flatTransforms + (size_t)i * 12u;
        unsigned tried = 0;
        if (g_wind.count && phys) {
            // LayDown precedes this step's mesh update. Check the new sample too, before removing
            // a shard that has just started sliding or drifted into the box at less than rest speed.
            const float* sample = (const float*)(phys + (size_t)ub::At<int>(p, 0) * 32);
            const float now[] = { sample[0]*50, sample[1]*50, sample[2]*50 };
            tried = std::max(g_wind.At(t), g_wind.At(now));
            if (tried) {
                bool sampled = slot.windSample != 0;
                slot.windSample = 1;
                if (!sampled || (slot.windWake && slot.still < 2) || wake::SpeedSq(sample + 3) > 0 ||
                    sample[0] != slot.lastPos[0] || sample[1] != slot.lastPos[1] || sample[2] != slot.lastPos[2]) continue;
            }
        }
        if (slot.woken) {
            left -= dt;                                            // AgeLaid already ran. A kick never grants another DebrisLies.
            if (left <= g_fadeSeconds) {
                // A visible shard waking at the end of its life can be held for longer than the rest delay.
                // Resume AgeLaid's visibility hold instead of occupying a fluid slot indefinitely.
                if (!g_sight.Sees(t, Radius(set, t))) continue;
                left = g_fadeSeconds + .25f;
            }
        } else left = std::max(left, g_lieSeconds);
        // Publish the sleeping piece only after all parallel arrays have grown.
        const size_t before = st.laid.size();
        try {
            st.laid.push_back({ left, slot.woken ? 1 / invLife : left });
            st.laidFull.insert(st.laidFull.end(), t, t + 12); st.laidDrawn.insert(st.laidDrawn.end(), t, t + 12);
            if (g_wakes) {
                WakePose pose{};
                memcpy(pose.q, p + 0x18, sizeof pose.q);
                float mul[3] = { 1, 1, 1 };
                if (!slot.woken) SampleSizeLut(st, slot.lastCurveT, mul);
                for (int k = 0; k < 3; ++k) pose.scale[k] = ub::At<float>(p, 0x34 + 4*k) * mul[k];
                pose.probe = slot.woken; pose.homed = slot.homed; memcpy(pose.home, slot.home, 12);
                st.poses.push_back(pose); st.positions.Push(t, tried); ++g_sleepers;
            }
        } catch (const std::exception&) {
            st.laid.resize(before);
            st.laidFull.resize(before * 12);
            st.laidDrawn.resize(before * 12);
            if (g_wakes) st.poses.resize(before);
            noDebrisMemory("debris");
            return; // this and all remaining pieces stay in PhysX
        }
        for (int k = 0; k < 3; ++k) { st.laidBox.lo[k] = std::min(st.laidBox.lo[k], t[k] - 20); st.laidBox.hi[k] = std::max(st.laidBox.hi[k], t[k] + 20); }
        if (slot.kickAge > 0) KickEnds(st.slots[i], t[0] * .02f, t[1] * .02f, t[2] * .02f);
        g_layingDown = true; remove(set, nullptr, i, 1); g_layingDown = false; ++g_laidDown;                             // HookRemoveParticleRaw keeps the slots in step
    }
}

// The tag follows swap-removals and a return to the floor. A second kick within a second updates both samples.
struct Probe { double due; float start[3], last[3]; uint8_t previous; };
Probe g_probes[100];
int g_nextProbe, g_reported;
uint8_t StartProbe(const float* at, uint8_t previous) {
    if (!g_wakeLog || g_nextProbe == (int)std::size(g_probes)) return std::max<uint8_t>(1, previous);
    auto& p = g_probes[g_nextProbe++];
    p.due = ub::Shared().glideClock + 1; p.previous = previous;
    memcpy(p.start, at, 12); memcpy(p.last, at, 12);
    ub::Log("debris wake %d at %.2f %.2f %.2f UU", g_nextProbe, at[0], at[1], at[2]);
    return uint8_t(g_nextProbe + 1);
}
void TrackProbe(uint8_t tag, float x, float y, float z) {
    while (tag > g_reported + 1) {
        Probe& p = g_probes[tag-2];
        p.last[0] = x * 50; p.last[1] = y * 50; p.last[2] = z * 50;
        tag = p.previous;
    }
}
void ReportProbes() {
    while (g_reported < g_nextProbe && ub::Shared().glideClock >= g_probes[g_reported].due) {
        const Probe& p = g_probes[g_reported++];
        float d2 = 0;
        for (int k = 0; k < 3; ++k) d2 += (p.last[k] - p.start[k]) * (p.last[k] - p.start[k]);
        ub::Log("debris wake %d after 1 s moved %.2f UU", g_reported, std::sqrt(d2));
    }
}

// The bodies a pawn has in PhysX (count at +0x48), or null. The player's visible arms touch nothing there: the hidden third-person body does the
// kicking, in the original too.
void* g_tdPawn;
void* Bodies(void* pawn) {
    void* mesh = ub::At<void*>(pawn, 0x364);
    if (g_tdPawn && ub::IsA(pawn, g_tdPawn) && ub::At<void*>(pawn, 0x5DC)) mesh = ub::At<void*>(pawn, 0x5DC);
    void* inst = mesh ? ub::At<void*>(mesh, 0x22C) : nullptr;
    return inst && ub::At<void**>(inst, 0x44) ? inst : nullptr;
}
// Test runs: how far did a kicked piece get within a second?
void KickEnds(MeshSlotState& s, float x, float y, float z) {
    const float d = std::sqrt((x-s.kicked[0])*(x-s.kicked[0]) + (y-s.kicked[1])*(y-s.kicked[1]) + (z-s.kicked[2])*(z-s.kicked[2]));
    const int k = d < .1f ? 0 : d < .5f ? 1 : d < 2 ? 2 : 3; ++g_ways[k]; g_waySpeed[k] += s.kickSpeed; s.kickAge = 0;
}
// Test runs: does it lie somewhere else than before? Works the same whether pieces stay in PhysX or are woken.
void Shifted(MeshSlotState& s, float x, float y, float z) {
    const float d = std::sqrt((x-s.home[0])*(x-s.home[0]) + (y-s.home[1])*(y-s.home[1]) + (z-s.home[2])*(z-s.home[2]));
    if (s.homed && d < .1f) return;
    if (s.homed) { ++g_shifted; g_shiftedBy += d; }
    s.homed = 1; s.home[0] = x; s.home[1] = y; s.home[2] = z;
}
// Test runs: which body was next to a lying piece when it was kicked? Shows what has to wake pieces, best with DebrisRests=0.
char* GetWorldInfo();
void SayWhoKicked(float x, float y, float z, float speed) {
    static int said; if (said >= 400) return; ++said; char* wi = GetWorldInfo(); if (!wi) return;
    float axis = 1e9f, up = 0, pawnSpeed = 0, near_ = 1e9f, at[3]{}; int which = -1, bodies = 0, health = 0; const void* who = nullptr;
    for (void* pawn = ub::At<void*>(wi, 0xCE4); pawn; pawn = ub::At<void*>(pawn, 0x1D0)) {
        const float* l = &ub::At<float>(pawn, 0xE8); void* cyl = ub::At<void*>(pawn, 0x368); if (!cyl) continue;
        const float d = std::sqrt((l[0]-x)*(l[0]-x) + (l[1]-y)*(l[1]-y)), dz = z - (l[2] - ub::At<float>(cyl, 0x1BC)); if (d + std::fabs(dz) > 400 || d >= axis) continue;
        axis = d; up = dz; who = pawn; health = ub::At<int>(pawn, 0x2B8); pawnSpeed = std::sqrt(wake::SpeedSq(&ub::At<float>(pawn, 0x100))); near_ = 1e9f; which = -1; bodies = 0;
        void* inst = Bodies(pawn); if (!inst) continue;
        for (int i = 0; i < ub::At<int>(inst, 0x48); ++i) {
            void* body = ub::At<void**>(inst, 0x44)[i]; if (!body || !ub::At<void*>(body, 0x60)) continue; ++bodies;
            alignas(16) float m[16]; ((float*(__fastcall*)(void*, void*, float*))0xBD6DB0)(body, nullptr, m);
            const float b = std::sqrt((m[12]-x)*(m[12]-x) + (m[13]-y)*(m[13]-y) + (m[14]-z)*(m[14]-z)); if (b < near_) { near_ = b; which = i; memcpy(at, m + 12, 12); }
        }
    }
    ub::Log("kick at %.0f %.0f %.0f, %.1f m/s | pawn %p health %d, %.0f UU/s, axis %.0f away, piece %.0f above its feet | %d bodies, nearest %d in %.0f UU, that one %.0f above the piece", x, y, z, speed, who, health, pawnSpeed, axis, up, bodies, which, near_, at[2] - z);
}

// ---- Hook 2: FPhysXParticleSetMesh::Update (0x10D1BBA -> 0x10D0780)
// Replaces per-particle 0x10D0780 work for debris sets with:
//   - whole-buffer memcpy on dt == 0 frames
//   - time-based resting-shard fast path
//   - cached SizeMultiplyLife LUT evaluated at CurveTime
//   - smooth FadeScale shrink over final DebrisFade seconds
//   - direct QuatToScaledBasis (eliminating FQuat->FRotator->FMatrix)
//   - exact rate-independent BoxSpinStep

using MeshUpdateFn = void(__fastcall*)(void*, void*, float, uint32_t, float);

void __fastcall MeshSetUpdate(void* set, void* edx, float dt, uint32_t rotMethod, float coeff) {
    DebrisSetState* st = GetOrCreateSetState(set);
    if (!st || (st->capacity < ub::At<int>(set, 0x10) && !EnsureSetCapacity(*st, ub::At<int>(set, 0x10)))) {
        ((MeshUpdateFn)0x10D0780)(set, edx, dt, rotMethod, coeff);
        return;
    }
    // Sparks and the like keep their stock lifetime and only move more smoothly.
    const bool stays = ClassifySet(*st);
    const float factor = stays ? g_lifetimeFactor : 1.0f, fadeSeconds = stays ? g_fadeSeconds : 0.0f;
    void* uParSys = *ub::At<void**>(set, 0x3C);
    void* psys = uParSys ? ub::At<void*>(uParSys, 0x90) : nullptr;
    const uint8_t* physBuf = psys ? ub::At<const uint8_t*>(psys, 0x08) : nullptr;
    g_stepped = std::max(g_stepped, dt);
    if (stays && dt > 0.0f) {
        AgeLaid(*st, dt);
        if (g_layDown) LayDown(*st, set, dt, physBuf);
        if (st->positions.count) g_wakeDt = std::max(g_wakeDt, dt);
    }

    void* renderInst = ub::At<void*>(set, 0x44);
    int count = ub::At<int>(set, 0x10);
    const int laid = (int)st->laid.size(), all = count + laid;
    ub::At<int>(renderInst, 0x14) = all;
    ub::At<int>(set, 0x30) = 0; // clear TmpRenderIndices.Num without freeing buffer

    if (all <= 0 || !psys || ub::At<int>(renderInst, 0x0C) == 0) {
        st->cacheValid = false;
        st->cachedCount = 0;
        return;
    }
    void* firstEm = *ub::At<void**>(renderInst, 0x08);
    if (!firstEm) return;

    auto acquireBuf = (float*(__fastcall*)(void*, void*, int))0x10D0660;
    float* outBuf = acquireBuf(renderInst, nullptr, std::max(ub::At<int>(set, 0x0C), (all + 255) & ~255));
    if (!outBuf) return;
    if (laid) std::memcpy(outBuf + (size_t)count * 12u, st->laidDrawn.data(), (size_t)laid * 12 * sizeof(float));

    // Ultra-fast path: when EffectsRate = 62 at 500 FPS, 7 of 8 frames have dt == 0 and no sync change.
    if (dt == 0.0f && st->cacheValid && !st->dirty && count == st->cachedCount && st->flatTransforms) {
        if (st->movingCount == 0) { std::memcpy(outBuf, st->flatTransforms, (size_t)count * 12 * sizeof(float)); return; }
        const float share = glide::Share(ub::Shared().glideClock - st->stepAt, st->stepLength);
        for (int i = 0; i < count; ++i) {
            const float* to = st->flatTransforms + (size_t)i * 12u;
            if (st->slots[i].moving) glide::Move<12>(st->slots[i].from, to, share, outBuf + (size_t)i * 12u);
            else std::memcpy(outBuf + (size_t)i * 12u, to, 12 * sizeof(float));
        }
        return;
    }

    auto findSizeMod = (void*(__fastcall*)(void*, void*))0x10CFEE0;
    void* sizeMod = findSizeMod(renderInst, nullptr);
    if (sizeMod != st->sizeMod) {
        BuildSizeLut(*st, sizeMod, ub::At<void*>(firstEm, 0x08));
    }

    float relFade = std::clamp(ub::At<float>(ub::At<void*>(set, 0x40), 0x7C), 0.0f, 1.0f);
    float deathThreshold = 1.0f - relFade;
    const float* collNormals = ub::At<const float*>(psys, 0x20);
    uint8_t* particles = ub::At<uint8_t*>(set, 0x08);
    int stride = ub::At<int>(set, 0x04);
    bool useMeshRot = ub::At<int>(firstEm, 0x140) != 0;

    float invCoeff = (coeff > 0.001f) ? (1.0f / coeff) : 1.0f;
    float gravUp[3] = { 0.0f, 0.0f, -1.0f };
    if (useMeshRot && rotMethod == 1) {
        float g[3] = { 0.0f, 0.0f, 1.0f };
        ((void(__fastcall*)(void*, void*, float*))0xE81A40)(psys, nullptr, g);
        float gx = -g[0], gy = -g[1], gz = -g[2];
        float gl = std::sqrt(gx * gx + gy * gy + gz * gz);
        if (gl > 0.0f) { float inv = 1.0f / gl; gx *= inv; gy *= inv; gz *= inv; }
        gravUp[0] = gx; gravUp[1] = gy; gravUp[2] = gz;
    }

    auto tarrayAdd = (int(__fastcall*)(void*, void*, int, int, int))0x40ADC0;
    const float invFactor = 1.0f / factor;
    float cam[3] = {}; const bool hasCam = stays && g_fadeSeconds > 0 && dt > 0.0f && ((int(__fastcall*)(void*, void*, float*))0xE835F0)(psys, nullptr, cam) != 0;
    const float meshRadius = MeshRadius(set);

    const float shown = glide::Share(ub::Shared().glideClock - st->stepAt, st->stepLength);   // how far the last glide got
    if (dt > 0.0f) { st->stepAt = ub::Shared().glideClock; st->stepLength = dt; }
    int moving = 0, resting = 0;

    for (int i = 0; i < count; ++i) {
        MeshSlotState& slot = st->slots[i];
        float* dst = outBuf + (size_t)i * 12u;
        float* cached = st->flatTransforms + (size_t)i * 12u;
        const bool known = slot.hasCached != 0;
        if (dt == 0.0f && known) {                                           // a piece was added or removed: the others keep gliding
            resting += slot.resting;
            if (slot.moving) { glide::Move<12>(slot.from, cached, shown, dst); ++moving; }
            else std::memcpy(dst, cached, 12 * sizeof(float));
            continue;
        }
        if (known) {
            if (slot.moving) glide::Move<12>(slot.from, cached, shown, slot.from);
            else std::memcpy(slot.from, cached, 12 * sizeof(float));
        }
        // Draws this piece now and notes whether it has to glide to its newest place.
        auto Show = [&] {
            slot.moving = g_smooth && known && std::memcmp(slot.from, cached, 12 * sizeof(float)) != 0;
            moving += slot.moving;
            resting += slot.resting;
            std::memcpy(dst, slot.moving ? slot.from : cached, 12 * sizeof(float));
        };

        uint8_t* p = particles + (size_t)i * (size_t)stride;
        int simIdx = ub::At<int>(p, 0x00);
        float invLife = ub::At<float>(p, 0x08);
        float relTime = ub::At<float>(p, 0x0C) + invLife * dt;
        ub::At<float>(p, 0x0C) = relTime;

        if (relTime >= deathThreshold && (ub::At<uint8_t>(p, 0x10) & 1u) == 0) {
            int slotIdx = tarrayAdd((char*)set + 0x2C, nullptr, 1, 4, 8);
            int* arr = ub::At<int*>(set, 0x2C);
            if (arr) arr[slotIdx] = i;
        }

        const float* pPhys = (const float*)(physBuf + (size_t)simIdx * 32u);
        const float px = pPhys[0], py = pPhys[1], pz = pPhys[2];
        const float vx = pPhys[3], vy = pPhys[4], vz = pPhys[5];
        const float vSq = vx * vx + vy * vy + vz * vz;
        if (slot.woken > 1) TrackProbe(slot.woken, px, py, pz);

        float totalLife = (invLife > 0.0f) ? (1.0f / invLife) : 0.0f;
        float stockLife = totalLife * invFactor;
        float age = relTime * totalLife;
        auto Seen = [&] {
            const float at[3] = { px * 50, py * 50, pz * 50 };
            return g_sight.Sees(at, meshRadius * std::max({ std::fabs(ub::At<float>(p, 0x34)), std::fabs(ub::At<float>(p, 0x38)), std::fabs(ub::At<float>(p, 0x3C)) }));
        };
        if (hasCam && FellFar(age, vSq, (px - cam[0]*.02f)*(px - cam[0]*.02f) + (py - cam[1]*.02f)*(py - cam[1]*.02f) + (pz - cam[2]*.02f)*(pz - cam[2]*.02f)) && !Seen()) {
            float sooner = EvictRelativeTime(relTime, invLife, 1.0f);
            if (sooner > relTime) { Tally(Fell, set, cached); relTime = ub::At<float>(p, 0x0C) = sooner; age = relTime * totalLife; ++g_lost; }
        }
        else if (stays && dt > 0 && totalLife > 0) {                          // its time is over, but it is in the picture: it stays as it is
            const float full = FullUntil(std::min(fadeSeconds, 1.0f), totalLife, stockLife, st->sizeIsConstant || slot.woken, st->tauHold), left = (1 - relTime) * totalLife;
            if (left < full && left + 2 * dt >= full) {
                if (Seen()) { relTime = ub::At<float>(p, 0x0C) = 1 - full * invLife; age = relTime * totalLife; ++g_held; g_heldSpeed += std::sqrt(vSq); g_heldStill += slot.still; }
                else Tally(FlyingAge, set, cached);
            }
        }
        float remaining = (1.0f - relTime) * totalLife;
        float fade = FadeScale(remaining, std::min(fadeSeconds, 1.0f), totalLife);       // still flying: quick
        slot.still = vSq < kStillVelSq ? slot.still + dt : 0;
        // A returning shard already has its three signed, curve-scaled dimensions. Never sample the birth curve again.
        float tau = slot.woken ? 0 : CurveTime(age, stockLife, totalLife, st->tauHold);

        if (slot.resting && slot.hasCached && vSq >= kWakeVelSq) { ++g_kicked; if (g_wakeLog) { SayWhoKicked(px * 50, py * 50, pz * 50, std::sqrt(vSq)); if (!slot.kickAge) { slot.kickAge = 1e-6f; slot.kickSpeed = std::sqrt(vSq); memcpy(slot.kicked, slot.lastPos, 12); } } }
        if (slot.kickAge > 0 && (slot.kickAge += dt) > 1) KickEnds(slot, px, py, pz);
        if (g_wakeLog && stays && slot.resting && slot.hasCached && vSq < kWakeVelSq) Shifted(slot, px, py, pz);
        // Resting fast path: skip all rotation, alignment, collision-normal, and basis work.
        if (slot.resting && slot.hasCached && vSq < kWakeVelSq) {
            if (fade >= 1.0f && (st->sizeIsConstant || std::fabs(tau - slot.lastCurveT) < 1e-4f)) {
                float dpx = px - slot.lastPos[0], dpy = py - slot.lastPos[1], dpz = pz - slot.lastPos[2];
                if (slot.windSample || dpx * dpx + dpy * dpy + dpz * dpz >= 1e-6f) {
                    cached[0] = px * 50.0f;
                    cached[1] = py * 50.0f;
                    cached[2] = pz * 50.0f;
                    slot.lastPos[0] = px; slot.lastPos[1] = py; slot.lastPos[2] = pz;
                }
                Show();
                continue;
            }
            // Fading while lying still: still skip all rotation/collision math, only rescale basis.
            float sMul[3] = { 1, 1, 1 };
            if (!slot.woken) SampleSizeLut(*st, tau, sMul);
            float sx = ub::At<float>(p, 0x34) * sMul[0] * fade;
            float sy = ub::At<float>(p, 0x38) * sMul[1] * fade;
            float sz = ub::At<float>(p, 0x3C) * sMul[2] * fade;
            cached[0] = px * 50.0f; cached[1] = py * 50.0f; cached[2] = pz * 50.0f;
            if (useMeshRot) {
                QuatToScaledBasis(&ub::At<float>(p, 0x18), sx, sy, sz, cached + 3);
            } else {
                cached[3] = sx; cached[4] = 0.0f; cached[5] = 0.0f;
                cached[6] = 0.0f; cached[7] = sy; cached[8] = 0.0f;
                cached[9] = 0.0f; cached[10] = 0.0f; cached[11] = sz;
            }
            slot.lastPos[0] = px; slot.lastPos[1] = py; slot.lastPos[2] = pz;
            slot.lastCurveT = tau;
            Show();
            continue;
        }

        // Active path: evaluate size curve & fade.
        float sMul[3] = { 1, 1, 1 };
        if (!slot.woken) SampleSizeLut(*st, tau, sMul);
        float sx = ub::At<float>(p, 0x34) * sMul[0] * fade;
        float sy = ub::At<float>(p, 0x38) * sMul[1] * fade;
        float sz = ub::At<float>(p, 0x3C) * sMul[2] * fade;

        bool aligned = true;
        float angVelSq = 0.0f;

        if (useMeshRot) {
            float* q = &ub::At<float>(p, 0x18);
            float* omega = &ub::At<float>(p, 0x28);

            if (rotMethod == 1) { // PMRM_Spherical
                float spd2d = std::sqrt(vx * vx + vy * vy);
                if (spd2d > 0.001f && dt > 0.0f) {
                    float ax = vy * gravUp[2];
                    float ay = -vx * gravUp[2];
                    float az = vx * gravUp[1] - vy * gravUp[0];
                    float al = std::sqrt(ax * ax + ay * ay + az * az);
                    if (al > 0.001f) {
                        float inv = 1.0f / al;
                        ax *= inv; ay *= inv; az *= inv;
                        float theta = dt * spd2d * coeff;
                        float s = -std::sin(theta);
                        float c = std::cos(theta);
                        QuatApplyDelta(q, ax * s, ay * s, az * s, c);
                        float qn = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
                        if (qn > 0.0f) {
                            float qi = 1.0f / qn;
                            q[0] *= qi; q[1] *= qi; q[2] *= qi; q[3] *= qi;
                        }
                    }
                }
            } else if (rotMethod >= 2 && rotMethod <= 4) { // PMRM_Box / LongBox / FlatBox
                const float* cn = collNormals + (size_t)simIdx * 3u;
                float nx = cn[0], ny = cn[1], nz = cn[2];
                float nSq = nx * nx + ny * ny + nz * nz;
                float maxAngSq = vSq * invCoeff * invCoeff;
                float corr[3] = { 0.0f, 0.0f, 0.0f };
                float rawSine = 0.0f;

                if (nSq > 0.001f) {
                    float nInv = 1.0f / std::sqrt(nSq);
                    nx *= nInv; ny *= nInv; nz *= nInv;
                    float vn = vx * nx + vy * ny + vz * nz;
                    float tx = vx - vn * nx, ty = vy - vn * ny, tz = vz - vn * nz;
                    omega[0] = -(ty * nz - tz * ny) * invCoeff;
                    omega[1] = -(tz * nx - tx * nz) * invCoeff;
                    omega[2] = -(tx * ny - ty * nx) * invCoeff;

                    float basis[9];
                    QuatToScaledBasis(q, 1.0f, 1.0f, 1.0f, basis);
                    float bx = 0.0f, by = 0.0f, bz = 0.0f;
                    if (rotMethod == 4) { // FlatBox: align Z axis
                        bx = basis[6]; by = basis[7]; bz = basis[8];
                        if (bz < 0.0f) { bx = -bx; by = -by; bz = -bz; }
                    } else {
                        int startAxis = (rotMethod == 3) ? 1 : 0; // LongBox skips X axis
                        float bestDot = 0.0f;
                        for (int a = startAxis; a < 3; ++a) {
                            float ax = basis[a * 3], ay = basis[a * 3 + 1], az = basis[a * 3 + 2];
                            float d = ax * nx + ay * ny + az * nz;
                            if (d > bestDot) { bestDot = d; bx = ax; by = ay; bz = az; }
                            if (-d > bestDot) { bestDot = -d; bx = -ax; by = -ay; bz = -az; }
                        }
                    }
                    float cx = by * nz - bz * ny;
                    float cy = bz * nx - bx * nz;
                    float cz = bx * ny - by * nx;
                    rawSine = std::sqrt(cx * cx + cy * cy + cz * cz);
                    aligned = (rawSine <= kRestAlignSin);
                    float cap = 0.5f / (std::sqrt(maxAngSq) + 1.0f);
                    corr[0] = cx; corr[1] = cy; corr[2] = cz;
                    if (rawSine > cap && rawSine > 0.0f) {
                        float sc = cap / rawSine;
                        corr[0] *= sc; corr[1] *= sc; corr[2] *= sc;
                    }
                }

                angVelSq = omega[0] * omega[0] + omega[1] * omega[1] + omega[2] * omega[2];
                if (angVelSq > maxAngSq && angVelSq > 0.0f) {
                    float sc = std::sqrt(maxAngSq) / std::sqrt(angVelSq);
                    omega[0] *= sc; omega[1] *= sc; omega[2] *= sc;
                    angVelSq = maxAngSq;
                }

                if (dt > 0.0f) {
                    float angle = BoxSpinStep(corr, omega, rawSine, dt);
                    if (angle > 0.0f) {
                        float half = angle * 0.5f;
                        float s = std::sin(half), c = std::cos(half);
                        QuatApplyDelta(q, corr[0] * s, corr[1] * s, corr[2] * s, c);
                        float qn = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
                        if (qn > 0.0f) {
                            float qi = 1.0f / qn;
                            q[0] *= qi; q[1] *= qi; q[2] *= qi; q[3] *= qi;
                        }
                    }
                }
            } else if (rotMethod == 5) { // PMRM_Velocity
                if (vSq > 1e-6f) QuatFromUnitXToDir(pPhys + 3, q);
            }

            cached[0] = px * 50.0f; cached[1] = py * 50.0f; cached[2] = pz * 50.0f;
            QuatToScaledBasis(q, sx, sy, sz, cached + 3);
        } else {
            cached[0] = px * 50.0f; cached[1] = py * 50.0f; cached[2] = pz * 50.0f;
            cached[3] = sx; cached[4] = 0.0f; cached[5] = 0.0f;
            cached[6] = 0.0f; cached[7] = sy; cached[8] = 0.0f;
            cached[9] = 0.0f; cached[10] = 0.0f; cached[11] = sz;
        }

        bool isRest = slot.resting != 0;
        StepRestState(isRest, slot.restTimer, vSq, angVelSq, aligned, dt);
        slot.resting = isRest ? 1 : 0;
        slot.hasCached = 1;
        slot.lastPos[0] = px; slot.lastPos[1] = py; slot.lastPos[2] = pz;
        slot.lastCurveT = tau;
        Show();
    }

    st->movingCount = moving;
    st->restingCount = resting;
    st->cacheValid = true;
    st->cachedCount = count;
    st->dirty = false;
}

// ---- Hook 2b: FPhysXParticleSetSprite::Update (0x10D6410): glitter, sparks and dust glide the same way
using SpriteUpdateFn = void(__fastcall*)(void*, void*, float);
SpriteUpdateFn oSpriteUpdate;
// The manager's dt ages every sprite, even between results from the fog
// compartment. Start a new glide only when a position has actually changed.
// Measure the interval so this also works on the original compartment.
float SpriteStep(const DebrisSetState& st, void* em, int count, float dt, double now) {
    void* td = ub::At<void*>(em, 0x138);
    void* ps = td ? ub::At<void*>(td, 0x54) : nullptr;
    if (!ps || ub::At<uint8_t>(ps, 0x6C) == 1 || (ub::At<unsigned>(ps, 0x54) & 0xE) != 6 ||
        ub::At<float>(ps, 0x4C) != 0 || ub::At<float>(ps, 0x68) >= 0) return dt;
    auto indices = ub::At<uint16_t*>(em, 0x34);
    auto data = ub::At<char*>(em, 0x30);
    const size_t stride = ub::At<int>(em, 0xC0);
    for (int i = 0; i < count; ++i) {
        if (st.slots[i].hasCached && std::memcmp(st.flatTransforms + i * 12, data + indices[i] * stride + 0x10, 12))
            return std::max(dt, std::min(kRefDt, float(now - st.stepAt)));
    }
    return 0;
}
void __fastcall SpriteSetUpdate(void* set, void* edx, float dt) {
    oSpriteUpdate(set, edx, dt); g_stepped = std::max(g_stepped, dt);
    DebrisSetState* st = g_smooth ? GetOrCreateSetState(set) : nullptr;
    void* em = ub::At<void*>(set, 0x44);
    int count = ub::At<int>(set, 0x10);
    if (!st || !em || count <= 0 || !EnsureSetCapacity(*st, count)) return;
    uint16_t* indices = ub::At<uint16_t*>(em, 0x34);
    uint8_t* data = ub::At<uint8_t*>(em, 0x30);
    int stride = ub::At<int>(em, 0xC0);
    if (!indices || !data) return;
    dt = SpriteStep(*st, em, count, dt, ub::Shared().glideClock);
    const float shown = glide::Share(ub::Shared().glideClock - st->stepAt, st->stepLength);
    if (dt > 0.0f) { st->stepAt = ub::Shared().glideClock; st->stepLength = dt; }
    for (int i = 0; i < count; ++i) {
        MeshSlotState& slot = st->slots[i];
        float* to = st->flatTransforms + (size_t)i * 12u;
        float* at = &ub::At<float>(data + (size_t)indices[i] * (size_t)stride, 0x10);   // FBaseParticle.Location, just set to the newest place
        if (!slot.hasCached) { slot.hasCached = 1; std::memcpy(slot.from, at, 12); std::memcpy(to, at, 12); continue; }
        if (dt > 0.0f) { glide::Move<3>(slot.from, to, shown, slot.from); std::memcpy(to, at, 12); std::memcpy(at, slot.from, 12); }
        else glide::Move<3>(slot.from, to, shown, at);
    }
}

// ---- Hook 3: FPhysXParticleSet::AddParticle (0x10ACFC0), RemoveParticleRaw (0x10AD0B0), BaseDtor (0x10AD5D0)

using AddParticleFn = void(__fastcall*)(void*, void*, void*);
AddParticleFn oAddParticle;
void __fastcall HookAddParticle(void* set, void* edx, void* particle) {
    DebrisSetState* st = GetOrCreateSetState(set);
    if (st) {
        const bool stays = ClassifySet(*st);
        // Stretch PhysX mesh particle lifetime here so both ParticleModuleLifetime and Uber modules
        // are covered once, without double-scaling. (PhysX sprites are stretched in LifetimeSpawn.)
        if (stays && st->isMesh && g_lifetimeFactor != 1.0f && particle) {
            float& invLife = ub::At<float>(particle, 0x08);
            if (invLife > 0.0f) invLife /= g_lifetimeFactor;
        }
        int newIdx = ub::At<int>(set, 0x10);
        if (EnsureSetCapacity(*st, newIdx + 1)) {
            st->slots[newIdx] = {};
        }
        st->dirty = true;
    }
    oAddParticle(set, edx, particle);
}

using RemoveParticleRawFn = void(__fastcall*)(void*, void*, int, void*);
RemoveParticleRawFn oRemoveParticleRaw;
void __fastcall HookRemoveParticleRaw(void* set, void* edx, int renderIdx, void* outId) {
    if (auto* st = FindSetState(set)) {
        Popped(*st, set, renderIdx);
        int last = ub::At<int>(set, 0x10) - 1;
        if (renderIdx >= 0 && renderIdx < st->capacity && st->slots[renderIdx].woken) {
            --st->woken; --g_wakeActive;
            if (!st->woken && st->laid.empty()) st->laidBox = {};
        }
        if (st->slots && last >= 0 && last < st->capacity && renderIdx == last) st->slots[last] = {};
        if (st->slots && renderIdx >= 0 && renderIdx < last && renderIdx < st->capacity) {
            float* pose = st->flatTransforms + (size_t)renderIdx * 12u;
            if (last < st->capacity) {
                st->slots[renderIdx] = st->slots[last];
                std::memcpy(pose, st->flatTransforms + (size_t)last * 12u, 12 * sizeof(float));
                st->slots[last] = {};
            } else {
                // The engine still added the tail when cache growth failed.
                // Treat it as a new particle once it fits in the cache again.
                st->slots[renderIdx] = {};
                std::memset(pose, 0, 12 * sizeof(float));
            }
        }
        st->dirty = true;
    }
    oRemoveParticleRaw(set, edx, renderIdx, outId);
}

using SetDtorFn = void(__fastcall*)(void*, void*);
SetDtorFn oSetDtor;
void __fastcall HookSetDtor(void* set, void* edx) {
    if (auto* st = FindSetState(set)) { PoppedLying(*st, "their effect was deleted"); for (int i = ub::At<int>(set, 0x10) - 1; i >= 0; --i) Popped(*st, set, i); FreeSetState(*st); }
    oSetDtor(set, edx);
}

// ---- Return a batch to the very same fluid and mesh set. Layouts at 0x10AE050 and 0x10AE10D.
struct ParticleData {
    int* count;
    float *position, *velocity, *life;
    void* unused[4];
    int positionStride, velocityStride, lifeStride, unusedStrides[4], flags;
};
struct MeshParticle {
    int sim, id;
    float invLife, relative;
    unsigned flags, heap;
    float q[4], omega[3], scale[3];
};
static_assert(sizeof(ParticleData) == 0x40 && offsetof(ParticleData, positionStride) == 0x20);
static_assert(sizeof(MeshParticle) == 0x40 && offsetof(MeshParticle, scale) == 0x34);
using FluidAdd = int(__fastcall*)(void*, void*, ParticleData*, void*);

int ReturnToFluid(DebrisSetState& st, void* sys, int* indices, int n, FluidAdd add, int bodyHits = wake::kBatch) {
    void* set = st.set;
    void* asset = ub::At<void*>(sys, 0x54);
    const int first = ub::At<int>(sys, 0x30), start = ub::At<int>(set, 0x10);
    const int reserve = std::max(0, ub::At<int>(asset, 0x88));
    const int maximum = ub::At<int>(asset, 0x3C);
    if (first < 0 || start < 0 || start >= 0xFFFF || maximum <= first || maximum >= 0xFFFF || reserve >= maximum - first) return 0;
    n = std::min(n, maximum - first - reserve);             // never ask priority mode to make room by deleting a piece
    if (n <= 0 || n > wake::kBatch || start + n >= 0xFFFF || !EnsureSetCapacity(st, start + n)) return 0;

    float pos[wake::kBatch][3], vel[wake::kBatch][3]{}, life[wake::kBatch];
    for (int j = 0; j < n; ++j) {
        const float* t = &st.laidFull[indices[j]*12];
        for (int k = 0; k < 3; ++k) pos[j][k] = t[k] * .02f;
        life[j] = 10000;                                     // stock priority-mode sentinel, 0x10AE035
    }
    ParticleData data{};
    data.count = &n; data.position = pos[0]; data.velocity = vel[0];
    data.positionStride = data.velocityStride = 12;
    if (reserve) { data.life = life; data.lifeStride = 4; }
    // 0x1470660 can return without touching the writeback. Don't take an earlier emitter's creation IDs.
    ub::At<int>(sys, 0x34) = 0;
    const int made = add(sys, nullptr, &data, set);
    for (int j = 0; j < made; ++j) {
        const int i = indices[j], r = start + j;
        const float* t = &st.laidFull[i*12];
        const Laid& l = st.laid[i]; const WakePose& pose = st.poses[i];
        MeshParticle p{};
        p.sim = first + j;
        p.id = ub::At<int>(ub::At<char*>(sys, 8) + p.sim*32, 0x18);
        p.invLife = 1 / std::max(l.total, l.left); p.relative = std::max(0.f, 1 - l.left * p.invLife);
        memcpy(p.q, pose.q, sizeof p.q); memcpy(p.scale, pose.scale, sizeof p.scale);
        memset(ub::At<float*>(sys, 0x20) + p.sim*3, 0, 12);    // no normal left over from another shard in this slot
        oAddParticle(set, nullptr, &p);                       // FIFO and index, bypass lifetime stretching
        auto& slot = st.slots[r]; slot = {};
        slot.hasCached = slot.resting = 1;                    // no spin until PhysX moves it, still timer starts at zero
        if (j >= bodyHits) { slot.windWake = slot.windSample = 1; ++g_wakeStats.wind; }
        slot.woken = StartProbe(t, pose.probe); slot.homed = pose.homed; memcpy(slot.home, pose.home, 12);
        memcpy(slot.lastPos, pos[j], 12); memcpy(slot.from, t, 48);
        memcpy(st.flatTransforms + r*12, t, 48);
        st.dirty = true; ++st.woken; ++g_wakeActive;
        const int last = (int)st.laid.size() - 1;
        RemoveLaid(st, i);                                    // the old instance buffer stays intact until MeshSetUpdate
        for (int k = j + 1; k < made; ++k) if (indices[k] == last) indices[k] = i;
    }
    return made;
}

// ---- FParticleMeshPhysXEmitterInstance::Tick (0x10AE7F0): the box around the pieces comes from PhysX, which no longer knows the lying ones
using EmitterTickFn = void(__fastcall*)(void*, void*, float, int);
EmitterTickFn oEmitterTick;
void __fastcall HookEmitterTick(void* em, void* edx, float dt, int noSpawn) {
    oEmitterTick(em, edx, dt, noSpawn);
    void* type = ub::At<void*>(em, 0x158); void* render = type ? ub::At<void*>(type, 0x6C) : nullptr;
    if (!render) return;
    if (DebrisSetState* own = FindSetState(ub::At<void*>(render, 0x04)); own && own->isMesh && own->isDebris && ub::At<void*>(own->set, 0x44) == render) {
        DebrisSetState& st = *own;
        // The effects of a kind share their pieces, so one of them is enough. The others end as soon as they have thrown out theirs. By themselves they
        // all stay for as long as any piece of the kind flies, and in a long attack the engine then takes the oldest away, with everything it draws.
        st.ticked = ub::Shared().glideClock;
        auto running = [](void* e) { void* c = ub::At<void*>(e, 0x08); return c && Runs(ub::At<uint32_t>(c, 0x1E4)); };
        void** all = ub::At<void**>(render, 0x08);
        if (void* keeper = all ? Keeper(all, ub::At<int>(render, 0x0C), em, running) : em; keeper != em) { if (!ub::At<int>(em, 0x15C)) ub::At<int>(em, 0xC4) = 0; }      // +0x15C: pieces it is about to throw out
        else st.keeper = ub::At<void*>(em, 0x08);
        if (st.laid.empty() && !st.woken) return;
        float* box = &ub::At<float>(em, 0xE4); uint8_t& valid = ub::At<uint8_t>(em, 0xFC);
        for (int k = 0; k < 3; ++k) {
            box[k] = valid ? std::min(box[k], st.laidBox.lo[k]) : st.laidBox.lo[k]; box[3 + k] = valid ? std::max(box[3 + k], st.laidBox.hi[k]) : st.laidBox.hi[k];
        }
        valid = 1;
    }
}

// ---- Hook 1: ParticleModuleLifetime::Spawn (0xD70340) for PhysX sprite & CPU mesh debris

using LifetimeSpawnFn = void(__fastcall*)(void*, void*, void*, int, float);
LifetimeSpawnFn oLifetimeSpawn;
void __fastcall HookLifetimeSpawn(void* mod, void* edx, void* owner, int offset, float spawnTime) {
    oLifetimeSpawn(mod, edx, owner, offset, spawnTime);
    if (g_lifetimeFactor == 1.0f || !owner) return;
    uint8_t kind = ClassifyEmitterInstance(owner);
    // MeshPhysX (kind == 1) is stretched in HookAddParticle; SpritePhysX (2) & CpuMesh (3) here.
    if (kind == 2 || kind == 3) {
        int active = ub::At<int>(owner, 0xC4);
        int stride = ub::At<int>(owner, 0xC0);
        uint16_t* indices = ub::At<uint16_t*>(owner, 0x34);
        uint8_t* data = ub::At<uint8_t*>(owner, 0x30);
        if (indices && data && active >= 0) {
            uint8_t* p = data + (size_t)indices[active] * (size_t)stride;
            float invScale = 1.0f / g_lifetimeFactor;
            ub::At<float>(p, 0x1C) *= invScale; // OneOverMaxLifetime
            ub::At<float>(p, 0x0C) *= invScale; // RelativeTime (= invLife * spawnTime)
        }
    }
}

// ---- Hook 6: PreUpdateParticles (0x1095460) & UpdateOrbit (0x10955F0)
// Remaps RelativeTime -> CurveTime across all UpdateModules and applies FadeScale shrink to Size
// for PhysX sprite debris (kind == 2) and non-PhysX CPU mesh debris (kind == 3).

constexpr int kMaxSavedParticles = 4096;
struct CpuRemapState {
    void* activeOwner;
    int savedCount;
    float fadeSeconds;
    uint16_t savedSlots[kMaxSavedParticles];
    float savedRelTime[kMaxSavedParticles];
};
thread_local CpuRemapState g_cpuRemap;

using PreUpdateFn = void(__fastcall*)(void*, void*, float, int);
PreUpdateFn oPreUpdate;
void __fastcall HookPreUpdate(void* inst, void* edx, float dt, int param2) {
    oPreUpdate(inst, edx, dt, param2);
    g_cpuRemap.activeOwner = nullptr;
    g_cpuRemap.savedCount = 0;
    if (!inst) return;
    uint8_t kind = ClassifyEmitterInstance(inst); TallySimple(inst, dt, kind);
    if (kind != 2 && kind != 3 && kind != 4) return;
    const float factor = kind == 4 ? 1.0f : g_lifetimeFactor;
    if (factor == 1.0f && g_fadeSeconds <= 0.0f) return;

    int active = ub::At<int>(inst, 0xC4);
    int stride = ub::At<int>(inst, 0xC0);
    uint16_t* indices = ub::At<uint16_t*>(inst, 0x34);
    uint8_t* data = ub::At<uint8_t*>(inst, 0x30);
    if (!indices || !data || active <= 0) return;

    if (g_clear == 2 && kind != 4) for (int k = 0; k < active; ++k)               // a restart; paper and leaves of the level stay
        ub::At<float>(data + (size_t)indices[k] * (size_t)stride, 0x0C) = kLastMoment;
    int n = std::min(active, kMaxSavedParticles);
    g_cpuRemap.activeOwner = inst;
    g_cpuRemap.savedCount = n;
    g_cpuRemap.fadeSeconds = kind == 4 ? std::min(g_fadeSeconds, kLooseFade) : g_fadeSeconds;
    const float invFactor = 1.0f / factor;

    for (int k = 0; k < n; ++k) {
        uint16_t slot = indices[k];
        uint8_t* p = data + (size_t)slot * (size_t)stride;
        float rel = ub::At<float>(p, 0x0C);
        float invLife = ub::At<float>(p, 0x1C);
        g_cpuRemap.savedSlots[k] = slot;
        g_cpuRemap.savedRelTime[k] = rel;
        if (kind == 4 && invLife > 0 && dt > 0 && ub::At<float>(p, 0x38) < -100) {       // falling, and it would go now: not while it is in the picture
            const float left = (1 - rel) / invLife, end = std::min(g_cpuRemap.fadeSeconds, 0.5f / invLife); const bool mesh = *(uintptr_t*)inst == kVtblCpuMesh;
            if (left < end && left + 2 * dt >= end && (mesh || ub::At<float>(p, 0x6C) > .5f) && g_sight.Sees(&ub::At<float>(p, 0x10), std::fabs(ub::At<float>(p, 0x50)) * (mesh ? CpuMeshRadius(inst) : .5f)))
                rel = g_cpuRemap.savedRelTime[k] = ub::At<float>(p, 0x0C) = 1 - end * invLife;
        }
        if (factor != 1.0f && invLife > 0.0f) {
            float totalLife = 1.0f / invLife;
            float stockLife = totalLife * invFactor;
            ub::At<float>(p, 0x0C) = CurveTime(rel * totalLife, stockLife, totalLife, kDefaultTauHold);
        }
    }
}

using UpdateOrbitFn = void(__fastcall*)(void*, void*, float);
UpdateOrbitFn oUpdateOrbit;
void __fastcall HookUpdateOrbit(void* inst, void* edx, float dt) {
    if (inst && g_cpuRemap.activeOwner == inst && g_cpuRemap.savedCount > 0) {
        int stride = ub::At<int>(inst, 0xC0);
        uint8_t* data = ub::At<uint8_t*>(inst, 0x30);
        // Restore true RelativeTime for all slots saved before UpdateModules (even if ParticleIndices reordered).
        if (data) {
            for (int k = 0; k < g_cpuRemap.savedCount; ++k) {
                uint8_t* p = data + (size_t)g_cpuRemap.savedSlots[k] * (size_t)stride;
                ub::At<float>(p, 0x0C) = g_cpuRemap.savedRelTime[k];
            }
            // Apply smooth shrink fade to Size (+0x50..+0x58) on currently active particles.
            if (g_fadeSeconds > 0.0f) {
                int active = ub::At<int>(inst, 0xC4);
                uint16_t* indices = ub::At<uint16_t*>(inst, 0x34);
                if (indices) {
                    for (int k = 0; k < active; ++k) {
                        uint8_t* p = data + (size_t)indices[k] * (size_t)stride;
                        float invLife = ub::At<float>(p, 0x1C);
                        if (invLife > 0.0f) {
                            float totalLife = 1.0f / invLife;
                            float rem = (1.0f - ub::At<float>(p, 0x0C)) * totalLife;
                            float s = FadeScale(rem, g_cpuRemap.fadeSeconds, totalLife);
                            if (s < 1.0f) {
                                ub::At<float>(p, 0x50) *= s;
                                ub::At<float>(p, 0x54) *= s;
                                ub::At<float>(p, 0x58) *= s;
                            }
                        }
                    }
                }
            }
        }
        g_cpuRemap.activeOwner = nullptr;
        g_cpuRemap.savedCount = 0;
    }
    oUpdateOrbit(inst, edx, dt);
}

// ---- Hook 5: FPhysXParticleSystem::Ctor (0xE86F20) — scale MaxParticles for debris systems

using ParSysCtorFn = void*(__fastcall*)(void*, void*, void*);
ParSysCtorFn oParSysCtor;
void* __fastcall HookParSysCtor(void* fParSys, void* edx, void* uParSys) {
    if (uParSys && g_lifetimeFactor > 1.0f) {
        int simMethod = (int)ub::At<uint8_t>(uParSys, 0x6C);
        uint32_t flags = ub::At<uint32_t>(uParSys, 0x54);
        if (simMethod == 1 && (flags & 4u) != 0 && (flags & 2u) == 0 && ub::At<float>(uParSys, 0x68) <= kCarriedByAir) {      // litter in the wind keeps the level's own limit
            int& maxP = ub::At<int>(uParSys, 0x3C);
            maxP = RaisedLimit(maxP, g_debrisMax);
        }
    }
    return oParSysCtor(fParSys, edx, uParSys);
}

// ---- Hook 7: FracturedStaticMeshActor::SpawnPartMulti (0xBB8420) — stretch & smoothly shrink chunks

struct TrackedFracPart {
    void* actor;
    int objIndex;
    float baseScale;
    float totalLife;
};
TrackedFracPart g_fracParts[512];
int g_fracCount;

using SpawnPartMultiFn = void*(__fastcall*)(void*, void*, void*, float, float, float, float, float, float);
SpawnPartMultiFn oSpawnPartMulti;
void* __fastcall HookSpawnPartMulti(void* self, void* edx, void* indices,
                                    float vx, float vy, float vz, float ax, float ay, float az) {
    void* part = oSpawnPartMulti(self, edx, indices, vx, vy, vz, ax, ay, az);
    if (!part) return nullptr;
    static int count; if (++count <= 40) ub::Log("debris: rigid chunk %d broke off, life %.1f s, physics %d", count, ub::At<float>(part, 0xA0), ub::At<uint8_t>(part, 0x68));
    float& life = ub::At<float>(part, 0xA0); // Actor::LifeSpan
    if (life > 0.0f && g_lifetimeFactor != 1.0f) {
        life = StretchedLifetime(life, g_lifetimeFactor);
    }
    for (int i = 0; i < g_fracCount; ++i) if (g_fracParts[i].actor == part) g_fracParts[i--] = g_fracParts[--g_fracCount];       // memory used again
    if (life > 0.0f && g_fadeSeconds > 0.0f && g_fracCount < (int)_countof(g_fracParts)) {
        g_fracParts[g_fracCount++] = {
            part, ub::At<int>(part, 0x04), ub::At<float>(part, 0x154), life
        };
    }
    return part;
}

void UpdateFracturedParts() {
    if (g_fracCount <= 0) return;
    void** objs = ub::Global<void**>(kGObjects);
    int numObjs = ub::Global<int>(kGObjects + 4);
    auto setDrawScale = (void(__fastcall*)(void*, void*, float))0xB8E6A0;
    for (int i = 0; i < g_fracCount; ) {
        auto& e = g_fracParts[i];
        bool alive = objs && e.objIndex >= 0 && e.objIndex < numObjs && objs[e.objIndex] == e.actor
                     && (ub::At<uint32_t>(e.actor, 0x3C) & 0x40u) == 0; // !bDeleteMe
        if (!alive) {
            g_fracParts[i] = g_fracParts[--g_fracCount];
            continue;
        }
        float& rem = ub::At<float>(e.actor, 0xA0);
        if (e.totalLife == 0) { rem = 0.001f; setDrawScale(e.actor, nullptr, 0.001f); g_fracParts[i] = g_fracParts[--g_fracCount]; continue; }      // restart
        if (rem > 0 && rem < g_fadeSeconds && rem + 0.1f > g_fadeSeconds && g_fracCount < 128 && g_sight.Sees(&ub::At<float>(e.actor, 0xE8), 25)) rem = g_fadeSeconds;      // not while somebody looks
        float s = FadeScale(rem, g_fadeSeconds, e.totalLife);
        if (s < 1.0f) {
            setDrawScale(e.actor, nullptr, std::max(0.001f, e.baseScale * s));
        }
        ++i;
    }
}

// ---- Global DebrisMax cap enforcement: pieces nobody sees fade first

struct EvictCand {
    uint16_t setIdx;
    uint16_t renderIdx;
    float score;
};
constexpr int kMaxCandidates = 16384;
EvictCand g_cands[kMaxCandidates];
int g_mostPieces, g_mostLaid, g_early; float g_youngest = 1e9f;                    // for the log

// Puts a flying piece at this point of its life and on the list of those that leave.
void Expire(DebrisSetState& st, int idx, float newRel) {
    uint8_t* p = ub::At<uint8_t*>(st.set, 0x08) + (size_t)idx * (size_t)ub::At<int>(st.set, 0x04);
    ub::At<float>(p, 0x0C) = newRel;
    ((int(__fastcall*)(void*, void*, int))0x10AD160)(st.set, nullptr, idx);
    ub::At<uint32_t>(p, 0x10) |= 2u; // FIFO-evicted flag (matches 0x10AD2D0)
    // Mirror bumped RelativeTime into FBaseParticle for PhysX sprite debris so shrink begins immediately.
    if (!st.isMesh) {
        void* em = ub::At<void*>(st.set, 0x44);
        if (em && idx < ub::At<int>(em, 0xC4)) {
            uint16_t* indices = ub::At<uint16_t*>(em, 0x34);
            uint8_t* data = ub::At<uint8_t*>(em, 0x30);
            if (indices && data) {
                uint8_t* bp = data + (size_t)indices[idx] * (size_t)ub::At<int>(em, 0xC0);
                ub::At<float>(bp, 0x0C) = newRel;
            }
        }
    }
    st.dirty = true;
}

// A restart from a checkpoint reloads the script levels, and the windows in them are whole again. In the original the few pieces of the last try are
// gone by then. Ours fly longer and lie for minutes, beside a new window. So everything from before the restart goes with it.
void ClearPieces() {
    if (g_clear != 1) return;
    g_clear = 2; g_stepped = 0; g_cleared = ub::Now();
    int lying = 0, flying = 0;
    for (int s = 0; s < g_setTop; ++s) {
        auto& st = g_sets[s];
        if (!st.set) continue;
        if (!st.laid.empty()) { lying += (int)st.laid.size(); ForgetLaid(st); }
        const uint8_t* particles = ub::At<const uint8_t*>(st.set, 0x08);
        if (!st.isDebris || !particles) continue;
        const int n = ub::At<int>(st.set, 0x10), stride = ub::At<int>(st.set, 0x04);
        for (int i = 0; i < n; ++i) if (ub::At<float>(particles + (size_t)i * (size_t)stride, 0x0C) < kLastMoment) { Expire(st, i, kLastMoment); ++flying; }
    }
    for (int i = 0; i < g_fracCount; ++i) g_fracParts[i].totalLife = 0;          // UpdateFracturedParts knows whether they still exist
    if (lying || flying) ub::Log("debris: restart, %d lying and %d flying pieces go with it", lying, flying);
}

void EnforceDebrisCap() {
    const float dt = g_stepped; g_stepped = 0;
    if (g_clear == 2 && (dt > 0 || ub::Now() - g_cleared > .5)) g_clear = 0;
    if (g_debrisMax <= 0 || dt <= 0) return;                                  // nothing has changed since the last time

    int totalNonFading = 0;
    for (int s = 0; s < g_setTop; ++s) {
        auto& st = g_sets[s];
        if (!st.set || !st.isDebris) continue;
        int n = ub::At<int>(st.set, 0x10);
        int stride = ub::At<int>(st.set, 0x04);
        const uint8_t* particles = ub::At<const uint8_t*>(st.set, 0x08);
        if (!particles || n <= 0) continue;
        for (int i = 0; i < n; ++i) {
            if ((ub::At<uint8_t>(particles + (size_t)i * (size_t)stride, 0x10) & 1u) == 0) {
                ++totalNonFading;
            }
        }
    }
    g_mostPieces = std::max(g_mostPieces, totalNonFading);
    int laid = 0; for (auto& st : g_sets) if (st.set) for (auto& l : st.laid) laid += l.left > g_fadeSeconds;
    g_mostLaid = std::max(g_mostLaid, laid);
    // Lying pieces only have to be drawn. Those nobody sees go first, a few at a time.
    if (int over = std::min(laid - g_debrisMax, MayShrinkNow(dt)); over > 0) {
        struct Far { float d; Laid* l; }; Far far_[160]; int n = 0;            // the `over` least missed ones, see Sight::Spare
        for (auto& st : g_sets) if (st.set) for (size_t i = 0; i < st.laid.size(); ++i) {
            Laid& l = st.laid[i]; if (l.left <= g_fadeSeconds) continue;
            const float* t = &st.laidFull[i*12]; float d = g_sight.on ? g_sight.Spare(t, Radius(st.set, t)) : l.total - l.left;
            if (n == over && d <= far_[0].d) continue;
            int k = n < over ? n++ : 0;
            if (k) { while (k > 0 && far_[k-1].d > d) { far_[k] = far_[k-1]; --k; } } else while (k + 1 < n && far_[k+1].d < d) { far_[k] = far_[k+1]; ++k; }
            far_[k] = { d, &l };
        }
        for (int i = 0; i < n; ++i) { g_youngest = std::min(g_youngest, far_[i].l->total - far_[i].l->left); if (g_tally) for (auto& st : g_sets) if (st.set) for (size_t q = 0; q < st.laid.size(); ++q) if (&st.laid[q] == far_[i].l) Tally(LyingLimit, st.set, &st.laidFull[q*12]); far_[i].l->left = g_fadeSeconds; ++g_early; }
    }
    if (totalNonFading <= g_debrisMax) return;

    int excess = totalNonFading - g_debrisMax;
    int candCount = 0;
    auto getViewer = (int(__fastcall*)(void*, void*, float*))0xE835F0;

    for (int s = 0; s < g_setTop; ++s) {
        auto& st = g_sets[s];
        if (!st.set || !st.isDebris) continue;
        int n = ub::At<int>(st.set, 0x10);
        int stride = ub::At<int>(st.set, 0x04);
        const uint8_t* particles = ub::At<const uint8_t*>(st.set, 0x08);
        void* uParSys = *ub::At<void**>(st.set, 0x3C);
        void* psys = uParSys ? ub::At<void*>(uParSys, 0x90) : nullptr;
        const uint8_t* physBuf = psys ? ub::At<const uint8_t*>(psys, 0x08) : nullptr;
        if (!particles || !physBuf || n <= 0) continue;

        float cam[3] = { 0.0f, 0.0f, 0.0f };
        bool hasCam = getViewer(psys, nullptr, cam) != 0;

        for (int i = 0; i < n && candCount < kMaxCandidates; ++i) {
            const uint8_t* p = particles + (size_t)i * (size_t)stride;
            if ((ub::At<uint8_t>(p, 0x10) & 1u) != 0) continue; // already in DeathRow / fading
            float invLife = ub::At<float>(p, 0x08);
            float relTime = ub::At<float>(p, 0x0C);
            float age = (invLife > 0.0f) ? (relTime / invLife) : 0.0f;
            if (!MayLeaveEarly(age, invLife, g_lifetimeFactor)) continue;
            float distSq = 0.0f;
            if (hasCam) {
                int simIdx = ub::At<int>(p, 0x00);
                const float* pos = (const float*)(physBuf + (size_t)simIdx * 32u);
                float dx = pos[0] * 50.0f - cam[0];
                float dy = pos[1] * 50.0f - cam[1];
                float dz = pos[2] * 50.0f - cam[2];
                distSq = dx * dx + dy * dy + dz * dz;
            }
            // Pieces in the picture come last, the smallest of them first.
            const float* pos = (const float*)(physBuf + (size_t)ub::At<int>(p, 0x00) * 32u); const float at[3] = { pos[0] * 50, pos[1] * 50, pos[2] * 50 };
            float spare = g_sight.on ? g_sight.Spare(at, st.isMesh ? MeshRadius(st.set) * std::fabs(ub::At<float>(p, 0x34)) : 2.0f) : 1;
            g_cands[candCount++] = { (uint16_t)s, (uint16_t)i, spare < 1 ? spare - 1 : EvictionScore(age, distSq) + (st.isMesh ? 0.0f : 3.0f) };    // glitter before shards
        }
    }

    if (candCount <= 0) return;
    int toEvict = std::min(excess, candCount);
    std::nth_element(g_cands, g_cands + toEvict, g_cands + candCount,
                     [](const EvictCand& a, const EvictCand& b) { return a.score > b.score; });

    for (int k = 0; k < toEvict; ++k) {
        auto& st = g_sets[g_cands[k].setIdx];
        int idx = g_cands[k].renderIdx;
        uint8_t* p = ub::At<uint8_t*>(st.set, 0x08) + (size_t)idx * (size_t)ub::At<int>(st.set, 0x04);
        float invLife = ub::At<float>(p, 0x08);
        if (invLife > 0) { if (st.isMesh && st.flatTransforms) Tally(FlyingLimit, st.set, st.flatTransforms + (size_t)idx * 12u); ++g_early; g_youngest = std::min(g_youngest, ub::At<float>(p, 0x0C) / invLife); }
        Expire(st, idx, EvictRelativeTime(ub::At<float>(p, 0x0C), invLife, std::min(g_fadeSeconds, 1.0f)));
    }
}

// ---- WorldInfo / TdEmitterPool limits

char* GetWorldInfo() {
    char* w = ub::Global<char*>(0x1FFBCA4);
    if (!w) return nullptr;
    char* lvl = ub::At<char*>(w, 0x50);
    if (!lvl) return nullptr;
    char** actors = ub::At<char**>(lvl, 0x3C);
    return actors ? actors[0] : nullptr;
}

// The rigid-body tick already visits these objects (KActor included). Remember only the last tick's values,
// never a pointer that would have to survive a level change. No search here.
struct LooseBodies {
    struct Body { float at[3], speed[3], radius; } bodies[32];
    int count;
} g_loose[2];
int g_collect;
void __fastcall SyncLoose(void* actor, void* edx) {
    ((void(__fastcall*)(void*, void*))0xEA3980)(actor, edx);     // includes effects.cpp's Sync when installed
    auto& list = g_loose[g_collect];
    if (!g_sleepers || list.count == (int)std::size(list.bodies) || ub::At<uint8_t>(actor, 0x68) != 10 ||
        (ub::At<unsigned>(actor, 0x3C) & 0x40)) return;
    void* comp = ub::At<void*>(actor, 0x170);
    void* body = comp ? ub::At<void*>(comp, 0x12C) : nullptr;
    if (!body || !ub::At<void*>(body, 0x60)) return;
    if (!wake::SolidContact(ub::At<uint8_t>(comp, 0x110), ub::At<unsigned>(comp, 0x114))) return;
    const float* v = &ub::At<float>(actor, 0x100);
    if (wake::SpeedSq(v) <= wake::kMovingSq) return;
    auto& b = list.bodies[list.count++];
    memcpy(b.at, (char*)comp + 0xCC, 12); memcpy(b.speed, v, 12);
    b.radius = std::min(ub::At<float>(comp, 0xE4), 80.0f);
}

// Feet kick, not the cylinder: measured with all pieces left in PhysX, the nearest body was one of the two feet every time, 18 to 29 units away,
// while a running leg swings ahead of the cylinder and faster than the pawn. Bodies that follow the animation report no speed, so it comes from
// where they were at the last search. Only addresses are compared, nothing behind an old one is read.
struct Limbs {
    struct Seen { const void* body; float at[3]; double when; } seen[256];
    bool Speed(const void* body, const float* at, double now, float* v) {
        // Its own entry, or the one not used for the longest time among eight. With a single place per body, two feet could push each other out
        // in every step, and neither of them ever had a speed.
        const size_t first = ((uintptr_t)body >> 4) * 2654435761u >> 24; Seen* own = &seen[first];
        for (size_t k = 0; k < 8; ++k) { Seen& e = seen[(first + k) % std::size(seen)]; if (e.body == body) { own = &e; break; } if (e.when < own->when) own = &e; }
        Seen& s = *own;
        const double dt = now - s.when; const bool known = s.body == body && dt > 1e-4 && dt < 0.2;
        if (known) for (int k = 0; k < 3; ++k) v[k] = float((at[k] - s.at[k]) / dt);
        if (!known || dt > 0) { s.body = body; memcpy(s.at, at, 12); s.when = now; }
        return known && wake::SpeedSq(v) < 2500.f * 2500.f;                    // faster: the pawn was put somewhere else
    }
} g_limbs;
float g_reach = 60;   // a player running back and forth over glass: 129 kicks with all pieces left in PhysX, 112 with 30, 135 with 60
bool NearLying(const float* at, float reach) {
    for (int i = 0; i < g_setTop; ++i) if (const auto& st = g_sets[i]; st.set && st.positions.count) {
        bool in = true; for (int k = 0; k < 3; ++k) in &= at[k] + reach > st.laidBox.lo[k] && at[k] - reach < st.laidBox.hi[k];
        if (in) return true;
    }
    return false;
}

struct Movers {
    wake::Sweep paths[128];
    int count = 0;
    void Add(const float* at, const float* v, float radius, float dt) {
        if (count < (int)std::size(paths) && paths[count].Make(at, v, radius, dt)) ++count;
    }
    // Ragdoll root velocity can be zero even when its limbs fall. Use the lowest moving bodies of the physics asset.
    bool Falling(void* pawn, float dt) {
        void* inst = Bodies(pawn); if (!inst) return false;
        const int begin = count;
        using Read = float*(__fastcall*)(void*, void*, float*);
        for (int i = 0; i < ub::At<int>(inst, 0x48); ++i) {
            void* body = ub::At<void**>(inst, 0x44)[i];
            if (!body || !ub::At<void*>(body, 0x60)) continue;
            float v[3]; alignas(16) float m[16];
            ((Read)0xBD6E00)(body, nullptr, v);
            if (wake::SpeedSq(v) <= wake::kMovingSq) continue;
            ((Read)0xBD6DB0)(body, nullptr, m);
            Add(m + 12, v, 18, dt);
            if (count - begin > 4) {
                int highest = begin;
                for (int j = begin + 1; j < count; ++j) if (paths[j].start[2] > paths[highest].start[2]) highest = j;
                paths[highest] = paths[--count];
            }
        }
        return count > begin;
    }
    // True if this pawn has bodies near the ground. They may all stand still.
    bool Feet(void* pawn, const float* sole, float dt) {
        void* inst = Bodies(pawn); if (!inst) return false;
        bool any = false;
        for (int i = 0; i < ub::At<int>(inst, 0x48); ++i) {
            void* body = ub::At<void**>(inst, 0x44)[i]; if (!body || !ub::At<void*>(body, 0x60)) continue;
            alignas(16) float m[16]; ((float*(__fastcall*)(void*, void*, float*))0xBD6DB0)(body, nullptr, m);
            if (m[14] > sole[2] + 60 || m[14] < sole[2] - 60) continue;
            any = true; float v[3]; if (g_limbs.Speed(body, m + 12, ub::Shared().glideClock, v)) Add(m + 12, v, g_reach, dt);
        }
        return any;
    }
    void Gather(char* wi, float dt) {
        for (void* pawn = ub::At<void*>(wi, 0xCE4); pawn; pawn = ub::At<void*>(pawn, 0x1D0)) {
            if (ub::At<unsigned>(pawn, 0x3C) & 0x40) continue;     // bDeleteMe, not dead
            if ((ub::At<int>(pawn, 0x2B8) <= 0 || ub::At<uint8_t>(pawn, 0x68) == 10) && Falling(pawn, dt)) continue;
            void* cylinder = ub::At<void*>(pawn, 0x368);
            if (!cylinder) continue;
            float feet[3]; memcpy(feet, (char*)pawn + 0xE8, 12);
            feet[2] -= ub::At<float>(cylinder, 0x1BC);
            if (!NearLying(feet, 150) || Feet(pawn, feet, dt)) continue;
            Add(feet, &ub::At<float>(pawn, 0x100), ub::At<float>(cylinder, 0x1C0), dt);
        }
        const auto& list = g_loose[1-g_collect];
        for (int i = 0; i < list.count; ++i) {
            const auto& b = list.bodies[i];
            Add(b.at, b.speed, b.radius, dt);
        }
    }
};

// The force and FBox are stack locals shared by successive actors. The radial tick keeps its actor
// in ESI (0xEA738D), the cylindrical tick in EBX (0xEA8282). Use the address only as a key.
void* oFluidForce;
void __fastcall RememberWind(void* manager, const void* actor, const wake::WindBox* box) {
    if (manager != g_windManager) { g_windManager = manager; g_wind.count = 0; }
    if (box) g_wind.Remember(actor, *box, ub::Now());
}
__declspec(naked) void FluidForce() {
    __asm {
        cmp dword ptr [esp], 0EA77C3h
        je radial
        cmp dword ptr [esp], 0EA88A3h
        jne original
        mov eax, ebx
        jmp remember
    radial:
        mov eax, esi
    remember:
        push ecx
        push edx
        mov edx, eax
        push dword ptr [esp+16]   // second stack argument, after saving ECX and EDX
        call RememberWind
        pop edx
        pop ecx
    original:
        jmp dword ptr [oFluidForce] // original manager, force and box, ret 8
    }
}

// Only consider sets still registered with this scene after the engine's synchronization and LOD pass.
void FindWakes(void* manager, const Movers& movers, wake::Nearest& queue) {
    const bool wind = g_wind.count && manager == g_windManager;
    if (!movers.count && !wind) return;
    int room = ub::At<int>(manager, 0x30);
    const bool lod = !ub::At<int>(manager, 4);
    for (int a = 0; a < ub::At<int>(manager, 0x18); ++a) {
        void* asset = ub::At<void**>(manager, 0x14)[a];
        void* sys = ub::At<void*>(asset, 0x90);
        if (!sys) continue;
        if (lod) room -= ((int(__fastcall*)(void*, void*))0xE83490)(sys, nullptr);
        unsigned flags = ub::At<unsigned>(asset, 0x54);
        const int paths = (flags & 1) ? movers.count : 0; // dynamic contact is optional for fluid forces
        if ((!paths && !wind) || (flags & 0x10) || !ub::At<void*>(sys, 0) ||
            !ub::At<void*>(sys, 8) || !ub::At<void*>(sys, 0x20) || !ub::At<void*>(sys, 0x24)) continue;
        for (int k = 0; k < ub::At<int>(sys, 0x78); ++k) {
            void* set = ub::At<void**>(sys, 0x74)[k];
            if (*(uintptr_t*)set != kVtblSetMesh || ub::At<int>(set, 4) != sizeof(MeshParticle)) continue;
            auto* st = FindSetState(set);
            if (!st || !st->positions.count || *ub::At<void**>(set, 0x3C) != asset) continue;
            void* render = ub::At<void*>(set, 0x44);
            if (!render || ub::At<int>(render, 0x0C) <= 0) continue;
            for (int j = 0; j < paths; ++j) {
                const auto& path = movers.paths[j];
                if (!path.Near(st->laidBox.lo, st->laidBox.hi)) continue;
                queue.Search(path, int(st - g_sets), st->positions, [st](int i) { return st->laid[i].left > g_fadeSeconds; });
            }
            if (wind) g_wind.Search(int(st - g_sets), st->laidBox.lo, st->laidBox.hi, st->positions, st->windChecked,
                queue, [st](int i) { return st->laid[i].left > g_fadeSeconds; });
        }
    }
    if (lod) queue.count = std::clamp(room, 0, queue.count);
}

// 0xAC1757: previous results fetched, stock spawns and ID remapping first, simulate only at 0xAC1AE6.
void __fastcall SubmitWakes(void* manager, void* edx) {
    ((void(__fastcall*)(void*, void*))0xF8F990)(manager, edx);
    if (!(g_wakeDt > 0)) return;
    char* world = ub::Global<char*>(0x1FFBCA4);
    char* scene = world ? ub::At<char*>(world, 0x160) : nullptr;
    if (!scene || ub::At<void*>(scene, 0x74) != manager || ub::At<int>(scene, 0x7C)) return;
    const float dt = g_wakeDt; g_wakeDt = 0;
    char* wi = GetWorldInfo();
    if (!wi || !g_sleepers) return;
    wake::Nearest queue(g_budget.Allow(dt, g_wakeActive));
    if (!queue.limit) return;
    double begin = ub::Now();
    Movers movers;
    movers.Gather(wi, dt);
    FindWakes(manager, movers, queue);
    double us = (ub::Now() - begin) * 1e6;
    g_wakeStats.us += us; g_wakeStats.worst = std::max(us, g_wakeStats.worst);
    int made = 0;
    for (int j = 0; j < queue.count; ++j) {
        const int s = queue.hits[j].set;
        if (s < 0) continue;
        int indices[wake::kBatch], n = 0, bodyHits = 0;
        for (int k = j; k < queue.count; ++k) if (queue.hits[k].set == s) {
            bodyHits += queue.hits[k].distanceSq < wake::kWindRank;
            indices[n++] = queue.hits[k].index; queue.hits[k].set = -1;
        }
        auto& st = g_sets[s];
        void* sys = ub::At<void*>(*ub::At<void**>(st.set, 0x3C), 0x90);
        made += ReturnToFluid(st, sys, indices, n, (FluidAdd)0xE85D70, bodyHits);
    }
    g_budget.credit -= made;
    g_wakeStats.total += made; g_wakeStats.most = std::max(g_wakeStats.most, made);
}

void PreTick(float) {
    UpdateSight(); UpdateFracturedParts();

    static char* lastWorldInfo = nullptr;
    static void* lastPool = nullptr; static int raisedFx;
    char* wi = GetWorldInfo();
    if (g_wind.count) {
        if (!wi || wi != lastWorldInfo) g_wind.count = 0;
        else g_wind.Expire(ub::Now());
    }
    if (!wi) return;

    if (wi != lastWorldInfo) {
        lastWorldInfo = wi;
        g_wakeDt = 0; g_budget = {}; g_loose[0].count = g_loose[1].count = 0;
        std::memset(g_emitterCache, 0, sizeof g_emitterCache);
    }
    if (g_lifetimeFactor > 1.0f) {            // every tick: a new level can sit at the old address
        int& lodMax = ub::At<int>(wi, 0xDFC); // VerticalProperties.Emitters.ParticlesLodMax
        int wantLod = (g_debrisMax > 0) ? std::min(std::max(g_debrisMax * 2, 15000), 20000) : 20000;
        if (lodMax > 0 && lodMax < wantLod) lodMax = wantLod;
        int& pktMax = ub::At<int>(wi, 0xE00); // VerticalProperties.Emitters.PacketsPerPhysXParticleSystemMax
        if (pktMax > 0 && pktMax < 900) pktMax = 900;
    }

    void* pool = ub::At<void*>(wi, 0xD90); // WorldInfo.MyEmitterPool
    if (pool && (pool != lastPool || ub::At<int>(pool, 0x1DC) != raisedFx)) {
        lastPool = pool;
        if (g_lifetimeFactor > 1.0f) {
            int& maxFx = ub::At<int>(pool, 0x1DC); // EmitterPool.MaxActiveEffects (stock 20)
            if (maxFx > 0) {
                int wantFx = std::min(std::max((int)std::ceil((double)maxFx * g_lifetimeFactor), 64), 256);
                if (wantFx > maxFx) {
                    ub::Log("debris: EmitterPool.MaxActiveEffects %d -> %d", maxFx, wantFx);
                    maxFx = wantFx;
                }
            }
        }
        raisedFx = ub::At<int>(pool, 0x1DC);
    }
    ProtectKeepers(wi);
}

#define WAYS(k) g_ways[k], g_ways[k] ? g_waySpeed[k] / g_ways[k] : 0
void PostTick(float) {
    EnforceDebrisCap(); ClearPieces(); CountOrphans();
    if (g_wakes) {
        g_collect = 1 - g_collect; g_loose[g_collect].count = 0;
        if (g_wakeLog) ReportProbes();
    }
    static double said; double now = ub::Now();
    if (now - said > 5) {
        int mesh = 0, flat = 0, resting = 0, sets = 0;
        for (auto& st : g_sets) if (st.set) { ++sets; int n = ub::At<int>(st.set, 0x10); (st.isMesh ? mesh : flat) += n; if (st.isMesh && st.slots) for (int i = 0; i < n && i < st.capacity; ++i) resting += st.slots[i].resting; }
        if (sets || g_wakeStats.total) ub::Log("debris: %d sets, %d solid pieces of which %d rest, %d flat ones, %d rigid chunks, %d taken out of the simulation, up to %d lying, %d left far away and unseen, %d woken (%d most in a step, %d active), %d started moving again, %d shifted by %.1f m in all, after a kick %d (%.1f m/s) %d (%.1f) %d (%.1f) %d (%.1f), search %.1f us total %.1f us worst, vanished %d flying %d lying",
            sets, mesh, resting, flat, g_fracCount, g_laidDown, g_mostLaid, g_lost, g_wakeStats.total, g_wakeStats.most, g_wakeActive, g_kicked, g_shifted, g_shiftedBy, WAYS(0), WAYS(1), WAYS(2), WAYS(3), g_wakeStats.us, g_wakeStats.worst, g_popped, g_poppedLying);
        if (g_wind.count || g_wakeStats.wind) ub::Log("debris wind: %d active zones, %d woken by wind", g_wind.count, g_wakeStats.wind);
        g_laidDown = g_mostLaid = g_lost = g_kicked = g_shifted = 0; g_shiftedBy = 0; std::memset(g_ways, 0, sizeof g_ways); std::memset(g_waySpeed, 0, sizeof g_waySpeed); g_wakeStats = {};
        if (g_mostPieces) ub::Log("debris: up to %d flying pieces, %d left early (limit %d), the youngest after %.1f s", g_mostPieces, g_early, g_debrisMax, g_early ? g_youngest : 0);
        if (g_tally && g_held) ub::Log("sight: %d times a flying piece stayed because it was in the picture, %.2f m/s, still for %.2f s on average", g_held, g_heldSpeed / g_held, g_heldStill / g_held); g_held = 0; g_heldSpeed = g_heldStill = 0;
        SayTally(); said = now; g_mostPieces = g_early = 0; g_youngest = 1e9f;
    }
}

using ReloadFn = void(__fastcall*)(void*, void*);
ReloadFn oReload;
void __fastcall HookReload(void* ecx, void* edx) { g_clear = 1; oReload(ecx, edx); }

// Slow frames only. Count sprites separately, including simulated fog.
// The counter service includes pieces already taken out to lie on the floor.
void FlyingPieces(int& flying, int& sprites) {
    flying = g_fracCount;
    sprites = 0;
    for (int i = 0; i < g_setTop; ++i) {
        auto& st = g_sets[i];
        if (!st.set) continue;
        const int n = ub::At<int>(st.set, 0x10);
        if (!st.isMesh) sprites += n;
        if (st.isDebris) flying += n - (st.isMesh ? std::clamp(st.restingCount, 0, n) : 0);
    }
}

bool Early() {
    g_lifetimeFactor = std::max(0.1f, ub::CfgFloat("Physics", "DebrisLifetime", 4.0f));
    g_fadeSeconds = std::max(0.0f, ub::CfgFloat("Physics", "DebrisFade", 3.0f));
    g_lieSeconds = std::max(0.0f, ub::CfgFloat("Physics", "DebrisLies", 60.0f));
    g_debrisMax = std::max(0, ub::CfgInt("Physics", "DebrisMax", 4000));
    g_layDown = ub::CfgBool("Physics", "DebrisRests", true);
    g_smooth = ub::CfgBool("Physics", "SmoothDebris", true); g_tally = ub::CfgBool("Harness", "DebrisSight", false);

    bool ok = true;
    ok &= ub::PatchCall(0x10D1BBA, 0x10D0780, (void*)MeshSetUpdate, "debris mesh update");
    ok &= ub::HookFn(0x10D6410, (void*)SpriteSetUpdate, (void**)&oSpriteUpdate, "\x83\xEC\x20\x53\x8B\xD9", 6, "glitter and sparks update");
    ok &= ub::HookFn(0x10AE7F0, (void*)HookEmitterTick, (void**)&oEmitterTick, "\x83\xEC\x20\x57\x8B\xF9", 6, "debris box");
    ok &= ub::HookFn(0x10ACFC0, (void*)HookAddParticle, (void**)&oAddParticle,
                     "\x51\x53\x55\x56\x8B\xF1", 6, "debris PhysX add");
    ok &= ub::HookFn(0x10AD0B0, (void*)HookRemoveParticleRaw, (void**)&oRemoveParticleRaw,
                     "\x83\xEC\x08\x0F\x57\xC0", 6, "debris PhysX remove");
    ok &= ub::HookFn(0x10AD5D0, (void*)HookSetDtor, (void**)&oSetDtor,
                     "\x6A\xFF\x68\xDB\x27\x9C\x01", 7, "debris PhysX set dtor");
    ok &= ub::HookFn(0xD70340, (void*)HookLifetimeSpawn, (void**)&oLifetimeSpawn,
                     "\x8B\x44\x24\x04\x8B\x90\xC4\x00\x00\x00", 10, "debris lifetime spawn");
    ok &= ub::HookFn(0x1095460, (void*)HookPreUpdate, (void**)&oPreUpdate,
                     "\x83\xEC\x10\x83\x3D\xD8\x7F\x02\x02\x01", 10, "debris curve remap");
    ok &= ub::HookFn(0x10955F0, (void*)HookUpdateOrbit, (void**)&oUpdateOrbit,
                     "\x55\x8B\xEC\x83\xE4\xF0\x6A\xFF", 8, "debris fade apply");
    ok &= ub::HookFn(0xE86F20, (void*)HookParSysCtor, (void**)&oParSysCtor,
                     "\x55\x8B\xEC\x83\xE4\xC0", 6, "debris PhysX buffer cap");
    ok &= ub::HookFn(0x11C6360, (void*)HookReload, (void**)&oReload, "\x55\x8B\xEC\x83\xE4\xF8", 6, "pieces go with a restart");
    ok &= ub::HookFn(0xBB8420, (void*)HookSpawnPartMulti, (void**)&oSpawnPartMulti,
                     "\x55\x8B\xEC\x83\xE4\xF0", 6, "debris fractured parts");

    g_wakeLog = ub::CfgBool("Harness", "DebrisWakeLog", false); g_reach = ub::CfgFloat("Harness", "DebrisWakeReach", g_reach);
    g_wakes = ok && g_layDown && ub::CfgBool("Physics", "DebrisWakes", true)
        && ub::PatchCall(0xAC1757, 0xF8F990, (void*)SubmitWakes, "debris wakes before simulation");
    if (g_wakes) {
        const bool loose = ub::PatchCall(0xEA3E71, 0xEA3980, (void*)SyncLoose, "debris near loose bodies");
        const bool wind = ub::CfgBool("Physics", "DebrisWind", true)
            && ub::HookFn(0xF8EEC0, (void*)FluidForce, &oFluidForce, "\x53\x56\x57\x8B\xF9\x8B\x5F\x18", 8, "debris in wind");
        ub::Log("debris: moving pawns%s%s wake lying pieces, up to %d per step and %d active", loose ? " and rigid bodies" : "", wind ? " and wind" : "", wake::kBatch, wake::kActive);
    }
    ub::Log("debris: lifetime=%.2fx fade=%.2fs max=%d (%s)",
            g_lifetimeFactor, g_fadeSeconds, g_debrisMax, ok ? "ok" : "partial");
    if (ok) {
        ub::Offer("DebrisPieces", (void*)ub::DebrisPieces);
        ub::Offer("FlyingPieces", (void*)FlyingPieces);
    }
    return ok;
}

} // namespace
static void Ready() {
    g_tdPawn = ub::FindObject("Class", "TdGame.TdPawn");
    ub::RegisterMenuSetting("Physics", "DebrisLies", [](const char* v) { g_lieSeconds = std::max(0.0f, (float)atof(v)); });
    ub::RegisterMenuSetting("Physics", "DebrisMax", [](const char* v) { g_debrisMax = std::max(0, atoi(v)); });
}
UB_MODULE(debris, "Debris", Early, Ready, PreTick, PostTick);

// Game thread only. Resting simulated pieces are already in the set count.
namespace ub {
int DebrisPieces() {
    if (!debris_module.on) return -1;
    int n = g_fracCount;
    for (int i = 0; i < g_setTop; ++i) {
        const auto& st = g_sets[i];
        if (st.set && st.isDebris) n += At<int>(st.set, 0x10) + (int)st.laid.size();
    }
    return n;
}
}
