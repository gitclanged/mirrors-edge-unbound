// The harness must work when Input didn't install either detour.
#include "../src/core/viewport.cpp"
#include "../src/harness/events.cpp"
#include <cassert>

using namespace ub::viewport;
static int calls, keys, axes;
static InputKey_t keyHook;
static InputAxis_t axisHook;
static int __fastcall GameKey(void*, void*, void*, int, FName key, int ev, float, int) {
    assert(key.index == 11 && key.number == 0 && ev == 0);
    return ++keys;
}
static int __fastcall GameAxis(void*, void*, void*, int, FName key, float d, float dt, int) {
    assert(key.index == 22 && key.number == 0 && d == 9 && dt == .25f);
    return ++axes;
}
bool ub::HookFn(uintptr_t at, void* hook, void** orig, const char*, size_t size, const char*) {
    ++calls;
    if (at == 0xB38A30 && size == 7) { keyHook = (InputKey_t)hook; *orig = (void*)GameKey; }
    else { assert(at == 0xB38BF0 && size == 8); axisHook = (InputAxis_t)hook; *orig = (void*)GameAxis; }
    return true;
}
int main() {
    assert(!ub::Shared().originalKey && !ub::Shared().originalAxis && ub::BlockRealInput());
    assert(ub::BlockRealInput() && calls == 2);
    auto real = [] {
        keyHook(nullptr, nullptr, nullptr, 0, {11,0}, 0, 1, 0);
        axisHook(nullptr, nullptr, nullptr, 0, {22,0}, 9, .25f, 0);
    };
    real();
    assert(!keys && !axes);
    ub::SendKey(nullptr, nullptr, 11, true);
    ub::SendAxis(nullptr, nullptr, 22, 9, .25f);
    assert(keys == 1 && axes == 1);
    ub::Shared().blockInput = false;
    real();
    assert(keys == 2 && axes == 2);
}
