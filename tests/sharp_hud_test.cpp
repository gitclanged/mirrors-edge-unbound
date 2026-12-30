#include <cassert>
#include <cstdint>
#include <initializer_list>
#include <windows.h>
#define UNBOUND_OFFLINE_TEST
const BYTE g_sh_hud_picture[]{0}, g_sh_hud_buttons[]{0}, g_sh_hud_marks[]{0};
#include "../src/ui/sharp_hud.cpp"

namespace ub {
void* FindObject(const char*, const char*) { return nullptr; }
int FieldOffset(void*, const char*) { return -1; }
bool HookScript(const char*, ScriptHandler) { return false; }
const wchar_t* expected;
void ScriptCall::original() {
    assert(!done && Matches(field<String>(pcPath), expected));
    done = true;
}
}

namespace {
void Diagram() {
    String paths[] = {{L"TdUIResources_Xbox.360Pad",26,26},{L"TdUIResources_PS3.PS3Pad",25,25}};
    pcPath = 0;
    psPath = sizeof(String);
    ub::Frame frame{};
    ub::ScriptCall call{paths,frame,nullptr,false};
    auto check = [&](bool sony, bool usePS) {
        ShowSony(sony);
        ub::expected = paths[usePS].data;
        const String original = paths[0];
        call.done = false;
        Controls(call);
        assert(call.done && !memcmp(&paths[0], &original, sizeof(String)));
    };
    check(false,false);
    check(true,true);
    paths[1].capacity = 1;
    check(true,false);
    paths[1].capacity = 25;
    paths[0] = {L"Other",6,6};
    check(true,false);
    ShowSony(false);
}

void Batch() {
    Vertex v[8]{}, copy[8]{};
    unsigned idx[] = {0,1,3,0,3,2,4,5,7,4,7,6};
    for (unsigned i = 0; i < 8; ++i) {
        v[i].x = 121.5f + i;
        v[i].y = 72.25f;
        v[i].colour[3] = .35f;
        v[i].u = (112 + (i&1)*42)/256.f;
        v[i].v = (33 + ((i>>1)&1)*(i<4 ? 32 : 33))/256.f;
    }
    assert(Remap(copy,v,8,idx,4));
    assert(copy[0].u == 4+2*11 && copy[4].u == 4+2*14);
    for (int i = 0; i < 8; ++i) {
        assert(copy[i].v == ((i>>1)&1));
        copy[i].u = v[i].u;
        copy[i].v = v[i].v;
    }
    assert(!memcmp(copy,v,sizeof(v)));
    assert(!Remap(copy,v,MaxVertices+4,idx,4));
    assert(!Remap(copy,v,8,idx,3));
    assert(Remap(copy,v,8,idx+6,2) && !memcmp(copy,v,4*sizeof(Vertex)));
    idx[6] = UINT_MAX;
    assert(!Remap(copy,v,8,idx,4));
    idx[6] = 4;
    idx[5] = 8;
    assert(!Remap(copy,v,8,idx,4));
    idx[5] = 2;
    v[0].u = NAN;
    assert(!Remap(copy,v,8,idx,4));
    for (int cell : {16,32}) for (int i = 0; i < 8; ++i)
        assert(Button(i*cell,0,cell,cell) == i);
    assert(Button(0,33,31,32)==8 && Button(33,33,30,32)==9);
    assert(Button(0,32,32,32)==8 && Button(32,32,32,32)==9);
    assert(Button(0,16,16,16)==8 && Button(16,16,16,16)==9);
    assert(Button(56,17,22,17)==14 && Button(70,46,16,12)==11);
    // TdSPHUD.DrawPopUp draws a single '4'. Exercise its actual 480/720/1080
    // rectangles through the Canvas copy, including the narrower last page.
    for (int page : {0,1,2}) {
        const int y[] = {16,32,33}, width[] = {16,32,31}, height[] = {16,32,32};
        for (unsigned j = 0; j < 4; ++j) {
            v[j].u = (j&1)*width[page]/256.f;
            v[j].v = (y[page]+(j>>1)*height[page])/256.f;
        }
        assert(Remap(copy,v,4,idx,2) && copy[0].u == 4+2*8 && copy[3].u == 5+2*8);
        assert(!Remap(copy,v,4,idx,2,true));
    }
    assert(Button(160,33,42,32)==12 && Button(208,33,42,32)==13);
    assert(!ExtraGlyph(L"Xenon_LeftStick") && !ExtraGlyph(nullptr));
    for (int i = 0; i < int(_countof(extras)); ++i) {
        auto& e = extras[i];
        assert(ExtraGlyph(e.name) == e.glyph && Button(e.u,e.v,e.w,e.h) == i+15);
    }
    assert(Button(224,224,8,32)<0);
}
}
int main() {
    assert(!enabled);
    SetSharp("1"); ShowSony(true); assert(enabled == (Sharp|Sony));
    SetSharp("0"); assert(enabled == Sony);
    ShowSony(false); assert(!enabled);
    assert(Classify("TdUIResources_InGame.CrossHair_Reaction",16,16) == Reaction);
    assert(Classify("TdUIResources_InGame.CrossHair_Weapon",64,64) == Ring);
    assert(Classify("TdUIResources_InGame.CrossHair_Unarmed",16,16) == Dot);
    assert(Classify("TdUIResources_InGame.CrossHair_Unarmed",32,16) == None);
    assert(Classify("TdUIResources_InGame_TimeTrial.CP_Bar_TOP_White",32,8) == BarWhite);
    assert(Classify("TdUIResources_InGame_TimeTrial.CP_Bar_BOTTOM_Red",32,16) == BarRed);
    assert(Classify("TdUIResources_InGame_TimeTrial.CP_Bar_MIDDLE_Green",32,4) == BarGreen);
    assert(Classify("TdUIResources_InGame_TimeTrial.CP_Bar_MIDDLE_Green",32,16) == None);
    assert(Classify("TdUIResources.Icons.Ghost",64,64) == Ghost);
    assert(Classify("TdUIResources.Icons.Arrow_White_Left",32,32) == PointerLeft);
    assert(Classify("TdUIResources.Icons.Ghost",32,32) == None);
    assert(Classify("TdUIResources.Icons.Icon_Time",64,32) == None);
    assert(Classify("TdUIResources.Icons.SelectArrow",128,64) == None);
    assert(Classify("TdUIResources.Icons.Arrow_White_Left",64,64) == None);
    assert(Classify("TdUIResources.Icons.List_Arrow",32,16) == None);
    assert(Classify("TdUIResources.Icons.MapList_Arrow",64,32) == None);
    assert(Classify("TdUIResources.Icons.Arrow_Black_Right_Medium",64,32) == None);
    assert(Classify("TdUIResources_InGame_TimeTrial.StarSmall",32,32) == Star);
    assert(Classify("UI_Fonts_Xbox.UI_Fonts_XboxButtons.Texture2D_35",256,256) == Buttons);
    assert(Classify("UI_Fonts_Xbox.SomethingElse.Texture2D_35",256,256) == None);
    assert(Classify("Other.CrossHair_Unarmed",16,16) == None);
    assert(Classify("TdUIResources.Scene.CreditsLogo",512,256) == None);
    assert(Classify("TdUIResources.Scene.StartTitleImage",1024,256) == None);
    assert(Classify("UI_Menus.T_EALogo_01",128,128) == None);
    assert(Classify("TdUIResources_ObjectiveImages.Objective_1B",512,256) == Image);
    assert(Classify("TdUIResources.Icons.Icon_Check_White_Outline",32,32) == CheckOutline);
    assert(Classify("UI_Fonts_Final.Symbols.Texture2D_37",256,256) == Ink);
    Diagram();
    Batch();
}
