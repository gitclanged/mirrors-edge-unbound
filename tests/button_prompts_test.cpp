#include <cassert>
#include "../src/input/input.cpp"

namespace ub::steps { Module* Find(const char*) { return nullptr; } }
namespace ub::viewport { bool Install(InputKey_t,InputAxis_t) { return false; } }

static int events;
static int __fastcall Original(void*,void*,void*,int id,ub::viewport::FName key,int ev,float amount,int pad) {
    assert(id == 0 && key.index == 42 && !key.number && pad);
    assert(ev == events && amount == (ev ? 0.f : 1.f));
    return ++events;
}

int main() {
    static bool sony;
    showSony = [](bool selected) { sony = selected; };
    padVendor = [](int slot) -> WORD { return slot == 2 ? 0x054C : 0x045E; };
    ub::Shared().active = -1;
    ub::Shared().padLast = 0;
    SetPrompts("follow"); assert(!PadPrompts() && !sony);
    SetPrompts("PLAYSTATION"); assert(PadPrompts() && sony);
    ub::Shared().active = 1;
    ub::Shared().padLast = 1;
    RefreshPictures(); assert(PadPrompts() && sony);
    ub::Shared().originalKey = Original;
    assert(HookKey(nullptr,nullptr,nullptr,0,{42,0},0,1.f,1) == 1);
    assert(HookKey(nullptr,nullptr,nullptr,0,{42,0},1,0.f,1) == 2);
    assert(events == 2 && ub::Shared().padLast);
    SetPrompts("follow"); assert(PadPrompts() && !sony);
    ub::Shared().active = 2;
    RefreshPictures(); assert(PadPrompts() && sony);
    SetPrompts("controller"); assert(PadPrompts() && !sony);
    SetPrompts("keyboard"); assert(!PadPrompts() && !sony);
    SetPrompts("stock"); assert(g_prompts == Stock && !sony);
    SetPrompts("follow"); assert(PadPrompts() && sony);
    ub::Shared().padLast = 0;
    RefreshPictures(); assert(!PadPrompts() && !sony);
    ub::Shared().padLast = 1;
    padVendor = nullptr;
    RefreshPictures(); assert(PadPrompts() && !sony);
    SetPrompts("playstation"); assert(sony);
    showSony = nullptr;
    SetPrompts("follow"); assert(PadPrompts());
}
