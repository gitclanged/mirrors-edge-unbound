// src/phys/quick_shapes.cpp with the game's own PhysXExtensions.dll: other threads never get memory of the pool for quickly loaded shapes.
#define UB_QUICK_LOAD_TEST
#include "../src/phys/quick_shapes.cpp"
#include "game_file.h"
#include <cstdio>
#include <cstdlib>
#include <thread>

static int fails;
static void Check(const char* what, bool ok) { if (!ok) { ++fails; printf("FAIL %s\n", what); } }

// The game's memory manager: counts, and knows its own blocks.
static std::atomic<int> asked[6];
static void* __fastcall Named(void*, void*, int n, const char*, int, const char*, int) { ++asked[0]; return malloc(n); }
static void* __fastcall Filed(void*, void*, int n, const char*, int) { ++asked[1]; return malloc(n); }
static void* __fastcall Typed(void*, void*, int n, int) { ++asked[2]; return malloc(n); }
static void* __fastcall Plain(void*, void*, int n) { ++asked[3]; return malloc(n); }
static void* __fastcall Again(void*, void*, void* p, int n) { ++asked[4]; return realloc(p, n); }
static void* __fastcall Away(void*, void*, void* p) { ++asked[5]; free(p); return nullptr; }
static void* managerTable[] = { (void*)Named, (void*)Filed, (void*)Typed, (void*)Plain, (void*)Again, (void*)Away };
static void* manager[] = { managerTable };

// PhysX itself, only for the way to its error report.
static int reports;
static void __fastcall Report(void*, void*, int, const char*, const char*, int) { ++reports; }
static void* reportTable[] = { (void*)Report }; static void* report[] = { reportTable };
static void* __fastcall GetReport(void*, void*) { return report; }
static void* foundationTable[] = { nullptr, nullptr, (void*)GetReport }; static void* foundation[] = { foundationTable };
static void* __fastcall GetFoundation(void*, void*) { return foundation; }
static void* physxTable[0x22]; static void* physx[] = { physxTable };

template <class... A> void* Call(void* pool, int slot, A... a) { return ((void*(__fastcall*)(void*, void*, A...))At<void**>(pool, 0)[slot])(pool, nullptr, a...); }

int main() {
    const auto game = test_files::InstalledGame();
    const auto library = game.empty() ? nullptr : (char*)LoadLibraryExW((game.parent_path() / L"PhysXExtensions.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!library) { puts("skipped, no game file"); return 77; }
    physxTable[0x84 / 4] = (void*)GetFoundation;
    alignas(16) static char memory[256], object[0x50];
    auto Pool = [&](int room) {                              // the state in the middle of preparing a shape
        memset(object, 0, sizeof object);
        void* pool = object + 4;
        At<void*>(pool, 0) = library + 0x1B6C4; At<void*>(pool, 4) = manager; At<void*>(pool, 8) = physx; At<int>(pool, 0x10) = 16;
        At<char>(pool, 0x19) = 1;
        At<char*>(pool, 0x38) = At<char*>(pool, 0x3C) = memory; At<char*>(pool, 0x40) = memory + room;
        At<HANDLE>(pool, 0x44) = GetCurrentThread(); At<HANDLE>(pool, 0x48) = GetCurrentProcess();
        return pool;
    };
    auto Inside = [&](void* p) { return p >= memory && p < memory + sizeof memory; };
    void *shrunk = nullptr, *made = nullptr;
    auto Cloth = [&](void* pool) {                           // what the crashed thread did
        void* block = malloc(80 * 48); memset(block, 7, 80 * 48);
        std::thread([&] { shrunk = Call(pool, 4, block, 40 * 48); made = Call(pool, 3, 64); }).join();
    };

    Cloth(Pool(64));
    Check("original: nothing for the shrunk block", !shrunk && reports == 1);
    Check("original: memory that is given away again", Inside(made));

    Check("known library", Guard(library, GetCurrentThreadId()));
    Check("only once", !Guard(library, GetCurrentThreadId()));
    for (auto& a : asked) a = 0;
    void* pool = Pool(64);
    Cloth(pool);
    Check("the block is shrunk", shrunk && !Inside(shrunk) && asked[4] == 1 && reports == 1);
    for (int i = 0; shrunk && i < 40 * 48; ++i) if (((char*)shrunk)[i] != 7) { Check("its contents stay", false); break; }
    Check("own memory", made && !Inside(made) && asked[3] == 1);
    Check("the pool is untouched", At<char*>(pool, 0x3C) == memory);
    std::thread([&] {
        void* p[] = { Call(pool, 0, 32, "a", 1, "b", 5), Call(pool, 1, 32, "a", 1), Call(pool, 2, 32, 5), made, shrunk };
        for (void* x : p) { Check("not in the pool", x && !Inside(x)); Call(pool, 5, x); }
    }).join();
    Check("each kind once, all freed", asked[0] == 1 && asked[1] == 1 && asked[2] == 1 && asked[5] == 5);
    void* mine = Call(pool, 3, 32);
    Check("the game thread still uses the pool", Inside(mine) && asked[3] == 1 && At<char*>(pool, 0x3C) == memory + 32);
    Call(pool, 5, mine);
    Check("and frees nothing in it", asked[5] == 5);

    // Both at once: shapes are prepared, cloth asks. Nobody may ever see the other's memory.
    std::atomic<bool> stop{}; std::atomic<int> bad{}, done{};
    std::thread cloth[3];
    for (auto& t : cloth) t = std::thread([&] {
        while (!stop) {
            auto p = (char*)Call(pool, 3, 48); if (!p || Inside(p)) { ++bad; break; }
            memset(p, 3, 48); p = (char*)Call(pool, 4, (void*)p, 24); if (!p || Inside(p) || p[23] != 3) { ++bad; break; }
            Call(pool, 5, (void*)p); ++done;
        }
    });
    for (int i = 0; i < 200000 || done < 1000; ++i) {
        At<char>(pool, 0x19) = 1; At<char*>(pool, 0x3C) = memory;
        void* p = Call(pool, 3, 48); if (!Inside(p)) { ++bad; break; }
        At<char>(pool, 0x19) = 0;
    }
    stop = true; for (auto& t : cloth) t.join();
    Check("both at once", !bad);
    printf("%s, %d rounds beside 200000 shapes\n", fails ? "FAILED" : "ok", (int)done);
    return fails != 0;
}
