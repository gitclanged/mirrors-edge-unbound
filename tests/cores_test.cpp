// src/phys/cores.cpp: cutting packets into pieces loses no test and keeps the order per particle; every piece runs exactly once on the pool.
#define UB_CORES_TEST
#include "../src/core/core.h"
static bool refuseWake;
#define ReleaseSemaphore(...) (!refuseWake && ReleaseSemaphore(__VA_ARGS__))
#include "../src/phys/cores.cpp"
#undef ReleaseSemaphore
#include <cstdio>
#include <map>
#include <random>
using namespace cores;
static int fails; static void Check(const char* what, bool ok) { if (!ok) { ++fails; printf("FAIL %s\n", what); } }

static int calls, failAt;
bool ub::PatchCall(uintptr_t site, uintptr_t target, void* to, const char*) {
    ++calls;
    if (calls == 1) Check("packet first", site == 1 && target == 2 && to == (void*)3);
    else if (calls == 2) Check("stage second", site == 4 && target == 5 && to == (void*)6);
    else Check("restore only our packet hook", site == 1 && target == 3 && to == (void*)2);
    return calls != failAt;
}

static std::atomic<unsigned> g_seen[65536]; static std::atomic<int> g_bad;
static void __fastcall Fake(void* self, void*, void* a1, void* b, void* e, void*, void*, void*, void* local, void*, void*, void*, void*, void*, void* a13) {
    if (self != (void*)7 || a1 != (void*)1 || a13 != (void*)13 || *(unsigned*)local != 77) ++g_bad;
    unsigned short cw; __asm fnstcw cw
    if ((cw & 0x300) != 0x000 || (_mm_getcsr() & _MM_ROUND_MASK) != _MM_ROUND_TOWARD_ZERO) ++g_bad;                             // the caller's arithmetic everywhere
    for (Record* r = (Record*)b; r < (Record*)e; ++r) for (unsigned i = 0; i < r->count; ++i) g_seen[r->first + i] = g_seen[r->first + i] * 31 + r->shape;
    volatile double x = 1; for (int i = 0; i < 2000; ++i) x = x * 1.0001;
}
int main() {
    for (failAt = 0; failAt <= 2; ++failAt) {
        calls = 0;
        Check("both hooks or neither", HookBoth(1, 2, (void*)3, 4, 5, (void*)6) == !failAt);
        Check("stop or restore after a failed patch", calls == (failAt == 1 ? 1 : failAt == 2 ? 3 : 2));
    }
    for (int n=0; n<=32; ++n) {
        int old = std::clamp(n-2, 1, 12);
        Check("original budget", Budget(n,0,false)==old);
        Check("automatic budget", Budget(n,0,true)==(n<=6 ? old : std::clamp(n-4,4,12)));
        for (int value : {1, 2, 6, 12, 32, 33})
            Check("explicit choice", Budget(n,value,true)==std::min(value,32) && Budget(n,value,false)==std::min(value,32));
    }
    Check("eight cores", Budget(8,0,true)==4 && Budget(8,0,false)==6);
    std::mt19937 rnd(3); long long tests = 0;
    for (int round = 0; round < 20000; ++round) {
        std::vector<Record> list(rnd() % 12);
        for (Record& r : list) { r.shape = rnd(); r.other = (uint16_t)rnd(); r.count = (uint16_t)(rnd() % 5 ? rnd() % 60 : 0); r.first = (uint16_t)(rnd() % 400); }
        const Record *b = list.data(), *e = b + list.size(); const Span s = Measure(b, e); const unsigned n = Pieces(s, 1 + rnd() % 80);
        std::map<unsigned, std::vector<unsigned>> want, got; std::vector<Record> out(list.size() + 1);
        for (const Record& r : list) for (unsigned i = 0; i < r.count; ++i) want[r.first + i].push_back(r.shape);
        unsigned units = 0;
        for (unsigned i = 0; i < n && s.units; ++i) {
            Record* end = Cut(b, e, s.lo + (s.hi - s.lo) * i / n, s.lo + (s.hi - s.lo) * (i + 1) / n, out.data()); units += Measure(out.data(), end).units;
            for (Record* r = out.data(); r < end; ++r) for (unsigned k = 0; k < r->count; ++k) got[r->first + k].push_back(r->shape);
        }
        if (want != got || units != s.units) { Check("same tests, same order", false); break; }
        tests += units;
    }
    printf("20000 packets, %lld tests: cut and complete\n", tests);

    Check("small steps wake nobody", Helpers(1400, 5) == 0); Check("as many as needed", Helpers(3100, 5) == 2); Check("a burst gets all", Helpers(90000, 5) == 5);
    packet = Fake; Pool pool; Check("threads", pool.Start(7)); const unsigned old = _mm_getcsr(); unsigned short was, cw; __asm fnstcw was
    _mm_setcsr((old & ~_MM_ROUND_MASK) | _MM_ROUND_TOWARD_ZERO); cw = was & ~0x300; __asm fldcw cw
    for (int round = 0; round < 3000; ++round) {
        for (auto& x : g_seen) if (x) x = 0;
        std::vector<Record> list(1 + rnd() % 300); std::vector<Call> work;
        for (size_t i = 0; i < list.size(); ++i) { list[i] = { (uint32_t)i + 1, 0, 3, (uint16_t)(i * 3) }; Call c{ (void*)7 }; c.a[0] = (void*)1; c.a[12] = (void*)13; c.a[1] = &list[i]; c.a[2] = &list[i] + 1; c.local[0] = 77; work.push_back(c); }
        refuseWake = round == 0;
        if (refuseWake) Check("several pieces", work.size() > 1);
        pool.Do(work, refuseWake ? 1 : rnd() % 8); bool ok = true;
        if (refuseWake) Check("no missing helper", pool.busy == 0);
        for (size_t i = 0; i < list.size() * 3; ++i) ok &= g_seen[i] == i / 3 + 1;
        ok &= !g_seen[list.size() * 3]; if (!ok) { Check("every piece once", false); break; }
    }
    _mm_setcsr(old); __asm fldcw was
    Check("arguments and arithmetic mode", !g_bad);
    printf("cores: %d failures\n", fails); fflush(stdout); ExitProcess(fails != 0);
}
