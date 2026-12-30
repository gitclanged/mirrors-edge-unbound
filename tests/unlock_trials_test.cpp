#include "../src/ui/unlock_trials.cpp"
#include <cassert>
#include <initializer_list>
namespace ub {
void* FindObject(const char*,const char*) { return nullptr; }
int FieldOffset(void*,const char*) { return -1; }
bool HookScript(const char*,ScriptHandler) { assert(false); return false; }
void ScriptCall::original() { assert(!done); done = true; }
}
int main() {
    Ready();
    assert(!enabled && !extraButton && scope == None);
    unsigned profile[64]{};
    for (auto mode : {None,Main,Trials}) {
        scope = mode;
        ub::Frame f{};
        for (int id = 0; id <= 25; ++id) {
            f.locals = (uint8_t*)&id;
            int answer = 0;
            ub::ScriptCall c{profile,f,&answer,false};
            Stretch(c);
            assert(c.done && answer == int(mode == Trials && id >= 1 && id <= 24));
            for (auto word : profile) assert(!word);
        }
        for (int unlocked : {0,1}) {
            int answer = unlocked;
            extraButton = false;
            ub::ScriptCall c{profile,f,&answer,false};
            Levels(c);
            assert(c.done && answer == int(mode == Main || unlocked));
            assert(extraButton == (mode == Main && !unlocked));
        }
    }
}
