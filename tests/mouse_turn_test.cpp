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
bool Offer(const char*, void*) { return true; }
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

    // Touchpad and gyro in the fixed world: the game's smoothing stays out of their steps, no fraction is lost, the counts of
    // the skipped smoothing are cleared, and the next step without them is the original's again.
    ub::MouseWorldMode(true);
    assert(!ExactLook());                                       // without the hook nobody would end the exception
    hooked = true;
    int turned = 0;
    for (int i=0;i<8;++i) {
        assert(ExactLook() && ExactLook() && !ub::OriginalMouseSmoothing(true));
        ub::PreviewTurn(.75f,-.75f,1,x,y);
        ub::ScriptCall c{input,frame,nullptr,false};
        c.field<unsigned>(0xE4) = smoothMask;
        c.field<uint8_t>(0x155) = 8;
        c.field<uint8_t>(0x156) = 3;
        AfterInput(c);
        assert(!observed && c.field<unsigned>(0xE4) == (smoothMask | 1));
        assert(!c.field<uint8_t>(0x155) && !c.field<uint8_t>(0x156));
        assert(int(c.field<float>(oTurn)) == x && int(c.field<float>(oLook)) == y);   // shown between steps = turned at the step
        turned += x;
    }
    assert(turned == 6);
    assert(ub::OriginalMouseSmoothing(true));
    assert(run(true,true)==.75f);
    assert(ExactLook());
    ub::MouseWorldMode(false);
    assert(!exact);
}
