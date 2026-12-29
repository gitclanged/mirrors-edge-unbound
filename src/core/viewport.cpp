#include "core.h"

namespace ub::viewport {
bool Install(InputKey_t key, InputAxis_t axis) {
    // Input runs first. Never stack detours or retry a failed byte check.
    static bool tried, ok;
    if (tried) return ok;
    tried = true;
    ok = ub::HookFn(0xB38A30, (void*)key, (void**)&ub::Shared().originalKey, "\x51\x53\x8B\x5C\x24\x24\x55", 7, "viewport key input");
    ok &= ub::HookFn(0xB38BF0, (void*)axis, (void**)&ub::Shared().originalAxis, "\x53\x55\x56\x57\x8B\xD9\x33\xFF", 8, "viewport axis input");
    return ok;
}
}
