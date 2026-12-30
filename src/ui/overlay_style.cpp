// Use the loaded UI package, never a file. Only the game thread walks UObjects.
// Hand off strong references to the managed textures for one read on the render thread.
#include "../core/script.h"
#include "overlay_style.h"

namespace panel::game {
namespace {
using ub::At;
struct Character { int x, y, w, h; BYTE texture; int offset; };
static_assert(sizeof(Character) == 24 && offsetof(Character,offset) == 20);
template<class T> struct Array {
    T* data;
    int count, capacity;
    bool Valid(int max) const { return data && count > 0 && count <= max && count <= capacity; }
};

// DXT5 alpha, including the six-entry mode used on high-contrast blocks.
BYTE Alpha(const BYTE* b, unsigned x, unsigned y) {
    unsigned bit = ((y&3)*4+(x&3))*3;
    unsigned k = ((b[2+bit/8] | (b[3+bit/8]<<8)) >> (bit%8)) & 7;
    if (k < 2) return b[k];
    if (b[0] <= b[1] && k >= 6) return k == 6 ? 0 : 255;
    int n = b[0] > b[1] ? 7 : 5;
    return BYTE(((n+1-k)*b[0]+(k-1)*b[1]+n/2)/n);
}

bool Extract(Glyph& g, Character c, const D3DLOCKED_RECT& lock, int w, int h) {
    if (!lock.pBits || lock.Pitch < w*4 || lock.Pitch > 65536 || c.w < 1 || c.w > 128 ||
        c.h < 1 || c.h > 128 || c.offset < -64 || c.offset > 128 ||
        c.x < 0 || c.y < 0 || c.x > w-c.w || c.y > h-c.h) return false;
    g.w = c.w; g.h = c.h; g.offset = c.offset;
    g.mask.reset(new(std::nothrow) BYTE[c.w*c.h]);
    if (!g.mask) return false;
    bool ink = false;
    for (int j = 0; j < c.h; ++j) {
        auto row = (const BYTE*)lock.pBits + (c.y+j)/4*lock.Pitch;
        for (int i = 0; i < c.w; ++i) {
            int x = c.x+i;
            BYTE a = Alpha(row+x/4*16,x,c.y+j);
            g.mask[j*c.w+i] = a;
            ink |= a != 0;
        }
    }
    return ink;
}

constexpr char Required[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789.,:%/<>-+()";
struct Input {
    Character chars[3][95]{};
    IDirect3DTexture9* textures[32]{};

    bool Take(void* font, void* textureClass) {
        if (!font) return false;
        const auto charsIn = At<Array<Character>>(font,0x3C);
        auto pages = At<Array<void*>>(font,0x48);
        auto heights = At<Array<float>>(font,0x150);
        int stride = At<int>(font,0x124);
        if (!heights.Valid(3) || heights.count != 3 || !pages.Valid(32) ||
            (stride != 256 && stride != 320 && stride != 384) ||
            !charsIn.Valid(3*stride) || charsIn.count != 3*stride) return false;
        // The base, Cyrillic and Central European faces all keep ASCII in place.
        // Reject a replacement remap instead of drawing unrelated characters.
        if (At<int>(font,0x90)) {
            struct Pair { WORD code, index; int links[2]; };
            auto map = At<Array<Pair>>(font,0x54);
            if (!map.Valid(4096)) return false;
            bool present[128]{};
            for (int i = 0; i < map.count; ++i) {
                auto p = map.data[i];
                if (p.code < 128 && p.index == p.code) present[p.code] = true;
            }
            for (int c = 32; c < 127; ++c) if (!present[c]) return false;
        }
        constexpr float sizes[] = {480,720,1080};
        for (int p = 0; p < 3; ++p) {
            if (heights.data[p] != sizes[p]) return false;
            for (int i = 0; i < 95; ++i) {
                auto c = chars[p][i] = charsIn.data[p*stride+32+i];
                if (c.texture >= pages.count) return false;
                auto& texture = textures[c.texture];
                if (texture) continue;
                auto owner = pages.data[c.texture];
                if (!owner || ub::ClassOf(owner) != textureClass || At<void*>(owner,0x28) != font) return false;
                // Same FTexture2DResource and D3D9 RHI wrapper as SharpHUD.
                auto resource = At<void*>(owner,0xB4);
                if (!resource || At<uintptr_t>(resource,0) != 0x01C418A0 || At<void*>(resource,0x30) != owner) return false;
                auto handle = At<char*>(resource,0x14);
                if (!handle || At<uintptr_t>(handle-12,0) != 0x01DBF59C) return false;
                texture = At<IDirect3DTexture9*>(handle-4,0);
                if (!texture) return false;
                texture->AddRef();
            }
        }
        return true;
    }
    void Release() {
        for (auto& t : textures) if (t) { t->Release(); t = nullptr; }
        memset(chars,0,sizeof chars);
    }
    bool ReadPages(Page* pages) const {
        for (int t = 0; t < 32; ++t) if (auto texture = textures[t]) {
            D3DSURFACE_DESC q{};
            D3DLOCKED_RECT r{};
            if (FAILED(texture->GetLevelDesc(0,&q)) || q.Format != D3DFMT_DXT5 ||
                q.Pool != D3DPOOL_MANAGED || q.Width < 4 || q.Height < 4 || q.Width > 1024 || q.Height > 1024 ||
                FAILED(texture->LockRect(0,&r,nullptr,D3DLOCK_READONLY))) return false;
            bool ok = true;
            for (int p = 0; p < 3; ++p) for (int i = 0; i < 95; ++i) {
                Character c = chars[p][i];
                if (c.texture != t) continue;
                auto& g = pages[p].glyph[i];
                if (!i) g.w = std::clamp(c.w,1,64);
                else if (!Extract(g,c,r,q.Width,q.Height) && strchr(Required,i+32)) ok = false;
            }
            if (FAILED(texture->UnlockRect(0)) || !ok) return false;
        }
        return true;
    }
};

struct Sources {
    void* cls;
    void* faces[Families];
    static void Visit(void* obj, void* arg) {
        auto& s = *static_cast<Sources*>(arg);
        if (ub::ClassOf(obj) != s.cls) return;
        char path[160];
        ub::ObjectPath(obj,path,sizeof path);
        auto dot = strchr(path,'.');
        if (!dot || (_strnicmp(path,"UI_Fonts_Final.",15) && _strnicmp(path,"UI_Fonts_Final_",15))) return;
        const char* names[] = {"Helvetica_Large_Normal","Helvetica_Large_Bold","Helvetica_Headline_Light_Italic"};
        for (int i = 0; i < Families; ++i) if (!_stricmp(dot+1,names[i])) s.faces[i] = obj;
    }
};

Input input[Families];
bool Capture() {
    Sources s{ub::FindObject("Class","Engine.MultiFont"),{}};
    auto tex = ub::FindObject("Class","Engine.Texture2D");
    if (!tex || !s.cls || ub::FieldOffset(s.cls,"ResolutionTestTable") != 0x150 ||
        ub::FieldOffset(s.cls,"Characters") != 0x3C || ub::FieldOffset(s.cls,"Textures") != 0x48 ||
        ub::FieldOffset(s.cls,"NumCharacters") != 0x124 || ub::FieldOffset(tex,"Resource") != 0xB4) return false;
    ub::EachObject(Sources::Visit,&s);
    for (int i = 0; i < Families; ++i) if (!input[i].Take(s.faces[i],tex)) return false;
    return true;
}

Book book;
bool prepared, captured;
const Book* Get() {
    static bool read;
    if (!read) {
        read = true;
        bool ok = captured;
        for (int i = 0; i < Families; ++i) {
            if (ok) ok = input[i].ReadPages(book.pages[i]);
            input[i].Release();
        }
        book.available = ok;
        if (!ok) ub::Log("Overlay: Helvetica %s unavailable, using Segoe UI",captured ? "texture" : "font");
#ifndef UB_RELEASE
        else ub::Log("Overlay: loaded Helvetica from UI_Fonts_Final");
#endif
    }
    return &book;
}
void Prepare() {
    if (prepared) return;
    captured = Capture();
    if (!captured) for (auto& source : input) source.Release();
    prepared = true;
    current.store(Get,std::memory_order_release);
}
void Ready() { onEnable = Prepare; }
} // namespace
UB_MODULE(overlayStyle, "OverlayStyle", nullptr, Ready, nullptr, nullptr);
} // namespace panel::game
