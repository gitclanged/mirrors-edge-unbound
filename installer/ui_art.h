#pragma once

#include "resource.h"
#include "util.h"

#include <objidl.h>
#pragma warning(push)
#pragma warning(disable : 4458)
#include <gdiplus.h>
#pragma warning(pop)

#include <algorithm>
#include <memory>

namespace ub_inst::art {

using namespace Gdiplus;

struct Artwork {
    struct Face {
        HANDLE handle{};
        PrivateFontCollection fonts;

        void Load(int id) {
            std::span<const uint8_t> bytes;
            if (!LoadEmbeddedResource(id, bytes)) return;
            DWORD count{};
            handle = AddFontMemResourceEx(const_cast<BYTE*>(bytes.data()), static_cast<DWORD>(bytes.size()), nullptr, &count);
            fonts.AddMemoryFont(bytes.data(), static_cast<int>(bytes.size()));
        }
        ~Face() { if (handle) RemoveFontMemResourceEx(handle); }
    };
    Face body, bold, menu, title;
    IStream* stream{};
    std::unique_ptr<Bitmap> city, background;
    bool panel{};

    void Load() {
        body.Load(IDR_REGULAR);
        bold.Load(IDR_BOLD);
        menu.Load(IDR_MENU);
        title.Load(IDR_TITLE);
        std::span<const uint8_t> bytes;
        if (!LoadEmbeddedResource(IDR_SKYLINE, bytes)) return;
        if (SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))) {
            stream->Write(bytes.data(), static_cast<ULONG>(bytes.size()), nullptr);
            stream->Seek({}, STREAM_SEEK_SET, nullptr);
            city.reset(Bitmap::FromStream(stream));
        }
    }

    ~Artwork() {
        city.reset();
        if (stream) stream->Release();
    }

    void Sky(Graphics& g, int w, int h, bool options) {
        if (!background || panel != options || background->GetWidth() != static_cast<UINT>(w) ||
            background->GetHeight() != static_cast<UINT>(h)) {
            background = std::make_unique<Bitmap>(w, h, PixelFormat32bppPARGB);
            panel = options;
            Graphics sky(background.get());
            sky.Clear(Color(190, 207, 255));
            sky.SetInterpolationMode(InterpolationModeHighQualityBicubic);
            sky.SetPixelOffsetMode(PixelOffsetModeHalf);
            ImageAttributes clamp;
            clamp.SetWrapMode(WrapModeTileFlipXY);
            if (city) sky.DrawImage(city.get(), Rect(0, 0, w, h), 0, 0, city->GetWidth(), city->GetHeight(),
                                    UnitPixel, &clamp);
            if (panel) {
                LinearGradientBrush dusk(Point(0, 0), Point(0, h), Color(194, 31, 25, 82), Color(5, 55, 60, 140));
                sky.FillRectangle(&dusk, 0, 0, w, h);
            }
        }
        g.DrawImage(background.get(), 0, 0, w, h);
    }
};

inline Color System(int index) {
    COLORREF value = GetSysColor(index);
    return Color(GetRValue(value), GetGValue(value), GetBValue(value));
}

struct Canvas {
    Graphics g;
    Artwork& art;
    bool contrast;
    Color paper{255, 255, 255}, ink{8, 32, 58}, blue{31, 95, 147}, red{230, 0, 0};
    Color selected{9, 16, 22}, selection{255, 255, 255};

    Canvas(HDC dc, Artwork& assets, int w, int h, bool panel, bool high)
        : g(dc), art(assets), contrast(high) {
        if (high) {
            ink = blue = paper = System(COLOR_WINDOWTEXT);
            red = System(COLOR_WINDOW);
            selected = System(COLOR_HIGHLIGHTTEXT);
            selection = System(COLOR_HIGHLIGHT);
            g.Clear(red);
        } else {
            art.Sky(g, w, h, panel);
        }
        g.ScaleTransform(w / 960.f, h / 600.f);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    }

    void Polygon(Color c, std::initializer_list<PointF> points) {
        SolidBrush brush(c);
        g.FillPolygon(&brush, points.begin(), static_cast<int>(points.size()));
    }

    void Fill(Color c, RectF r) {
        SolidBrush brush(c);
        g.FillRectangle(&brush, r);
    }

    void Frame(Color c, RectF r) {
        Pen pen(c, 1.f);
        g.DrawRectangle(&pen, r);
    }

    // Lay out capitals by the height of their ink, independent of the font's line spacing.
    enum Weight { Body, Bold, Slant, Light };
    void Caps(const std::wstring& text, Weight weight, float height, RectF bounds, Color color,
              StringAlignment align = StringAlignmentNear, bool offset = false) {
        const bool italic = weight == Slant || weight == Light;
        auto& face = weight == Light ? art.title : weight == Slant ? art.menu :
                     weight == Bold ? art.bold : art.body;
        FontFamily family;
        int found = 0;
        face.fonts.GetFamilies(1, &family, &found);
        int style = (italic ? FontStyleItalic : 0) | (weight == Slant || weight == Bold ? FontStyleBold : 0);
        FontFamily fallback(L"Arial");
        GraphicsPath path;
        path.AddString(text.c_str(), -1, found ? &family : &fallback, style, 100.f, PointF(),
                       StringFormat::GenericTypographic());
        RectF r;
        path.GetBounds(&r);
        if (r.Height <= 0 || r.Width <= 0) return;
        float sy = height / r.Height;
        float sx = std::min(sy * (italic ? .88f : 1.f), bounds.Width / r.Width);
        float x = bounds.X + (bounds.Width - sx * r.Width) * (align == StringAlignmentCenter ? .5f :
                                                              align == StringAlignmentFar ? 1.f : 0.f);
        float y = bounds.Y + (bounds.Height - height) / 2;
        float skew = italic ? -.085f * sy : 0.f;
        Matrix transform(sx, 0, skew, sy, x - r.X * sx - r.GetBottom() * skew, y - r.Y * sy);
        path.Transform(&transform);
        if (offset && !contrast) {
            auto state = g.Save();
            g.TranslateTransform(1.f, 1.6f);
            SolidBrush shade(Color(174, 20, 68, 104));
            g.FillPath(&shade, &path);
            g.Restore(state);
        }
        SolidBrush brush(color);
        g.FillPath(&brush, &path);
    }

    void Paragraph(const std::wstring& text, RectF r, float size = 18, bool right = false) {
        FontFamily family;
        int count = 0;
        art.body.fonts.GetFamilies(1, &family, &count);
        FontFamily fallback(L"Arial");
        StringFormat format(StringFormat::GenericTypographic());
        format.SetAlignment(right ? StringAlignmentFar : StringAlignmentNear);
        format.SetTrimming(StringTrimmingNone);
        SolidBrush brush(ink);
        for (;;) {
            Font font(count ? &family : &fallback, size, FontStyleRegular, UnitPixel);
            RectF used;
            g.MeasureString(text.c_str(), -1, &font, RectF(r.X, r.Y, r.Width, 2000), &format, &used);
            if (used.Height <= r.Height || size <= 13) {
                g.DrawString(text.c_str(), -1, &font, r, &format, &brush);
                break;
            }
            size -= .5f;
        }
    }

    void Slab(RectF bar) {
        if (contrast) {
            Fill(selection, bar);
            return;
        }
        Polygon(Color(40, 64, 111), {{597,-2}, {618,-2}, {614,293}, {617,602}, {597,602}});
        PointF outline[] = {{288,-2}, {613,-2}, {610,275}, {612,402}, {611,602},
                            {288,602}, {285,427}, {289,293}};
        GraphicsPath slab;
        slab.AddPolygon(outline, static_cast<INT>(std::size(outline)));
        SolidBrush brush(red);
        if (bar.Height > 0) g.ExcludeClip(bar);
        g.FillPath(&brush, &slab);
        if (bar.Height > 0) {
            g.SetClip(bar, CombineModeReplace);
            SolidBrush white(selection);
            g.FillPath(&white, &slab);
            g.ResetClip();
        }
    }

    void Panel() {
        if (!contrast) {
            LinearGradientBrush glass(Point(0, 123), Point(0, 515),
                                      Color(239, 241, 247, 255), Color(195, 203, 218, 238));
            g.FillRectangle(&glass, 104, 124, 752, 390);
        }
        Frame(paper, {104, 124, 752, 390});
    }

    void Arrow(float x, float y, bool left, Color c) {
        float d = left ? -1.f : 1.f;
        Polygon(c, {{x-12*d,y-1.3f}, {x+3*d,y-1.3f}, {x-4*d,y-7}, {x+2*d,y-7},
                    {x+12*d,y}, {x+2*d,y+7}, {x-4*d,y+7}, {x+3*d,y+1.3f}, {x-12*d,y+1.3f}});
    }

    void Button(const std::wstring& text, RectF r, bool active, bool pressed) {
        float x = r.X, y = r.Y, end = r.GetRight(), bottom = r.GetBottom();
        bool reverse = pressed || (contrast && active);
        Color fg = reverse ? (contrast ? selected : red) : paper;
        Polygon(reverse ? selection : red, {{x,y+.6f}, {end-.6f,y}, {end,bottom-1.6f}, {x+.4f,bottom}});
        if (contrast) Frame(paper, r);
        Caps(text, Body, 13.f, {x+6, y-1, r.Width-12, r.Height}, fg, StringAlignmentCenter);
        if (active && !contrast) Fill(fg, {x+6, bottom-4, r.Width-12, 1});
    }
};

} // namespace ub_inst::art
