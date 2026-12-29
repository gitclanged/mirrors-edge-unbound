// Test runs only: UNBOUND_Harness_Textures=<word> lists every texture with that word in its name, 12 s into a level.
#include "../core/script.h"
#include <cstring>
namespace {
char g_word[64];
bool Early() { ub::CfgStr("Harness", "Textures", "", g_word, sizeof g_word); return true; }
void Pre(float) {
    if (!g_word[0]) return;
    char* w = ub::Global<char*>(0x1FFBCA4); char* l = w ? ub::At<char*>(w, 0x50) : nullptr; char** a = l ? ub::At<char**>(l, 0x3C) : nullptr;
    if (!a || !a[0] || ub::At<float>(a[0], 0xC34) < 12) return;
    void* cls = ub::FindObject("Class", "Engine.Texture2D");
    ub::EachObject([](void* o, void* c) { if (ub::IsA(o, c)) {
        char name[200]; ub::ObjectPath(o, name, sizeof name); char low[200]; strcpy_s(low, name); _strlwr_s(low);
        if (strstr(low, g_word)) ub::Log("texture %s | flags %X comp %d group %d mips %d", name, ub::At<unsigned>(o, 0x3C), ub::At<uint8_t>(o, 0x90), ub::At<uint8_t>(o, 0x92), ub::At<int>(o, 0xEC));
    } }, cls);
    g_word[0] = 0;
}
} // namespace
UB_MODULE(textures, "ListTextures", Early, nullptr, Pre, nullptr);
