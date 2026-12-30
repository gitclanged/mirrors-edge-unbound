#include "../src/input/turn.cpp"
#include <cassert>
#include <initializer_list>

namespace {
bool observed;
}
namespace ub {
void* FindObject(const char*,const char*) { return nullptr; }
int FieldOffset(void*,const char*) { return -1; }
bool HookScript(const char*, ScriptHandler) { return true; }
void ScriptCall::original() {
    assert(!done);
    done = true;
    observed = (field<unsigned>(0xE4) & smoothMask) != 0;
    field<unsigned>(0xE4) |= 1;  // another script change must survive restoration
    field<float>(oTurn) = .75f;
    field<float>(oLook) = -.75f;
}
}

int main() {
    alignas(4) char input[0x140]{};
    ub::Frame frame{};
    oTurn = 0x114;
    oLook = 0x120;
    auto run = [&](bool configured, bool expected) {
        ub::ScriptCall c{input,frame,nullptr,false};
        const unsigned initial = configured ? smoothMask : 0;
        c.field<unsigned>(0xE4) = initial;
        AfterInput(c);
        assert(c.done && observed == expected);
        assert(ub::OriginalMouseSmoothing(configured) == expected);
        assert(c.field<unsigned>(0xE4) == (initial | 1));
        return c.field<float>(oTurn);
    };
    for (bool fixed : {false,true}) {
        ub::MouseWorldMode(fixed);
        for (bool configured : {false,true}) {
            SetSmoothing("auto"); run(configured, fixed && configured);
            SetSmoothing("0"); run(configured, false);
            SetSmoothing("1"); run(configured, true);
        }
    }
    SetSmoothing("auto");
    ub::MouseWorldMode(false);
    int x,y;
    assert(run(true,false)==.75f);
    ub::PreviewTurn(.75f,-.75f,1,x,y);
    assert(x==1 && y==-1);
    ub::MouseWorldMode(true);
    for (int i=0;i<10;++i) {
        assert(run(true,true)==.75f);
        ub::PreviewTurn(.75f,-.75f,1,x,y);
        assert(!x && !y);
    }
    ub::MouseWorldMode(false);
    assert(run(true,false)==.75f);
    assert(run(true,false)==1.5f);
}
