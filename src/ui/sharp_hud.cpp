// Sharp HUD and controller legends. Keep UE3's draw order, clipping, colour, fades and glyph advances.
// Only the indexed Canvas batch path is involved. No substitution on world meshes or post effects.
#include "../core/script.h"
#include "../core/paths.h"
#include <d3d9.h>
#include <cmath>
#include <cstring>
#include <cwchar>
#ifndef UNBOUND_OFFLINE_TEST
#include "shaders/hud_picture.h"
#include "shaders/hud_buttons.h"
#include "shaders/hud_marks.h"
#endif

namespace {
using ub::At;
constexpr LONG Sharp = 1, Sony = 2, CachedExtras = 4;
volatile LONG enabled; // written on the game thread, sampled once per batch on the render thread
volatile LONG audit;

void SetFlag(LONG bit, bool on) {
    LONG next = on ? enabled | bit : enabled & ~bit;
    if (next != enabled) InterlockedExchange(&enabled, next);
}
void ShowSony(bool on) { SetFlag(Sony, on); }
void SetSharp(const char* value) { SetFlag(Sharp, !strcmp(value, "1")); }

// TdUIScene_ControlsSettings.InitWidgets uses DynamicLoadObject on PCControllerImagePath.
// Borrow the other platform's path only for this read. Let the game own and load the image.
struct String { const wchar_t* data; int length, capacity; };
int pcPath, psPath;
bool Matches(String s, const wchar_t* text) {
    return s.data && s.length > 0 && s.length <= s.capacity &&
           size_t(s.length) == wcslen(text) + 1 && !wmemcmp(s.data, text, s.length);
}
void Controls(ub::ScriptCall& call) {
    if (!(enabled & Sony)) return call.original();
    String& path = call.field<String>(pcPath);
    const String ps = call.field<String>(psPath);
    if (!Matches(path, L"TdUIResources_Xbox.360Pad") || !Matches(ps, L"TdUIResources_PS3.PS3Pad"))
        return call.original();
    String saved = path;
    path = ps;
    call.original();
    path = saved;
    if (audit) ub::Log("SharpHUD: requested PS3Pad in ControlsSettings");
}
bool HasDiagram() {
    ub::paths::Path path;
    if (!ub::paths::Beside(path, nullptr, L"TdGame\\CookedPC\\UI\\TdUIResources_PS3.upk", 2)) return false;
    WIN32_FILE_ATTRIBUTE_DATA info{};
    return GetFileAttributesExW(path, GetFileExInfoStandard, &info) &&
        !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && info.nFileSizeLow;
}

// Also used by hud_picture.hlsl. Only a whole package and object path can opt a texture in.
enum Picture { None, Image, Ink, Dot, Reaction, Ring, Star, Clock, Bag, BagOutline, Check, CheckOutline,
               ArrowLeft, ArrowRight, SmallLeft, SmallRight, TinyLeft, TinyRight, Buttons,
               PointerBlack, PointerWhite, PointerLeft, PointerRight, ListArrow, MapArrow, SelectArrow,
               Ghost, Divider, BarRed, BarGreen, BarWhite };
bool Is(const char* name, const char* test) { return !_stricmp(name, test); }
bool Starts(const char* name, const char* prefix) { return !_strnicmp(name, prefix, strlen(prefix)); }
Picture Classify(const char* path, unsigned w, unsigned h) {
    if (!w || !h || w > 1024 || h > 1024) return None;
    if (Starts(path, "UI_Fonts_Xbox.UI_Fonts_XboxButtons.Texture2D_") && w == 256 && h == 256) return Buttons;
    if (Starts(path, "UI_Fonts_Final.") || Starts(path, "UI_Fonts_Final_")) {
        const char* face = strchr(path, '.');
        return face && (Starts(face, ".Helvetica_") || Starts(face, ".UnispaceNumbers.") ||
                        Starts(face, ".Symbols.")) ? Ink : None;
    }
    if (!Starts(path, "TdUIResources")) return None;
    if (Is(path, "TdUIResources_InGame.CrossHair_Unarmed") && w == 16 && h == 16) return Dot;
    if (Is(path, "TdUIResources_InGame.CrossHair_Reaction") && w == 16 && h == 16) return Reaction;
    if (Is(path, "TdUIResources_InGame.CrossHair_Weapon") && w == 64 && h == 64) return Ring;
    if (Is(path, "TdUIResources_InGame.CrossHair_Standard")) return Ink;
    if (Starts(path, "TdUIResources_InGame_TimeTrial.")) {
        const char* n = strchr(path, '.') + 1;
        if ((Is(n, "StarSmall") || Is(n, "StarMid") || Is(n, "StarBig")) && w == h) return Star;
        if (Is(n, "CP_Bar_Blackline") && w == 32 && h == 4) return Divider;
        if (w == 32 && ((Starts(n, "CP_Bar_TOP_") && h == 8) || (Starts(n, "CP_Bar_BOTTOM_") && h == 16) ||
                        (Starts(n, "CP_Bar_MIDDLE_") && h == 4))) {
            const char* colour = strrchr(n, '_') + 1;
            if (Is(colour, "Red")) return BarRed;
            if (Is(colour, "Green")) return BarGreen;
            if (Is(colour, "White")) return BarWhite;
        }
        return Is(n, "Trophy") ? Image : None;
    }
    if (Starts(path, "TdUIResources.Icons.")) {
        const char* n = strrchr(path, '.') + 1;
        if (Is(n, "Arrow_Black")) return w == 32 && h == w ? PointerBlack : None;
        if (Is(n, "Arrow_White")) return w == 32 && h == w ? PointerWhite : None;
        if (Is(n, "Arrow_White_Left")) return w == 32 && h == w ? PointerLeft : None;
        if (Is(n, "Arrow_White_Right")) return w == 32 && h == w ? PointerRight : None;
        if (Is(n, "List_Arrow")) return w == 32 && h == w ? ListArrow : None;
        if (Is(n, "MapList_Arrow")) return w == 32 && h == w ? MapArrow : None;
        if (Is(n, "SelectArrow")) return w == 64 && h == w ? SelectArrow : None;
        if (Is(n, "Ghost")) return w == 64 && h == w ? Ghost : None;
        if (Is(n, "Icon_Time")) return w == 64 && h == w ? Clock : None;
        if (Is(n, "Icon_Bag")) return Bag;
        if (Is(n, "Icon_Bag_White_Outline")) return BagOutline;
        if (Is(n, "Check")) return Check;
        if (Is(n, "Icon_Check_White_Outline")) return CheckOutline;
        if (Is(n, "Arrow_Black_Left")) return w == 32 && h == w ? ArrowLeft : None;
        if (Is(n, "Arrow_Black_Right")) return w == 32 && h == w ? ArrowRight : None;
        if (Is(n, "Arrow_Black_Left_Medium")) return w == 32 && h == w ? SmallLeft : None;
        if (Is(n, "Arrow_Black_Right_Medium")) return w == 32 && h == w ? SmallRight : None;
        if (Is(n, "Arrow_Black_Left_Unfocused")) return w == 32 && h == w ? TinyLeft : None;
        if (Is(n, "Arrow_Black_Right_Unfocused")) return w == 32 && h == w ? TinyRight : None;
        return Ink;
    }
    if (Is(path, "TdUIResources.Scene.KeyBind_Button_BG") || Is(path, "TdUIResources.button_white") ||
        Is(path, "TdUIResources.button_full") || Is(path, "TdUIResources.Scene.LongWhiteLine") ||
        Is(path, "TdUIResources.Scene.ListMarkerBar") || Is(path, "TdUIResources.Scene.BG_EditBox")) return Ink;
    if (Starts(path, "TdUIResources_InGame_Hints.splash") || Starts(path, "TdUIResources_CheckpointImages.Level") ||
        Starts(path, "TdUIResources_ChallengeImages.Challenge_") || Starts(path, "TdUIResources_ObjectiveImages.Objective_") ||
        Starts(path, "TdUIResources.Scene.Panel") || Starts(path, "TdUIResources.Scene.Tab") ||
        Is(path, "TdUIResources.CheckpointBgImage") || Is(path, "TdUIResources.Scene.LoadCheckpoint_BG") ||
        Is(path, "TdUIResources.Scene.BG_Square") || Is(path, "TdUIResources_Xbox.360Pad") ||
        Is(path, "TdUIResources_PS3.PS3Pad")) return Image;
    return None;
}

struct Vertex { float x, y, z, w, u, v, colour[4]; DWORD hit, padding; };
static_assert(sizeof(Vertex) == 48);

// ControllerMapArray lists these aliases but TdButtonFont has no entries for them.
// Reuse the game's localized Xbox style and five otherwise unused character slots.
// All three resolution pages have the same rectangles for these characters.
struct Extra { const wchar_t* name; wchar_t glyph; int u, v, w, h; };
constexpr Extra extras[] = {
    {L"Xenon_LeftStickButton", L'@', 60,30,16,15},
    {L"Xenon_DPadUp",          L'U', 46,46,10,12},
    {L"Xenon_DPadDown",        L'D',113,30,11,12},
    {L"Xenon_DPadLeft",        L'M',200,30,12,12},
    {L"Xenon_DPadRight",       L'O',224,30,11,12}
};
wchar_t ExtraGlyph(const wchar_t* key) {
    if (key) for (auto& item : extras) if (!_wcsicmp(item.name,key)) return item.glyph;
    return 0;
}
// On the 480 page '6' (also drawn directly by the zoom popup) and 'R'
// have identical UVs. Give the movement alias its own cell before drawing.
bool SmallButtonPage() {
    auto engine = ub::Global<void*>(0x1FF8B20);
    auto client = engine ? At<void*>(engine, 0x2C8) : nullptr;
    auto vp = client ? At<void*>(client, 0x44) : nullptr;
    if (!vp) return false;
    using Size = unsigned(__thiscall*)(void*);
    const unsigned w = ((Size)ub::VT(vp, 8))(vp), h = ((Size)ub::VT(vp, 12))(vp);
    return w && h && (h <= 480 || w * 9 <= 480 * 16);
}
String* __cdecl Localize(String* out, const wchar_t* group, const wchar_t* key, const wchar_t* file,
                        const wchar_t* language, int optional) {
    auto original = (decltype(&Localize))0x10E41D0;
    wchar_t glyph = (enabled & (Sharp | Sony)) ? ExtraGlyph(key) : 0;
    if ((enabled & (Sharp | Sony)) && key && !_wcsicmp(key,L"Xenon_RightStick") && SmallButtonPage()) glyph = L'W';
    if (!glyph) return original(out,group,key,file,language,optional);
    String* value = original(out,group,L"Xenon_A",file,language,optional);
    if (value && value->data && value->length > 0 && value->length <= value->capacity &&
        value->data[value->length-1] == 0) {
        if (const wchar_t* slot = wcsstr(value->data,L"> A <")) {
            // A widget can retain this label after both options are disabled.
            SetFlag(CachedExtras, true);
            const_cast<wchar_t*>(slot)[2] = glyph; // owned result, never a localization table
        }
    }
    return value;
}

// Xbox MultiFont uses the same 32px face cells for the 720 and 1080 pages. The PS3
// 1080 page is empty. Keep Xbox metrics and remap only the UVs of recognised quads.
// IDs 0..3 = A B X Y, 4..7 = shoulders/triggers, 8..9 = Back/Start,
// 10..13 = left/right sticks and horizontal/vertical motion, 14 = right click.
int Button(int u, int v, int w, int h) {
    const int s = w == 16 ? 16 : 32;
    if (v == 0 && w == s && h == s && u >= 0 && u < 8*s && u % s == 0) return u / s;
    if ((v == 16 || v == 32) && w == s && h == s && v == s && (u == 0 || u == s)) return u ? 9 : 8;
    if (v == 33 && h == 32 && ((u == 0 && w == 31) || (u == 33 && w == 30))) return u ? 9 : 8;
    if ((u == 112 && v == 33 && w == 42 && h == 33) ||
        (u == 56 && v == 17 && w == 22 && h == 17)) return 14;
    if (u == 70 && v == 46 && w == 16 && h == 12) return 11; // W
    if (v == 33 && w == 42 && h == 32 && u >= 64 && u <= 208 && (u-64)%48 == 0) return 10+(u-64)/48;
    if (v == 17 && w == 22 && h == 17 && u >= 32 && u <= 104 && (u-32)%24 == 0) return 10+(u-32)/24;
    for (int i = 0; i < int(_countof(extras)); ++i) {
        auto& e = extras[i];
        if (u == e.u && v == e.v && w == e.w && h == e.h) return 15+i;
    }
    return -1;
}
constexpr unsigned MaxVertices = 128;
bool Remap(Vertex* dst, const Vertex* src, unsigned count, const unsigned* indices, unsigned triangles, bool extrasOnly = false) {
    if (!src || !indices || count < 4 || count > MaxVertices || !triangles || triangles % 2 ||
        triangles > count / 2) return false;
    memcpy(dst, src, count * sizeof(Vertex));
    bool any = false;
    // Pages share the vertex stream. A batch can span intervening quads from another font.
    for (unsigned pair = 0; pair < triangles/2; ++pair, indices += 6) {
        unsigned i = indices[0];
        if (i > count-4 || indices[1] != i+1 || indices[2] != i+3 ||
            indices[3] != i || indices[4] != i+3 || indices[5] != i+2) return false;
        const Vertex* v = src + i;
        if (!(v[0].u >= 0 && v[0].v >= 0 && v[3].u <= 1 && v[3].v <= 1 &&
              v[3].u > v[0].u && v[3].v > v[0].v && v[1].v == v[0].v && v[2].u == v[0].u &&
              v[1].u == v[3].u && v[2].v == v[3].v)) return false;
        int b = Button(int(v[0].u*256), int(v[0].v*256), int((v[3].u-v[0].u)*256), int((v[3].v-v[0].v)*256));
        const bool cachedStick = b == 11 && v[0].u == 70/256.f;
        if (b < 0 || (extrasOnly && b < 15 && !cachedStick)) continue;
        any = true;
        for (unsigned j = 0; j < 4; ++j) {
            dst[i+j].u = 4.0f + 2.0f*b + float(j & 1);
            dst[i+j].v = float(j >> 1);
        }
    }
    return any;
}

// Cache lives on the *source texture*. D3DSPD_IUNKNOWN releases the shader with
// that texture. No device pointer, texture reference or UE3 object outlives a draw.
constexpr GUID tagId = {0x57d235ef,0xa395,0x421e,{0x83,0xce,0xbc,0x67,0x0d,0x7b,0xae,0x96}};
constexpr GUID shaderId = {0x88761e0e,0x51bd,0x4357,{0x96,0x0d,0xfc,0xf1,0x12,0x1b,0x67,0x29}};
constexpr GUID canvasId = {0x4da14d39,0x53e0,0x4f02,{0xb3,0xaa,0xbe,0x4c,0xf8,0x7b,0xbc,0xac}};
struct Tag { Picture kind; unsigned w, h; };
Tag Identify(IDirect3DBaseTexture9* texture, void* owner, const Vertex* v, unsigned count) {
    Tag tag{};
    DWORD len = sizeof tag;
    if (SUCCEEDED(texture->GetPrivateData(tagId, &tag, &len)) && len == sizeof tag) return tag;
    char path[192];
    ub::ObjectPath(owner, path, sizeof path);
    tag.w = At<unsigned>(owner, 0xC4);
    tag.h = At<unsigned>(owner, 0xC8);
    tag.kind = Classify(path, tag.w, tag.h);
    if (audit && count >= 4 && v)
        ub::Log("SharpHUD: %s %ux%u mode %d xy %.2f %.2f size %.2f %.2f uv %.3f %.3f %.3f %.3f",
                path, tag.w, tag.h, int(tag.kind), v->x, v->y, v[3].x-v->x, v[3].y-v->y,
                v->u, v->v, v[3].u, v[3].v);
    texture->SetPrivateData(tagId, &tag, sizeof tag, 0);
    return tag;
}
IDirect3DPixelShader9* Shader(IDirect3DDevice9* device, IDirect3DBaseTexture9* texture, Picture kind) {
    IDirect3DPixelShader9* ps = nullptr;
    DWORD len = sizeof ps;
    if (SUCCEEDED(texture->GetPrivateData(shaderId, &ps, &len))) return ps;
    const BYTE* code = kind == Buttons ? g_sh_hud_buttons : kind > Buttons ? g_sh_hud_marks : g_sh_hud_picture;
    if (FAILED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(code), &ps))) return nullptr;
    if (FAILED(texture->SetPrivateData(shaderId, ps, sizeof ps, D3DSPD_IUNKNOWN))) {
        ps->Release();
        return nullptr;
    }
    return ps;
}

bool CanvasGamma(IDirect3DDevice9* d, IDirect3DBaseTexture9* t, IDirect3DPixelShader9* ps, float& gamma) {
    // PC SM3 simple element and gamma simple element. Exclude hit testing, cutouts and custom materials.
    BYTE code[456];
    UINT n = 0;
    if (!ps || FAILED(ps->GetFunction(nullptr, &n)) || (n != 212 && n != sizeof code)) return false;
    // DXVK maps the shader file for every bytecode read. Check each immutable program once
    // per texture. A COM reference keeps that identity valid even across device resets.
    IDirect3DPixelShader9* previous = nullptr;
    DWORD len = sizeof previous;
    bool known = false;
    if (SUCCEEDED(t->GetPrivateData(canvasId, &previous, &len)) && previous) {
        known = previous == ps;
        previous->Release();
    }
    if (!known) {
        if (FAILED(ps->GetFunction(code, &n))) return false;
        unsigned hash = 2166136261u;
        for (UINT i = 0; i < n; ++i) hash = (hash ^ code[i]) * 16777619u;
        if (hash != (n == 212 ? 0x299BB8EFu : 0x406EB8E5u)) return false;
        t->SetPrivateData(canvasId, ps, sizeof ps, D3DSPD_IUNKNOWN);
    }
    gamma = 1;
    if (n == 212) return true;
    float c[4];
    if (FAILED(d->GetPixelShaderConstantF(0, c, 1))) return false;
    gamma = c[0];
    return gamma > 0 && gamma <= 4;
}

struct State {
    IDirect3DDevice9* device{};
    IDirect3DPixelShader9 *original{}, *shader{};
    float saved[4]{};
    bool constants{}, bound{};
    ~State() {
        if (bound) device->SetPixelShader(original);
        if (constants) device->SetPixelShaderConstantF(19, saved, 1);
        if (original) original->Release();
        if (shader) shader->Release();
    }
    bool Bind(IDirect3DDevice9* d, IDirect3DBaseTexture9* t, Tag tag, bool ps) {
        device = d;
        float c[] = {float(tag.kind == Buttons ? int(ps) : int(tag.kind)), float(tag.w), float(tag.h), 1};
        if (FAILED(d->GetPixelShader(&original)) || !CanvasGamma(d, t, original, c[3])) return false;
        shader = Shader(d, t, tag.kind);
        if (!shader || FAILED(d->GetPixelShaderConstantF(19, saved, 1))) return false;
        constants = SUCCEEDED(d->SetPixelShaderConstantF(19, c, 1));
        bound = constants && SUCCEEDED(d->SetPixelShader(shader));
        return bound;
    }
};

using DrawFn = void(__thiscall*)(void*, unsigned, unsigned, unsigned, unsigned, const unsigned*, unsigned, const Vertex*, unsigned);
void __fastcall Draw(void* rhi, void* batch, unsigned type, unsigned first, unsigned count, unsigned tris,
                     const unsigned* idx, unsigned is, const Vertex* vertices, unsigned stride) {
    auto draw = (DrawFn)ub::VT(rhi, 0x140);
    auto submit = [&](const Vertex* v) { draw(rhi, type, first, count, tris, idx, is, v, stride); };
    LONG mode = enabled;
    void* resource = At<void*>(batch, 0x14);
    if (audit && resource) {
        static unsigned examples;
        if (examples++ < 3)
            ub::Log("SharpHUD: Canvas type %u base %u index %u stride %u resource %08X",
                    type, first, is, stride, At<unsigned>(resource, 0));
    }
    if (!mode || type || first || is != 4 || stride != sizeof(Vertex) || !resource ||
        At<uintptr_t>(resource, 0) != 0x01C418A0) return submit(vertices);
    // FTexture2DResource -> FD3D9Texture2D (RHI handle points 12 bytes into the wrapper).
    void* owner = At<void*>(resource, 0x30);
    char* handle = At<char*>(resource, 0x14);
    auto d = At<IDirect3DDevice9*>(rhi, 0x10);
    if (!owner || !handle || !d || At<uintptr_t>(handle-12, 0) != 0x01DBF59C) return submit(vertices);
    auto texture = At<IDirect3DBaseTexture9*>(handle-4, 0);
    if (!texture) return submit(vertices);
    Tag tag = Identify(texture, owner, vertices, count);
    if (tag.kind == None || (tag.kind != Buttons && !(mode & Sharp))) return submit(vertices);
    Vertex copy[MaxVertices];
    if (tag.kind == Buttons && !Remap(copy, vertices, count, idx, tris, mode == CachedExtras)) {
        if (audit && count >= 4 && vertices && tris >= 2 && idx) {
            static unsigned samples;
            if (samples++ < 4) ub::Log("SharpHUD: unmatched button page %u vertices, %u triangles, indices %u %u %u %u %u %u, UV %.1f %.1f to %.1f %.1f",
                count, tris, idx[0], idx[1], idx[2], idx[3], idx[4], idx[5],
                vertices->u*256, vertices->v*256, vertices[3].u*256, vertices[3].v*256);
        }
        return submit(vertices);
    }
    State state;
    bool ok = state.Bind(d, texture, tag, (mode & Sony) != 0);
    if (audit && ok) {
        static unsigned seen;
        if (!(seen & (1u<<tag.kind))) {
            seen |= 1u<<tag.kind;
            ub::Log("SharpHUD: drew mode %d, %u vertices, PlayStation %d", int(tag.kind), count, int((mode & Sony) != 0));
        }
    }
    if (!ok) {
        static bool warned;
        if (!warned) { warned = true; ub::Log("SKIP SharpHUD: unexpected shader or unavailable device"); }
    }
    submit(ok && tag.kind == Buttons ? copy : vertices);
}

// EBX holds the RHI table, ESI the current batch. The original path needs no D3D calls,
// object inspection or extra resources with both changes off.
__declspec(naked) void Dispatch() {
    __asm {
        cmp dword ptr [enabled], 0
        je stock
        mov edx, esi
        jmp Draw
    stock:
        jmp dword ptr [ebx+140h]
    }
}
bool Early() {
    if (memcmp((void*)0x128B0D9, "\xE8\xF2\x90\xE5\xFF", 5) ||
        memcmp((void*)0x1048F1D, "\x8B\x77\x2C\xD9\x45\x18\x03\x74\x24\x14", 10) ||
        memcmp((void*)0x1048F3D, "\xE8\x6E\xEC\xFF\xFF\x8B\x0E\xA1\xF0\x8A\xFF\x01\x8B\x18", 14) ||
        memcmp((void*)0x1048F78, "\x2B\xD1\x8B\x0D\xF0\x8A\xFF\x01\x83\xC2\x01\x52\x6A\x00\x6A\x00\xFF\xD0", 18)) {
        ub::Log("SKIP SharpHUD: unexpected canvas draw");
        return false;
    }
    BYTE method[] = {0xB8,0,0,0,0,0x90};
    uintptr_t target = uintptr_t(Dispatch);
    memcpy(method+1, &target, 4);
    return ub::PatchBytes(0x1048F72, method, "\x8B\x83\x40\x01\x00\x00", 6, "HUD canvas batch") &&
           ub::PatchCall(0x128B0D9, 0x10E41D0, (void*)Localize, "extra controller glyphs") &&
           ub::Offer("SharpHUD.ShowSony", (void*)ShowSony);
}
void Ready() {
    InterlockedExchange(&audit, ub::CfgBool("Harness", "HudAudit", false));
    SetFlag(Sharp, ub::CfgInt("UI", "SharpHUD", 0) == 1);
    ub::RegisterMenuSetting("UI", "SharpHUD", SetSharp);
    void* cls = ub::FindObject("Class", "TdGame.TdUIScene_ControlsSettings");
    pcPath = ub::FieldOffset(cls, "PCControllerImagePath");
    psPath = ub::FieldOffset(cls, "PS3ControllerImagePath");
    if (pcPath == 0x320 && psPath == 0x338 && HasDiagram())
        ub::HookScript("TdGame.TdUIScene_ControlsSettings.InitWidgets", Controls);
    else ub::Log("SKIP SharpHUD: no compatible PlayStation diagram");
}
} // namespace

UB_MODULE(sharp_hud, "SharpHUD", Early, Ready, nullptr, nullptr);
