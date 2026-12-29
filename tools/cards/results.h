// The static end card and the comparison use the live atlas font, colours and 1440p units.
#pragma once
#include "flight.h"

namespace panel {
struct Canvas {
    int scale, w, h;
    HDC dc;
    HBITMAP bitmap;
    HGDIOBJ old;
    unsigned* pixels = nullptr;

    Canvas(int width, int height, int factor) : scale(factor), w(width * factor), h(height * factor) {
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
        dc = CreateCompatibleDC(nullptr);
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, (void**)&pixels, nullptr, 0);
        if (!dc || !bitmap) throw std::runtime_error("Cannot create card bitmap");
        old = SelectObject(dc, bitmap);
        SetBkMode(dc, TRANSPARENT);
        std::fill_n(pixels, w*h, Background);
        std::fill_n(pixels, w*4*scale, Accent);
    }
    ~Canvas() { SelectObject(dc, old); DeleteObject(bitmap); DeleteDC(dc); }

    void Rule(int x, int y, int width, int height) {
        for (int i = y*scale; i < (y+height)*scale; ++i)
            std::fill_n(pixels + i*w + x*scale, width*scale, 0x334658u);
    }
    void Text(const std::string& s, int x, int y, int width, int height, int size, unsigned rgb, UINT align = DT_CENTER) {
        RECT box{x*scale, y*scale, (x+width)*scale, (y+height)*scale};
        SetTextColor(dc, RGB(rgb >> 16, rgb >> 8, rgb));
        for (; size >= 10; --size) {
            HFONT f = Atlas::Font(size*scale);
            HGDIOBJ prev = SelectObject(dc, f);
            SIZE extent{};
            GetTextExtentPoint32A(dc, s.c_str(), (int)s.size(), &extent);
            bool fits = extent.cx <= width*scale && extent.cy <= height*scale;
            if (fits) DrawTextA(dc, s.c_str(), -1, &box, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | align);
            SelectObject(dc, prev);
            DeleteObject(f);
            if (fits) return;
        }
        throw std::runtime_error("Text too long for card: " + s);
    }

    static std::string Number(double v, int precision = 0) {
        char b[64];
        snprintf(b, sizeof b, "%.*f", precision, v);
        return b;
    }
    void End(const Result& r, const std::string& note) {
        Rule(230, 54, 2, 132);
        Rule(20, 198, 620, 2);
        Rule(330, 220, 2, 72);
        Text(r.title, 20, 8, 448, 34, 29, Accent, DT_LEFT);
        Text("FLIGHT RESULTS", 480, 8, 160, 34, 23, Muted, DT_RIGHT);
        Text(Number(r.fps), 10, 44, 214, 114, 114, Accent);
        Text("AVERAGE FPS", 10, 158, 214, 32, 27, Accent);
        auto metric = [&](int x, int y, int width, std::string value, const char* label) {
            Text(value, x, y, width, 48, 48, White);
            Text(label, x, y+48, width, 24, 23, Muted);
        };
        metric(240, 46, 190, Number(r.low), "1% LOW");
        metric(434, 46, 216, Number(r.rare), "0.1% LOW");
        metric(240, 118, 190, Number(1000 / r.fps, 2), "FRAME TIME (ms)");
        metric(434, 118, 216, Number(r.slowest, 2), "SLOWEST FRAME (ms)");
        metric(20, 220, 310, std::to_string(r.frames), "FRAMES");
        metric(332, 220, 308, Number(r.seconds, 2), "FLIGHT TIME (s)");
        Text(note, 20, 322, 620, 36, 26, White);
        GdiFlush();
    }

    void Comparison(const std::vector<Result>& results, const std::string& note) {
        constexpr int x[] = {20, 414, 548, 678, 808, 966, 1100, 1230};
        const char* labels[] = {"VERSION", "AVG FPS", "1% LOW", "0.1% LOW", "SLOWEST (ms)", "FRAMES", "TIME (s)"};
        int bottom = 106 + 76 * (int)results.size();
        for (int y = 106; y <= bottom; y += 76) Rule(20, y, 1210, 2);
        Text("FLIGHT RESULTS", 20, 12, 1210, 46, 38, Accent, DT_LEFT);
        for (int i = 0; i < 7; ++i)
            Text(labels[i], x[i], 62, x[i+1]-x[i], 38, 23, Muted, i ? DT_CENTER : DT_LEFT);
        int y = 106;
        for (auto& r : results) {
            std::string values[] = {r.title, Number(r.fps), Number(r.low), Number(r.rare),
                                    Number(r.slowest, 2), std::to_string(r.frames), Number(r.seconds, 2)};
            for (int i = 0; i < 7; ++i)
                Text(values[i], x[i], y, x[i+1]-x[i]-(!i ? 14 : 0), 76, i ? 39 : 28,
                     i == 1 ? Accent : White, i ? DT_CENTER : DT_LEFT);
            y += 76;
        }
        Text(note, 20, bottom+6, 1210, 42, 26, White);
        GdiFlush();
    }
};
} // namespace panel
