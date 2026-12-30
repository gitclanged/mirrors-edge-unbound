#include "../src/ui/countdown.cpp"
#include <cassert>
#include <initializer_list>
namespace ub {
void* FindObject(const char*,const char*) { return nullptr; }
int FieldOffset(void*,const char*) { return -1; }
bool HookScript(const char*,ScriptHandler) { assert(false); return false; }
Module* steps::Find(const char*) { return nullptr; }
void ScriptCall::original() { assert(!done); done = true; }
}
int main() {
    Ready();
    assert(countdown == 3 && !installed);
    assert(Count("-1") == 3 && Count("0") == 3 && Count("1x") == 3);
    assert(Count("1") == 1 && Count("2") == 2 && Count("3") == 3);
    alignas(8) unsigned char obj[0x400]{};
    ub::Frame f{};
    fixed = true;
    countdown = 1;
    ub::ScriptCall c{obj,f,nullptr,false};
    c.field<int>(0x3B8) = 3;
    Begin(c);
    assert(c.done && c.field<int>(0x3B8) == 3);
    assert(!boards.Offline(nullptr) && !boards.Offline(obj));
}
