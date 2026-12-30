#include "../src/input/mouse_speed.cpp"
#include <cassert>
#include <limits>

namespace ub {
bool IsA(const void*,const void*) { return true; }
void* FindObject(const char*,const char*) { return nullptr; }
int FieldOffset(void*,const char*) { return -1; }
bool HookScript(const char*, ScriptHandler) { return true; }
void ScriptCall::original() { done = true; }
}
int main() {
    char in[0x190]{}, pc[0x630]{}, pawn[0x100]{};
    ub::Frame f{};
    ub::ScriptCall c{in,f,nullptr,false};
    flags=0xE4; options=0x170; sensitivity=0xF8;
    mouseX=0x108; mouseY=0x10C; turn=0x114; look=0x120; rotation=0xF4; pawnOffset=0x624;
    c.field<void*>(0x28)=pc;
    ub::At<void*>(pc,pawnOffset)=pawn;
    defaultFov=0x314;
    ub::At<float>(pc,defaultFov)=85;
    c.field<float>(sensitivity)=28.f;
    assert(Set(false,1) && !hooked && Cm()==0);
    assert(Factor(0)==.05f && Factor(9)==4 && Factor(std::numeric_limits<float>::quiet_NaN())==1);
    dpi=800;
    for (bool stock : {false,true}) {
        original62 = stock ? +[] { return true; } : nullptr;
        for (bool uniform : {false,true}) for (float factor : {.05f,.25f,1.f,2.f,4.f}) {
            assert(Set(uniform,factor));
            for (unsigned pad : {0u,4u}) for (int pitch : {0,11468,11469,-11469,65535}) for (unsigned bits=0; bits<4; ++bits) {
                ub::At<int>(pc,rotation)=pitch;
                c.field<unsigned>(flags)=bits;
                c.field<unsigned>(options)=pad;
                c.field<float>(mouseX)=28;
                c.field<float>(mouseY)=-28;
                c.field<float>(turn)=31;
                float invert = bool(bits & 2) != bool((bits & 1) && pad) ? -1.f : 1.f;
                c.field<float>(look)=-26*invert;
                Input(c);
                float amount = stock ? 28.f : 28*factor;
                bool slow = std::abs(int16_t(pitch))>=11469;
                float expectedX = amount*(uniform && slow && !stock ? 2.5f : 1.f);
                float expectedY = -amount/(uniform && !stock ? 1.78f : 1.f);
                assert(std::abs(c.field<float>(turn)-3-expectedX)<.0001f);
                assert(std::abs(c.field<float>(look)*invert-2-expectedY)<.0001f);
                assert(c.field<float>(sensitivity)==28);
                assert(std::abs(Cm()*800*amount*(85.f*.01111f)/2.54-65536)<.01);
            }
        }
    }
}
