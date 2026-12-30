// The overlays share one set of masks. No UE objects or device handles survive extraction.
#pragma once
#include "../core/core.h"
#include <d3d9.h>
#include <algorithm>
#include <cmath>
#include <bit>
#include <cstring>
#include <memory>

namespace panel {
// Same normalized RGB as ColorFill. FP16 goes through the renderer's paper-white mapping once.
inline unsigned Half(unsigned c) {
    if (!c) return 0;
    unsigned bits = std::bit_cast<unsigned>(c / 255.0f);
    return (bits - (112u << 23) + 0xFFF + ((bits >> 13) & 1)) >> 13;
}
inline int PixelSize(D3DFORMAT f) {
    switch (f) {
    case D3DFMT_X8R8G8B8: case D3DFMT_A8R8G8B8:
    case D3DFMT_A2B10G10R10: case D3DFMT_A2R10G10B10: return 4;
    case D3DFMT_A16B16G16R16F: return 8;
    default: return 0;
    }
}
inline uint64_t Pack(D3DFORMAT f, unsigned rgb) {
    unsigned r = rgb >> 16 & 255, g = rgb >> 8 & 255, b = rgb & 255;
    if (f == D3DFMT_A16B16G16R16F)
        return 0x3C00000000000000ull | (uint64_t(Half(b)) << 32) | (Half(g) << 16) | Half(r);
    if (f == D3DFMT_A2B10G10R10 || f == D3DFMT_A2R10G10B10) {
        auto ten = [](unsigned v) { return (v * 1023 + 127) / 255; };
        if (f == D3DFMT_A2B10G10R10) std::swap(r, b);
        return 0xC0000000u | ten(r) << 20 | ten(g) << 10 | ten(b);
    }
    return rgb | 0xFF000000u;
}

} // namespace panel

namespace panel::game {
constexpr unsigned Blend(unsigned bg, unsigned fg, int ink) {
    unsigned rgb = 0;
    for (int bit : {0,8,16,24}) {
        int a = (bg >> bit) & 255, b = (fg >> bit) & 255;
        rgb |= unsigned((a*(255-ink)+b*ink+127)/255) << bit;
    }
    return rgb;
}

// Bake the Options tints over a light sheet. HUD detail must never bleed through.
constexpr unsigned Paper = Blend(0xFFFFFFFF,0xFFE5EFFF,225), Strip = Blend(Paper,0xFFF4F9FF,245),
                   Plot = Blend(Paper,0xFFF4F9FF,235), Blue = 0xFF03477A, Steel = 0xFF2A6492,
                   Red = 0xFFE40303, Navy = 0xFF03102A, Rule = 0xFF91AECE, Fill = 0xFF9CBBD5;
constexpr unsigned Shadow = 0x1F415B; // time trial timer, before adding coverage

enum Family { Regular, Bold, Headline, Families };
struct Glyph {
    int w{}, h{}, offset{};
    std::unique_ptr<BYTE[]> mask;
};
struct Page {
    Glyph glyph[96];
    int Height() const { return glyph['0'-32].h; }
};
struct Book {
    Page pages[Families][3];
    bool available{};
    const Page& Pick(Family face, int cap) const {
        const auto& p = pages[face];
        return cap <= p[0].Height() ? p[0] : cap <= p[1].Height() ? p[1] : p[2];
    }
};

// Standalone tools can use Segoe UI without loading the engine.
using Read = const Book* (*)();
inline std::atomic<Read> current{};
inline const Book& Typeface() {
    auto get = current.load(std::memory_order_acquire);
    static const Book fallback{};
    return get ? *get() : fallback;
}
inline void (*onEnable)(); // game thread only
inline void Enable() { if (onEnable) onEnable(); }

inline HFONT Segoe(int h, Family family = Bold) {
    return CreateFontA(h, 0, 0, 0, family == Bold ? FW_BOLD : family == Headline ? FW_LIGHT : FW_NORMAL,
                       family == Headline, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       ANTIALIASED_QUALITY, DEFAULT_PITCH, "Segoe UI");
}

// Rasterise at atlas creation only. Source rectangles are tight, with a separate
// vertical offset. Centre the cap line, leaving room for descenders. Keep the
// digit cell fixed even when the ink for a '1' is much narrower.
struct Font {
    int height{}, advance[96]{};
    std::unique_ptr<BYTE[]> ink;

    bool Make(int size, const Book& book, Family family = Bold, const char* subset = nullptr) {
        height = size;
        if (size < 1 || size > 1024) return false;
        int stride = 96 * size;
        ink.reset(new(std::nothrow) BYTE[stride*height]());
        if (!ink) return false;
        if (!book.available) return System(size, family);
        int cap = std::max(1, int(size * .61 + .5));
        const Page& p = book.Pick(family, cap);
        float scale = float(cap)/p.Height();
        int digit = 0;
        for (int i = '0'; i <= '9'; ++i) digit = std::max(digit, p.glyph[i-32].w);
        int gap = std::max(1, int(cap * .075f + .5f));
        for (int i = 0; i < 95; ++i) {
            if (subset && !strchr(subset, i+32)) continue;
            const auto& g = p.glyph[i];
            int cell = (i >= '0'-32 && i <= '9'-32) ? digit : g.w;
            int step = advance[i] = std::clamp(int(cell*scale+.5f)+gap,1,size);
            if (!g.mask) continue;
            int width = std::clamp(int(g.w*scale+.5f),1,step);
            int top = (size-cap)/2 + int(std::round((g.offset-p.glyph['0'-32].offset)*scale));
            int rows = std::max(1,int(g.h*scale+.5f));
            // The largest digits exceed even the last authored size. Smooth
            // the source staircase before narrowing the edge back to a pixel.
            auto sample = [&](float x, float y) {
                x = std::clamp(x,0.f,float(g.w-1));
                y = std::clamp(y,0.f,float(g.h-1));
                int l = int(x), r = std::min(l+1,g.w-1), t = int(y), b = std::min(t+1,g.h-1);
                auto line = [&](int j) {
                    auto a = g.mask.get()+j*g.w;
                    return a[l]+(a[r]-a[l])*(x-l);
                };
                return line(t)+(line(b)-line(t))*(y-t);
            };
            for (int j = std::max(0,-top); j < std::min(rows,size-top); ++j) {
                BYTE* out = ink.get()+((top+j)*96+i)*size+(step-width)/2;
                float y = (j+.5f)*g.h/rows-.5f;
                for (int k = 0; k < width; ++k) {
                    float x = (k+.5f)*g.w/width-.5f;
                    float a = sample(x,y);
                    float contrast = 1.14f;
                    if (scale > 1.4f) {
                        a = (4*a+sample(x-.8f,y)+sample(x+.8f,y)+sample(x,y-.8f)+sample(x,y+.8f))*.125f;
                        contrast = std::min(scale*1.32f,5.f);
                    } else if (scale < .9f) {
                        // Preserve fine diagonals and the decimal point on reduction.
                        float d = .25f/scale;
                        a = (sample(x-d,y-d)+sample(x+d,y-d)+sample(x-d,y+d)+sample(x+d,y+d))*.25f;
                    }
                    out[k] = BYTE(std::clamp((a-128)*contrast+128.5f,0.f,255.f));
                }
            }
        }
        return true;
    }
    bool System(int size, Family family) {
        int stride = 96 * size;
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER),stride,-height,1,32,BI_RGB};
        unsigned* bits{};
        auto dc = CreateCompatibleDC(nullptr);
        if (!dc) return false;
        auto font = Segoe(size,family);
        auto bmp = CreateDIBSection(dc,&info,DIB_RGB_COLORS,(void**)&bits,nullptr,0);
        if (font && bmp) {
            auto old = SelectObject(dc,bmp), prev = SelectObject(dc,font);
            SetTextColor(dc,RGB(255,255,255));
            SetBkColor(dc,0);
            memset(bits,0,stride*size*4);
            for (int i = 0; i < 96; ++i) {
                char c = char(i+32);
                SIZE extent{};
                GetTextExtentPoint32A(dc,&c,1,&extent);
                advance[i] = std::clamp(int(extent.cx),1,height);
                TextOutA(dc,i*size,0,&c,1);
            }
            GdiFlush();
            for (int i = 0; i < stride*size; ++i) ink[i] = BYTE(bits[i]);
            SelectObject(dc,prev);
            SelectObject(dc,old);
        }
        if (bmp) DeleteObject(bmp);
        if (font) DeleteObject(font);
        DeleteDC(dc);
        return font && bmp;
    }
    int Width(const char* text) const {
        int w = 0;
        for (; *text; ++text) if (unsigned(*text-32) < 96) w += advance[*text-32];
        return w;
    }
    template<class Pixel>
    void Print(int x, int y, const char* text, Pixel pixel) const {
        for (; *text; ++text) {
            int k = *text-32;
            if (unsigned(k) >= 96) continue;
            for (int j = 0; j < height; ++j) {
                const BYTE* src = ink.get()+(j*96+k)*height;
                for (int i = 0; i < advance[k]; ++i) if (src[i]) pixel(x+i,y+j,src[i]);
            }
            x += advance[k];
        }
    }
};

// A locked upload surface. Paint a solid panel and clipped text on a known flat background.
struct OpaquePanel {
    D3DLOCKED_RECT lock;
    int width, height;
    D3DFORMAT format;

    void Clear(unsigned color = Paper) const {
        auto packed = Pack(format,color);
        for (int y = 0; y < height; ++y) {
            auto row = static_cast<BYTE*>(lock.pBits)+y*lock.Pitch;
            if (PixelSize(format) == 8) std::fill_n(reinterpret_cast<uint64_t*>(row),width,packed);
            else std::fill_n(reinterpret_cast<unsigned*>(row),width,unsigned(packed));
        }
    }
    void Text(const Font& font, int x, int y, const char* text, unsigned color = Blue, unsigned bg = Paper) const {
        int bytes = PixelSize(format);
        font.Print(x,y,text,[&](int col,int line,BYTE a) {
            if (unsigned(col) >= unsigned(width) || unsigned(line) >= unsigned(height)) return;
            auto packed = Pack(format,Blend(bg,color,a));
            memcpy(static_cast<BYTE*>(lock.pBits)+line*lock.Pitch+col*bytes,&packed,bytes);
        });
    }
};
} // namespace panel::game
