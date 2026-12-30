// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
#include "game_image.h"
#define UNBOUND_OFFLINE_TEST
const BYTE g_sh_hud_picture[]{0}, g_sh_hud_buttons[]{0}, g_sh_hud_marks[]{0};
#include "../src/ui/sharp_hud.cpp"
namespace ub {
void* FindObject(const char*, const char*) { return nullptr; }
int FieldOffset(void*, const char*) { return -1; }
bool HookScript(const char*, ScriptHandler) { return false; }
void ScriptCall::original() { done = true; }
}
String* __cdecl Original(String* out, const wchar_t*, const wchar_t* key, const wchar_t*, const wchar_t*, int) {
    static wchar_t text[6];
    wcscpy_s(text, !wcscmp(key, L"Xenon_A") ? L"> A <" : L"Stock");
    *out = {text,6,6};
    return out;
}
int main() {
    game::Load();
    game::Jump(0x10E41D0, (void*)Original);
    String value{};
    SetSharp("1");
    Localize(&value,nullptr,extras[1].name,nullptr,nullptr,0);
    CHECK(value.data[2] == extras[1].glyph);
    SetSharp("0");
    CHECK(enabled && !(enabled & (Sharp|Sony)));
    Localize(&value,nullptr,extras[1].name,nullptr,nullptr,0);
    CHECK(!wcscmp(value.data,L"Stock"));
    Vertex v[8]{}, copy[8]{};
    unsigned idx[] = {0,1,3,0,3,2,4,5,7,4,7,6};
    auto e = extras[1];
    for (int i = 0; i < 8; ++i) {
        v[i].u = ((i < 4 ? 0 : e.u) + (i & 1)*(i < 4 ? 32 : e.w))/256.f;
        v[i].v = ((i < 4 ? 0 : e.v) + ((i >> 1) & 1)*(i < 4 ? 32 : e.h))/256.f;
    }
    CHECK(Remap(copy,v,8,idx,4,true));
    CHECK(!memcmp(copy,v,sizeof(Vertex)*4) && copy[4].u == 4+2*16);
    puts("Disabling sharp HUD keeps the cached glyph renderer, with new labels left stock");
}
