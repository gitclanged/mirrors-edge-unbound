#include "events.h"
#include "../core/core.h"

namespace ub {
using namespace viewport;
namespace {
int __fastcall Key(void* self, void* edx, void* vp, int id, FName key, int ev, float amount, int pad) {
    return ub::Shared().blockInput ? 1 : ub::Shared().originalKey(self, edx, vp, id, key, ev, amount, pad);
}
int __fastcall Axis(void* self, void* edx, void* vp, int id, FName key, float d, float dt, int pad) {
    return ub::Shared().blockInput ? 1 : ub::Shared().originalAxis(self, edx, vp, id, key, d, dt, pad);
}
}
bool BlockRealInput() {
    if (!viewport::Install(Key, Axis)) return false;
    ub::Shared().blockInput = true;
    return true;
}
// Bypass either block through its trampoline. Without either hook (e.g. Start alone),
// dispatch directly to the game's viewport entry points.
void SendKey(void* client, void* vp, int nameIndex, bool down) {
    auto send = ub::Shared().originalKey ? ub::Shared().originalKey : (InputKey_t)0xB38A30;
    send(client, nullptr, vp, 0, { nameIndex, 0 }, down ? 0 : 1, 1, 0);
}
void SendAxis(void* client, void* vp, int nameIndex, float delta, float dt) {
    auto send = ub::Shared().originalAxis ? ub::Shared().originalAxis : (InputAxis_t)0xB38BF0;
    send(client, nullptr, vp, 0, { nameIndex, 0 }, delta, dt, 0);
}
}
