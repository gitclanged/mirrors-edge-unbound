// Lose storage in the middle of recording or splitting a physics stage.
#include "../src/phys/cores.cpp"
#include "fail_alloc.h"
#include <cstdio>
static unsigned seen[3];
static Record records[] = {{1,0,300,0},{2,0,300,0},{3,0,300,0}};
static void __fastcall Packet(void*, void*, void*, void* b, void* e, void*, void*, void*, void* local,
                              void*, void*, void*, void*, void*, void*) {
    for (auto r = (Record*)b; r != e; ++r) if (r->shape == *(unsigned*)local) seen[r->shape - 1] += r->count;
}
static int __fastcall Original(void*, void*, void*, void*, void*, void*, void*, void*, void*, void*, void*,
                               void*, void*, void*, void*, void*) {
    for (auto& r : records) {
        unsigned scratch[2]{r.shape};
        Collect(nullptr,nullptr,nullptr,&r,&r+1,nullptr,nullptr,nullptr,scratch,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr);
    }
    return 17;
}
int main() {
    int failed = 0;
    packet = Packet; oStage = Original;
    // No real helpers. Each refusal happens before work can be published.
    g_pool.threads = 1;
    for (int i = 0; i < 6; ++i) {
        decltype(g_calls)().swap(g_calls); decltype(g_pieces)().swap(g_pieces); decltype(g_records)().swap(g_records);
        memset(seen, 0, sizeof seen);
        g_cost = 20; t_collect = false; g_inUse.clear();
        fault::after = i;
        int result = 0;
        try { result = Stage(nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,
                             nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr); } catch (...) {}
        fault::after = -1;
        if (result != 17 || t_collect || g_inUse.test() || seen[0] != 300 || seen[1] != 300 || seen[2] != 300) {
            ++failed; printf("packet failure %d returned %d, processed %u %u %u\n", i, result, seen[0], seen[1], seen[2]);
        }
    }
    printf("packet failures %d\n", failed);
    return failed != 0;
}
