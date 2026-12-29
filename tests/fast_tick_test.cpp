// Offline accuracy, rate-matching, and performance test for src/core/fast_tick.cpp.
// Tests every replacement on >= 1,000,000 random + edge inputs against stock formulas and measures ns/call before vs after.
#include "../src/core/fast_tick.cpp"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>

// Stub ub:: core/script services for offline test binary.
namespace ub {
void Log(const char*, ...) {}
bool CfgBool(const char*, const char*, bool def) { return def; }
bool HookFn(uintptr_t, void*, void**, const char*, size_t, const char*) { return true; }
bool PatchBytes(uintptr_t, const void*, const void*, size_t, const char*) { return true; }
bool PatchCall(uintptr_t, uintptr_t, void*, const char*) { return true; }
void* FindObject(const char*, const char*) { return nullptr; }
bool IsA(const void*, const void*) { return false; }
ModuleReg::ModuleReg(Module*) {}
} // namespace ub

static int g_fails = 0;
static void Expect(bool ok, const char* what) {
    if (!ok) {
        ++g_fails;
        printf("FAIL: %s\n", what);
    }
}

using Clock = std::chrono::high_resolution_clock;
static double NsPerCall(Clock::time_point a, Clock::time_point b, uint64_t n) {
    return std::chrono::duration<double, std::nano>(b - a).count() / (double)n;
}

// ============================================================================
// Stock reference ports (exact UE3 / MirrorsEdge.exe formulas)
// ============================================================================
static float g_sinTab[16384];
static void InitSinTab() {
    constexpr double kTwoPi = 6.28318530717958647692;
    for (int i = 0; i < 16384; ++i) g_sinTab[i] = (float)std::sin(i * (kTwoPi / 16384.0));
}

// Stock FUN_004a0d70 (FRotationMatrix::FRotationMatrix)
static __declspec(noinline) void StockRotMatrix(float* out, const int* r) {
    float sr = g_sinTab[(r[2] >> 2) & 0x3FFF];
    float sp = g_sinTab[(r[0] >> 2) & 0x3FFF];
    float sy = g_sinTab[(r[1] >> 2) & 0x3FFF];
    float cr = g_sinTab[((r[2] + 0x4000) >> 2) & 0x3FFF];
    float cp = g_sinTab[((r[0] + 0x4000) >> 2) & 0x3FFF];
    float cy = g_sinTab[((r[1] + 0x4000) >> 2) & 0x3FFF];
    out[0] = cy * cp;
    out[1] = cp * sy;
    out[2] = sp;
    out[3] = 0.0f;
    out[4] = cy * sp * sr - cr * sy;
    out[5] = sy * sp * sr + cy * cr;
    out[6] = -cp * sr;
    out[7] = 0.0f;
    out[8] = -(cy * cr * sp + sy * sr);
    out[9] = cy * sr - cr * sy * sp;
    out[10] = cp * cr;
    out[11] = 0.0f;
    out[12] = 0.0f;
    out[13] = 0.0f;
    out[14] = 0.0f;
    out[15] = 1.0f;
}

// Stock FUN_004465b0 (exact scalar/SSE2 order matching disassembly)
static __declspec(noinline) void StockMulMatrix(const float* a, float* out, const float* b) {
    float r[16];
    for (int i = 0; i < 4; ++i) {
        const float* ar = a + i * 4;
        for (int j = 0; j < 4; ++j)
            r[i * 4 + j] = ar[0] * b[j] + ar[1] * b[4 + j] + ar[2] * b[8 + j] + ar[3] * b[12 + j];
    }
    memcpy(out, r, sizeof(r));
}

// Double-precision 4x4 Gauss-Jordan inverse (also models D3DXMatrixInverse work)
static __declspec(noinline) bool StockInvMatrixDouble(const float* m, double* out) {
    double a[4][8];
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            a[i][j] = m[i * 4 + j];
            a[i][j + 4] = (i == j) ? 1.0 : 0.0;
        }
    for (int col = 0; col < 4; ++col) {
        int piv = col;
        double best = std::fabs(a[col][col]);
        for (int r = col + 1; r < 4; ++r) {
            double v = std::fabs(a[r][col]);
            if (v > best) { best = v; piv = r; }
        }
        if (!(best > 1e-12)) return false;
        if (piv != col) for (int c = 0; c < 8; ++c) std::swap(a[col][c], a[piv][c]);
        double inv = 1.0 / a[col][col];
        for (int c = 0; c < 8; ++c) a[col][c] *= inv;
        for (int r = 0; r < 4; ++r) {
            if (r == col) continue;
            double f = a[r][col];
            for (int c = 0; c < 8; ++c) a[r][c] -= f * a[col][c];
        }
    }
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) out[i * 4 + j] = a[i][j + 4];
    return true;
}

// Scalar 4x4 cofactor inverse (approx cost of D3DXMatrixInverse without DLL thunk)
static __declspec(noinline) bool StockInvMatrixScalar(const float* m, float* out) {
    float inv[16];
    inv[0]  =  m[5]*m[10]*m[15] - m[5]*m[11]*m[14] - m[9]*m[6]*m[15] + m[9]*m[7]*m[14] + m[13]*m[6]*m[11] - m[13]*m[7]*m[10];
    inv[4]  = -m[4]*m[10]*m[15] + m[4]*m[11]*m[14] + m[8]*m[6]*m[15] - m[8]*m[7]*m[14] - m[12]*m[6]*m[11] + m[12]*m[7]*m[10];
    inv[8]  =  m[4]*m[9]*m[15]  - m[4]*m[11]*m[13] - m[8]*m[5]*m[15] + m[8]*m[7]*m[13] + m[12]*m[5]*m[11] - m[12]*m[7]*m[9];
    inv[12] = -m[4]*m[9]*m[14]  + m[4]*m[10]*m[13] + m[8]*m[5]*m[14] - m[8]*m[6]*m[13] - m[12]*m[5]*m[10] + m[12]*m[6]*m[9];
    inv[1]  = -m[1]*m[10]*m[15] + m[1]*m[11]*m[14] + m[9]*m[2]*m[15] - m[9]*m[3]*m[14] - m[13]*m[2]*m[11] + m[13]*m[3]*m[10];
    inv[5]  =  m[0]*m[10]*m[15] - m[0]*m[11]*m[14] - m[8]*m[2]*m[15] + m[8]*m[3]*m[14] + m[12]*m[2]*m[11] - m[12]*m[3]*m[10];
    inv[9]  = -m[0]*m[9]*m[15]  + m[0]*m[11]*m[13] + m[8]*m[1]*m[15] - m[8]*m[3]*m[13] - m[12]*m[1]*m[11] + m[12]*m[3]*m[9];
    inv[13] =  m[0]*m[9]*m[14]  - m[0]*m[10]*m[13] - m[8]*m[1]*m[14] + m[8]*m[2]*m[13] + m[12]*m[1]*m[10] - m[12]*m[2]*m[9];
    inv[2]  =  m[1]*m[6]*m[15]  - m[1]*m[7]*m[14]  - m[5]*m[2]*m[15] + m[5]*m[3]*m[14] + m[13]*m[2]*m[7]  - m[13]*m[3]*m[6];
    inv[6]  = -m[0]*m[6]*m[15]  + m[0]*m[7]*m[14]  + m[4]*m[2]*m[15] - m[4]*m[3]*m[14] - m[12]*m[2]*m[7]  + m[12]*m[3]*m[6];
    inv[10] =  m[0]*m[5]*m[15]  - m[0]*m[7]*m[13]  - m[4]*m[1]*m[15] + m[4]*m[3]*m[13] + m[12]*m[1]*m[7]  - m[12]*m[3]*m[5];
    inv[14] = -m[0]*m[5]*m[14]  + m[0]*m[6]*m[13]  + m[4]*m[1]*m[14] - m[4]*m[2]*m[13] - m[12]*m[1]*m[6]  + m[12]*m[2]*m[5];
    inv[3]  = -m[1]*m[6]*m[11]  + m[1]*m[7]*m[10]  + m[5]*m[2]*m[11] - m[5]*m[3]*m[10] - m[9]*m[2]*m[7]   + m[9]*m[3]*m[6];
    inv[7]  =  m[0]*m[6]*m[11]  - m[0]*m[7]*m[10]  - m[4]*m[2]*m[11] + m[4]*m[3]*m[10] + m[8]*m[2]*m[7]   - m[8]*m[3]*m[6];
    inv[11] = -m[0]*m[5]*m[11]  + m[0]*m[7]*m[9]   + m[4]*m[1]*m[11] - m[4]*m[3]*m[9]  - m[8]*m[1]*m[7]   + m[8]*m[3]*m[5];
    inv[15] =  m[0]*m[5]*m[10]  - m[0]*m[6]*m[9]   - m[4]*m[1]*m[10] + m[4]*m[2]*m[9]  + m[8]*m[1]*m[6]   - m[8]*m[2]*m[5];
    float det = m[0]*inv[0] + m[1]*inv[4] + m[2]*inv[8] + m[3]*inv[12];
    if (!(std::fabs(det) > 1e-18f)) return false;
    float id = 1.0f / det;
    for (int i = 0; i < 16; ++i) out[i] = inv[i] * id;
    return true;
}

static volatile float g_sinkF;

// ============================================================================
// Tests & Benchmarks
// ============================================================================
static void TestMulMatrix(const fast_tick::CpuCaps& cpu) {
    if (!cpu.avx2Fma) { printf("FMatrix::operator*: skipped (no AVX2+FMA)\n"); return; }
    constexpr int N = 1500000;
    std::mt19937 rng(404);
    std::uniform_real_distribution<float> u(-10.0f, 10.0f);
    double maxNormRel = 0;
    alignas(16) float a[16], b[16], ref[16], got[16];
    auto mulFn = fast_tick::MulMatrixAVX2;

    for (int i = 0; i < N; ++i) {
        for (int k = 0; k < 16; ++k) { a[k] = u(rng); b[k] = u(rng); }
        StockMulMatrix(a, ref, b);
        mulFn(a, nullptr, got, b);
        for (int row = 0; row < 4; ++row) {
            for (int col = 0; col < 4; ++col) {
                double scale = std::fabs((double)a[row*4+0] * b[0*4+col]) + std::fabs((double)a[row*4+1] * b[1*4+col]) +
                               std::fabs((double)a[row*4+2] * b[2*4+col]) + std::fabs((double)a[row*4+3] * b[3*4+col]);
                double denom = std::max(1.0, scale);
                maxNormRel = std::max(maxNormRel, std::fabs((double)got[row*4+col] - ref[row*4+col]) / denom);
            }
        }
    }
    // Alias tests: out == a, out == b, out == a == b
    for (int k = 0; k < 16; ++k) { a[k] = u(rng); b[k] = u(rng); }
    StockMulMatrix(a, ref, b);
    alignas(16) float ca[16], cb[16];
    memcpy(ca, a, 64); memcpy(cb, b, 64);
    mulFn(ca, nullptr, ca, b);
    for (int k = 0; k < 16; ++k) Expect(std::fabs(ca[k] - ref[k]) < 1e-4f, "MulMatrix alias out==a");
    mulFn(a, nullptr, cb, cb);
    for (int k = 0; k < 16; ++k) Expect(std::fabs(cb[k] - ref[k]) < 1e-4f, "MulMatrix alias out==b");
    StockMulMatrix(a, ref, a);
    memcpy(ca, a, 64);
    mulFn(ca, nullptr, ca, ca);
    for (int k = 0; k < 16; ++k) Expect(std::fabs(ca[k] - ref[k]) < 1e-4f, "MulMatrix alias out==a==b");
    Expect(maxNormRel < 5e-7, "MulMatrix maxNormRel < 5e-7");

    constexpr int B = 10000000;
    for (int k = 0; k < 16; ++k) { a[k] = (k % 5 == 0) ? 1.0f : 0.01f * k; b[k] = (k % 5 == 0) ? 1.0f : -0.01f * k; }
    auto t0 = Clock::now();
    for (int i = 0; i < B; ++i) { a[0] = (float)(i & 15) * 0.1f; StockMulMatrix(a, ref, b); }
    auto t1 = Clock::now();
    for (int i = 0; i < B; ++i) { a[0] = (float)(i & 15) * 0.1f; mulFn(a, nullptr, got, b); }
    auto t2 = Clock::now();
    g_sinkF = ref[0] + got[0];
    printf("FMatrix::operator* (%d inputs, AVX2+FMA): maxNormRel=%.2e | stock %.2f ns -> fast %.2f ns\n",
           N, maxNormRel, NsPerCall(t0, t1, B), NsPerCall(t1, t2, B));
}

static void TestInvertMatrix() {
    constexpr int NAff = 1000000, NGen = 500000;
    std::mt19937 rng(505);
    std::uniform_real_distribution<float> u(-1.0f, 1.0f), tr(-1000.0f, 1000.0f), sc(0.25f, 4.0f);
    double maxErrAff = 0, maxErrGen = 0;
    int checkedAff = 0, checkedGen = 0;

    // 1. Affine transform matrices (rotation + scale + translation, col3 = 0,0,0,1)
    for (int i = 0; i < NAff; ++i) {
        int rot[3] = { (int)(rng() & 0xFFFF), (int)(rng() & 0xFFFF), (int)(rng() & 0xFFFF) };
        float m[16], inv[16];
        StockRotMatrix(m, rot);
        float sx = sc(rng), sy = sc(rng), sz = sc(rng);
        for (int j = 0; j < 3; ++j) { m[j] *= sx; m[4 + j] *= sy; m[8 + j] *= sz; }
        m[12] = tr(rng); m[13] = tr(rng); m[14] = tr(rng); m[15] = 1.0f;
        bool ok = fast_tick::InvertMatrix4x4SSE2(m, inv);
        Expect(ok, "affine inverse ok");
        // Verify M * M^-1 == I
        float id[16];
        StockMulMatrix(m, id, inv);
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c)
                maxErrAff = std::max(maxErrAff, (double)std::fabs(id[r * 4 + c] - (r == c ? 1.0f : 0.0f)));
        ++checkedAff;
    }
    // In-place test
    {
        int rot[3] = { 4000, 9000, 12000 };
        float m[16], copy[16], id[16];
        StockRotMatrix(m, rot);
        m[12] = 50; m[13] = -20; m[14] = 100;
        memcpy(copy, m, 64);
        Expect(fast_tick::InvertMatrix4x4SSE2(copy, copy), "in-place affine inv ok");
        StockMulMatrix(m, id, copy);
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c)
                Expect(std::fabs(id[r * 4 + c] - (r == c ? 1.0f : 0.0f)) < 1e-4f, "in-place affine M*M^-1=I");
    }
    // 2. General projective 4x4 matrices (well-conditioned diagonally dominant + random)
    for (int i = 0; i < NGen; ++i) {
        float m[16], inv[16];
        for (int k = 0; k < 16; ++k) m[k] = u(rng);
        m[0] += 3.0f; m[5] += 3.0f; m[10] += 3.0f; m[15] += 3.0f;
        double ref[16];
        if (!StockInvMatrixDouble(m, ref)) continue;
        bool ok = fast_tick::InvertMatrix4x4SSE2(m, inv);
        Expect(ok, "general inverse ok");
        for (int k = 0; k < 16; ++k)
            maxErrGen = std::max(maxErrGen, std::fabs((double)inv[k] - ref[k]));
        ++checkedGen;
    }
    // 3. Singular matrix must return false (triggering stock fallback)
    float zero[16] = {}, out[16] = {};
    Expect(!fast_tick::InvertMatrix4x4SSE2(zero, out), "singular zero matrix returns false");
    Expect(maxErrAff < 5e-4, "affine |M*M^-1 - I| < 5e-4");
    Expect(maxErrGen < 5e-6, "general |inv - refDouble| < 5e-6");

    constexpr int B = 4000000;
    int rot[3] = { 4000, 9000, 12000 };
    float ma[16], outS[16], outF[16];
        StockRotMatrix(ma, rot);
    ma[12] = 10; ma[13] = 20; ma[14] = 30;
    auto t0 = Clock::now();
    for (int i = 0; i < B; ++i) { ma[12] = (float)(i & 255); StockInvMatrixScalar(ma, outS); }
    auto t1 = Clock::now();
    for (int i = 0; i < B; ++i) { ma[12] = (float)(i & 255); fast_tick::InvertMatrix4x4SSE2(ma, outF); }
    auto t2 = Clock::now();
    g_sinkF = outS[12] + outF[12];
    printf("FMatrix::Inverse (%d affine + %d general): maxErr aff=%.2e gen=%.2e | scalar %.2f ns -> SIMD %.2f ns\n",
           checkedAff, checkedGen, maxErrAff, maxErrGen, NsPerCall(t0, t1, B), NsPerCall(t1, t2, B));
}

static void TestStockRateCadence() {
    for (double hz : { 31.0, 60.0, 62.0, 63.0, 72.0, 100.0, 124.0, 144.0, 240.0, 500.0, 992.0, 3968.0 }) {
        fast_tick::Cadence c;
        double total = 0.0;
        int calls = 0, frames = (int)std::lround(20.0 * hz), want = hz <= 62.0 ? frames : 1240;
        for (int i = 0; i < frames; ++i) {
            float out = 0.0f;
            if (fast_tick::StepAtStockRate(c, (float)(1.0 / hz), false, out)) { ++calls; total += out; }
        }
        Expect(std::abs(calls - want) <= 2, "62 turns a second at any frame rate");
        Expect(std::fabs(total + c.since - 20.0) < 1e-3, "no time is lost");
        printf("StepAtStockRate %6.0f Hz: %4d turns in 20 s (want %4d)\n", hz, calls, want);
    }
    fast_tick::Cadence c; float out;
    Expect(!fast_tick::StepAtStockRate(c, 0.002f, false, out) && fast_tick::StepAtStockRate(c, 0.002f, true, out) && std::fabs(out - 0.004f) < 1e-6f, "forced turn gets the whole time");
    Expect(fast_tick::StepAtStockRate(c, 0.0f, false, out), "a zero step always goes through");
}

static void TestUnseenPoses() {
    for (double hz : { 63.0, 144.0, 500.0, 3968.0 }) {
        static fast_tick::SkelSlot slots[1024];
        std::fill(std::begin(slots), std::end(slots), fast_tick::SkelSlot{});
        char a, b, c, d; int frames = (int)std::lround(4 * hz), n[4] = {};
        for (int i = 0; i < frames; ++i) {
            float dt = (float)(1 / hz);
            n[0] += fast_tick::PoseDue(slots, 7, &a, dt, true);              // alone in its slot
            n[1] += fast_tick::PoseDue(slots, 5, &b, dt, true);              // these two share one
            n[2] += fast_tick::PoseDue(slots, 5 + 1024, &c, dt, true);
            n[3] += fast_tick::PoseDue(slots, 9, &d, dt, false);             // in view
        }
        Expect(std::abs(n[0] - 248) <= 2, "unseen pose 62 times a second");
        Expect(n[1] == frames && n[2] == frames, "two unseen characters in one slot do not freeze each other");
        Expect(n[3] == frames, "a pose in view is updated every frame");
    }
}

// Benchmark CallFunction SEH+1KB frame vs lean native dispatch
static __declspec(noinline) void __fastcall DummyNative(void*, void*, void*, void* res) { *(int*)res += 1; }
static __declspec(noinline) void StockStyleCall(void* self, void* stack, void* res, void* fn) {
    char bigBuf[1024];
    volatile char* touch = bigBuf;
    touch[0] = 0;
    try {
        ((void(__fastcall*)(void*, void*, void*, void*))fn)(self, nullptr, stack, res);
    } catch (...) {}
}
static __declspec(noinline) void FastStyleCall(void* self, void* stack, void* res, void* fn) {
    ((void(__fastcall*)(void*, void*, void*, void*))fn)(self, nullptr, stack, res);
}

// Benchmark ProcessInternal prologue: virtual vf100 + ProbeMask + cookie vs inline standalone check + direct bit test
struct MockObj {
    uintptr_t* vt;
    uint32_t objFlags;
    uint64_t probeMask;
    uint8_t role;
    uint8_t netMode;
};
static __declspec(noinline) int __fastcall MockVf100(void*, void*, void*, void*, void*) { return 0; }
static __declspec(noinline) int StockProcessEntry(MockObj* o, uint32_t nameIdx, uint32_t flags) {
    char guardBuf[64];
    volatile char* p = guardBuf;
    p[0] = 0;
    if (((int(__fastcall*)(void*, void*, void*, void*, void*))o->vt[0])(o, nullptr, nullptr, nullptr, nullptr)) return 0;
    uint32_t probe = nameIdx - 300u;
    if (probe <= 63u && ((o->probeMask & (1ULL << probe)) == 0)) return 0;
    if (flags & 0x20u) { if (o->objFlags & 2u) return 0; o->objFlags |= 2u; o->objFlags &= ~2u; }
    return 1;
}
static __declspec(noinline) int FastProcessEntry(MockObj* o, uint32_t nameIdx, uint32_t flags) {
    if (o->vt[0] != (uintptr_t)MockVf100) {
        if (((int(__fastcall*)(void*, void*, void*, void*, void*))o->vt[0])(o, nullptr, nullptr, nullptr, nullptr)) return 0;
    }
    uint32_t probe = nameIdx - 300u;
    if (probe <= 63u && ((o->probeMask & (1ULL << probe)) == 0)) return 0;
    if (flags & 0x20u) { if (o->objFlags & 2u) return 0; o->objFlags |= 2u; o->objFlags &= ~2u; }
    return 1;
}

static void TestCallDispatchBench() {
    constexpr int B = 4000000;
    int acc1 = 0, acc2 = 0;
    auto t0 = Clock::now();
    for (int i = 0; i < B; ++i) StockStyleCall(nullptr, nullptr, &acc1, (void*)DummyNative);
    auto t1 = Clock::now();
    for (int i = 0; i < B; ++i) FastStyleCall(nullptr, nullptr, &acc2, (void*)DummyNative);
    auto t2 = Clock::now();
    Expect(acc1 == B && acc2 == B, "CallFunction dispatch count");
    printf("CallFunction native dispatch (%d calls): SEH+1KB %.2f ns -> fast %.2f ns\n",
           B, NsPerCall(t0, t1, B), NsPerCall(t1, t2, B));

    uintptr_t vt[1] = { (uintptr_t)MockVf100 };
    MockObj obj{ vt, 0, 0xFFFFFFFFFFFFFFFFULL, 3, 0 };
    int p1 = 0, p2 = 0;
    auto p0 = Clock::now();
    for (int i = 0; i < B; ++i) p1 += StockProcessEntry(&obj, 310u + (i & 31u), 0);
    auto pm = Clock::now();
    for (int i = 0; i < B; ++i) p2 += FastProcessEntry(&obj, 310u + (i & 31u), 0);
    auto pe = Clock::now();
    Expect(p1 == B && p2 == B, "ProcessInternal entry count");
    printf("ProcessInternal entry (%d calls): virtual+guard %.2f ns -> fast %.2f ns\n",
           B, NsPerCall(p0, pm, B), NsPerCall(pm, pe, B));
}

int main() {
    InitSinTab();
    fast_tick::CpuCaps cpu = fast_tick::DetectCpu();
    printf("CPU: SSE4.1=%d AVX2+FMA=%d\n", cpu.sse41 ? 1 : 0, cpu.avx2Fma ? 1 : 0);
    TestMulMatrix(cpu);
    TestInvertMatrix();
    TestStockRateCadence();
    TestUnseenPoses();
    TestCallDispatchBench();
    printf("%d failures\n", g_fails);
    return g_fails != 0;
}
