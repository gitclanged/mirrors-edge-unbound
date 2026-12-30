// The detailed counter. All times between pictures are measured just before Present.
#pragma once
#include "../core/core.h"
#include "overlay_style.h"
#include <d3d9.h>
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <memory>
#include <type_traits>

namespace panel {
constexpr int Samples = 256;
constexpr int MinWidth = 220; // supports 640 x 480 (scale = 480 / 1440 -> w = 220)
struct Reading {
    double fps, frame, low, rare, slowest, steps;
    int pieces;
    float graph[Samples]; // milliseconds, newest on the right
};

// Worst whole 1% or 0.1% of intervals, at least one. Rearranging the copy leaves the graph in order.
inline double Low(float* a, int n, int divisor) {
    int k = std::max(1, n / divisor);
    // Only a few winners. A small heap avoids partitioning the entire ten-second list.
    std::partial_sort(a, a + k, a + n, std::greater<float>());
    double sum = 0;
    for (int i = 0; i < k; ++i) sum += a[i];
    return 1000 * k / sum;
}

struct History {
    static constexpr int Capacity = 65536;
    float ms[Capacity], scratch[Capacity];
    int next, count, frames;
    unsigned ticks;
    double last, since;

    void Start(double now, unsigned tick) {
        next = count = frames = 0;
        last = since = now;
        ticks = tick;
    }

    bool Sample(double now, unsigned tick, int pieces, Reading& out) {
        if (now <= last) return false;
        ms[next] = (float)((now - last) * 1000);
        next = (next + 1) % Capacity;
        count = std::min(count + 1, Capacity);
        last = now;
        ++frames;
        double duration = now - since;
        if (duration < .25) return false;
        out.frame = 1000 * duration / frames;
        out.fps = frames / duration;
        out.steps = (tick - ticks) / duration;
        out.pieces = pieces;
        since = now;
        ticks = tick;
        frames = 0;

        auto ago = [&](int i) { return ms[(next + Capacity - 1 - i) % Capacity]; };
        for (int i = 0; i < Samples; ++i) out.graph[Samples - 1 - i] = i < count ? ago(i) : 0;
        double elapsed = 0;
        int n = 0;
        out.slowest = 0;
        auto collect = [&](double window) {
            while (n < count && elapsed < window) {
                float t = ago(n);
                scratch[n++] = t;
                elapsed += t;
                if (t > out.slowest) out.slowest = t;
            }
            return n < Capacity || elapsed >= window;
        };
        // During warm-up use available history. Never silently shorten a window on buffer overflow.
        out.low = collect(2000) ? Low(scratch, n, 100) : -1;
        if (collect(10000)) out.rare = Low(scratch, n, 1000);
        else out.rare = out.slowest = -1;
        return true;
    }
};

enum Field { Fps, Low1, Low01, Frame, Slowest, Steps, Multiple, Pieces, Fields };
struct Numbers {
    char value[Fields][32];
    void Format(const Reading& r) {
        // Always use the atlas decimal point, even under a decimal-comma locale.
        auto put = [&](Field f, double v, int precision = 0) {
            char* p = value[f];
            if (f == Multiple) *p++ = '(';
            auto result = std::to_chars(p, value[f] + sizeof value[f] - 3, v, std::chars_format::fixed, precision);
            if (!std::isfinite(v) || v < 0 || result.ec != std::errc{}) { strcpy_s(value[f], "--"); return; }
            p = result.ptr;
            if (f == Multiple) { *p++ = 'x'; *p++ = ')'; }
            *p = 0;
        };
        put(Fps, r.fps);
        put(Low1, r.low);
        put(Low01, r.rare);
        put(Frame, r.frame, 2);
        put(Slowest, r.slowest, 2);
        put(Steps, r.steps);
        put(Multiple, r.steps * ub::kStockDt, 1);
        put(Pieces, r.pieces);
    }
};

enum Label { Title, Picture, Rate, One, Tenth, Mean, Worst, Engine, Debris, Reference, Note, Labels };
struct Layout {
    int w, h, x, y;
    RECT field[Fields], label[Labels], plot, rules[4];

    // wide: the title is long and gets a line of its own.
    void Set(int width, int height, bool center, bool title, bool wide = false, bool note = false) {
        double scale = std::min(height / 1440., width / 700.);
        auto px = [&](int v) { return int(v * scale + .5); };
        const int down = wide ? 30 : 0;
        auto box = [&](int a, int b, int c, int d) -> RECT { return {px(a), px(b + down), px(c), px(d + down)}; };
        w = 2 * px(330); h = px(332 + down + (note ? 34 : 0)); y = px(16);
        x = center ? (width - w) / 2 : width - w - y;
        label[Title] = box(20, 8 - down, wide ? 640 : title ? 365 : 20, wide ? 38 - down : 42);
        label[Picture] = box(title && !wide ? 375 : 20, 8, 640, 42);
        field[Fps] = box(10, 44, 224, 158);
        label[Rate] = box(10, 158, 224, 190);
        field[Low1] = box(240, 46, 430, 94);
        field[Low01] = box(434, 46, 650, 94);
        label[One] = box(240, 94, 430, 118);
        label[Tenth] = box(434, 94, 650, 118);
        field[Frame] = box(240, 118, 430, 166);
        field[Slowest] = box(434, 118, 650, 166);
        label[Mean] = box(240, 166, 430, 190);
        label[Worst] = box(434, 166, 650, 190);
        label[Engine] = box(20, 206, 260, 248);
        field[Steps] = box(262, 206, 354, 248);
        field[Multiple] = box(354, 206, 460, 248);
        label[Debris] = box(484, 206, 558, 248);
        field[Pieces] = box(558, 206, 648, 248);
        plot = box(20, 258, 560, 316);
        label[Reference] = box(562, 266, 650, 308);
        label[Note] = note ? box(20, 322, 640, 358) : RECT{};
        rules[0] = {0, 0, w, std::max(1, px(4))};
        rules[1] = {px(230), px(54 + down), std::max(px(232), px(230) + 1), px(186 + down)};
        rules[2] = {px(20), px(198 + down), px(640), std::max(px(200 + down), px(198 + down) + 1)};
        rules[3] = {px(470), px(214 + down), std::max(px(472), px(470) + 1), px(240 + down)};
    }
};

constexpr unsigned Background = 0x101721, White = 0xF5F9FF, Muted = 0xB8CADA, Accent = 0x42E5EA;
constexpr char Glyphs[] = "0123456789.-()x";
enum Style { Hero, WideRate, Normal, Small, Ratio, Tiny, Styles };
struct Face {
    int top, height, advance[sizeof Glyphs];
    int Width(const char* text) const {
        int w = 0;
        while (*text) w += advance[strchr(Glyphs, *text++) - Glyphs];
        return w;
    }
};

// One top-down DIB contains the fixed background, then one strip of glyphs per style.
// GDI is only used on creation or a display change. No font or bitmap files needed.
struct Atlas {
    Layout l;
    Face face[Styles];
    int stride, bytes;
    std::unique_ptr<unsigned char[]> data;
    uint64_t trace, fill;

    static HFONT Font(int h) {
        return game::Segoe(h);
    }

    bool MakeGame(int width, int height, bool center, const char* title, bool vulkan,
                  bool pieces, const char* note, const game::Book& book, D3DFORMAT format) {
        l.Set(width,height,center,*title != 0,false,*note != 0);
        bytes = PixelSize(format);
        if (!bytes || l.w < MinWidth) return false;
        auto px = [&](int n) { return MulDiv(n,l.w,660); };
        // Retain the existing threshold for moving a custom title to its own line.
        HDC dc = CreateCompatibleDC(nullptr);
        if (!dc) return false;
        HFONT f = Font(px(29));
        HGDIOBJ old = SelectObject(dc,f);
        SIZE extent{};
        GetTextExtentPoint32A(dc,title,int(strlen(title)),&extent);
        SelectObject(dc,old);
        DeleteObject(f);
        DeleteDC(dc);
        if (extent.cx > l.label[Title].right-l.label[Title].left) l.Set(width,height,center,true,true,*note != 0);
        int rows = SizeFaces();
        stride = px(960);
        data.reset(new(std::nothrow) unsigned char[stride * rows * bytes]());
        if (!data || !GameAtlas(book,width,height,title,29,vulkan,pieces,note)) return false;
        // Expand backwards once, before we publish the atlas. Cached bands are plain copies.
        if (format != D3DFMT_A8R8G8B8 && format != D3DFMT_X8R8G8B8) {
            for (int i = rows*stride-1; i >= 0; --i) {
                auto packed = Pack(format,reinterpret_cast<unsigned*>(data.get())[i]);
                memcpy(data.get()+i*bytes,&packed,bytes);
            }
        }
        trace = Pack(format,game::Blue);
        fill = Pack(format,game::Fill);
        return true;
    }

    int SizeFaces() {
        int rows = l.h;
        const int sizes[] = {114,72,48,42,32,22};
        for (int i = 0; i < Styles; ++i) {
            face[i].top = rows;
            rows += face[i].height = MulDiv(sizes[i],l.w,660);
        }
        return rows;
    }

    // Original GDI cards for tools/cards and its tests only.
    bool Make(int width, int height, bool center, const char* title, bool vulkan, D3DFORMAT format,
              bool pieces = true, const char* note = "", const char* cardHeader = nullptr) {
        l.Set(width, height, center, *title != 0, false, *note != 0);
        bytes = PixelSize(format);
        if (!bytes || l.w < MinWidth) return false;
        auto px = [&](int n) { return MulDiv(n, l.w, 660); };
        auto length = [&](const char* text, int size) {
            HDC dc = CreateCompatibleDC(nullptr); HFONT f = Font(px(size)); HGDIOBJ old = SelectObject(dc, f); SIZE s{};
            GetTextExtentPoint32A(dc, text, (int)strlen(text), &s); SelectObject(dc, old); DeleteObject(f); DeleteDC(dc); return s.cx;
        };
        int titleSize = 29;
        if (cardHeader) {
            // Editor cards keep the same geometry for every title, regardless of export scale.
            l.label[Title].right = px(470);
            l.label[Picture].left = px(480);
            while (titleSize > 10 && length(title, titleSize) > px(448)) --titleSize;
            if (length(title, titleSize) > px(448)) return false;
        } else if (length(title, titleSize) > l.label[Title].right - l.label[Title].left) {
            l.Set(width, height, center, true, true, *note != 0);
            while (titleSize > 14 && length(title, titleSize) > l.label[Title].right - l.label[Title].left) --titleSize;
        }
        int rows = SizeFaces();
        stride = px(900);
        data.reset(new(std::nothrow) unsigned char[stride * rows * bytes]);
        if (!data) return false;
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), stride, -rows, 1, 32, BI_RGB};
        unsigned* dib = nullptr;
        HDC dc = CreateCompatibleDC(nullptr);
        if (!dc) return false;
        HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, (void**)&dib, nullptr, 0);
        if (!bitmap) { DeleteDC(dc); return false; }
        HGDIOBJ old = SelectObject(dc, bitmap);
        std::fill_n(dib, stride * rows, Background);
        for (int y = l.plot.top; y < l.plot.bottom; ++y) {
            bool line = y == (l.plot.top + l.plot.bottom) / 2;
            std::fill(dib + y * stride + l.plot.left, dib + y * stride + l.plot.right, line ? 0x698699u : 0x192635u);
        }
        for (int i = 0; i < (pieces ? 4 : 3); ++i) {
            RECT r = l.rules[i];
            for (int y = r.top; y < r.bottom; ++y)
                std::fill(dib + y * stride + r.left, dib + y * stride + r.right, i ? 0x334658u : Accent);
        }
        SetBkMode(dc, TRANSPARENT);
        auto color = [&](unsigned rgb) { SetTextColor(dc, RGB(rgb >> 16, rgb >> 8, rgb)); };
        auto caption = [&](Label which, const char* text, int size = 23, unsigned rgb = Muted, UINT align = DT_CENTER) {
            RECT r = l.label[which];
            HFONT f = Font(px(size));
            HGDIOBJ prev = SelectObject(dc, f);
            color(rgb);
            DrawTextA(dc, text, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS | align);
            SelectObject(dc, prev);
            DeleteObject(f);
        };
        char picture[64];
        snprintf(picture, sizeof picture, "%d x %d    /    %s", width, height, vulkan ? "Vulkan" : "Direct3D");
        if (*title) caption(Title, title, titleSize, Accent, DT_LEFT);
        caption(Picture, cardHeader ? cardHeader : picture, 23, Muted, *title ? DT_RIGHT : DT_CENTER);
        caption(Rate, "FPS", 32, Accent);
        caption(One, "1% LOW   /   2s");
        caption(Tenth, "0.1% LOW   /   10s");
        caption(Mean, "FRAME TIME (ms)");
        caption(Worst, "SLOWEST FRAME (ms) / 10s", 21);
        caption(Engine, "GAME STEPS PER SECOND", 23, Muted, DT_LEFT);
        if (pieces) caption(Debris, "PIECES");
        caption(Reference, "16 ms");
        if (*note) {
            int size = 26;
            while (size > 16 && length(note, size) > px(618)) --size;
            caption(Note, note, size, White);
        }
        bool fits = true;
        for (int i = 0; i < Styles && fits; ++i) {
            Face& a = face[i];
            HFONT f = Font(a.height);
            HGDIOBJ prev = SelectObject(dc, f);
            color(i == Hero || i == WideRate || i == Ratio ? Accent : White);
            SIZE digit{};
            GetTextExtentPoint32A(dc, "0", 1, &digit);
            int x = 0;
            for (int k = 0; Glyphs[k]; ++k) {
                SIZE size{};
                GetTextExtentPoint32A(dc, Glyphs + k, 1, &size);
                int step = a.advance[k] = k < 10 ? digit.cx : size.cx;
                if (x + std::max<int>(step, size.cx) > stride) { fits = false; break; }
                TextOutA(dc, x + (step - size.cx) / 2, a.top, Glyphs + k, 1);
                x += step;
            }
            if (x > stride) fits = false;
            SelectObject(dc, prev);
            DeleteObject(f);
        }
        if (!fits) {
            SelectObject(dc, old);
            DeleteObject(bitmap);
            DeleteDC(dc);
            return false;
        }
        GdiFlush();
        auto convert = [&](auto* dest) {
            using Pixel = std::remove_pointer_t<decltype(dest)>;
            Pixel background = Pixel(Pack(format, Background));
            for (int i = 0; i < stride * rows; ++i)
                dest[i] = dib[i] == Background ? background : Pixel(Pack(format, dib[i]));
        };
        if (bytes == 8) convert((uint64_t*)data.get());
        else convert((unsigned*)data.get());
        SelectObject(dc, old);
        DeleteObject(bitmap);
        DeleteDC(dc);
        trace = Pack(format, Accent); fill = Pack(format, 0x1C656F);
        return true;
    }

    bool GameAtlas(const game::Book& book, int width, int height, const char* title, int titleSize,
                   bool vulkan, bool pieces, const char* note) {
        auto px = [&](int n) { return MulDiv(n,l.w,660); };
        auto row = [&](int y) { return reinterpret_cast<unsigned*>(data.get()) + y*stride; };
        auto box = [&](RECT b, unsigned c) {
            for (int y = b.top; y < b.bottom; ++y) std::fill(row(y)+b.left,row(y)+b.right,c);
        };
        box({0,0,l.w,l.h},game::Paper);
        box({0,0,l.w,l.label[Picture].bottom+px(2)},game::Strip);
        for (int i = 1; i < (pieces ? 4 : 3); ++i) box(l.rules[i],game::Rule);
        box(l.plot,game::Plot);
        LONG mid = (l.plot.top+l.plot.bottom)/2;
        box({l.plot.left,mid,l.plot.right,mid+1},game::Rule);
        game::Font font;
        auto print = [&](int x, int y, const char* text, unsigned rgb) {
            font.Print(x,y,text,[&](int col, int line, BYTE a) {
                auto& dst = row(line)[col];
                dst = game::Blend(dst,rgb,a);
            });
        };
        bool ok = true;
        auto caption = [&](Label which, const char* text, int size = 22, unsigned rgb = game::Steel,
                           UINT align = DT_CENTER, game::Family family = game::Regular) {
            RECT r = l.label[which];
            int span = r.right-r.left;
            // Retain GDI handling of custom headings outside the ASCII readout.
            if (std::any_of(text,text+strlen(text),[](unsigned char c){ return c < 32 || c > 126; })) {
                BITMAPINFO info{};
                info.bmiHeader = {sizeof(BITMAPINFOHEADER),span,r.top-r.bottom,1,32,BI_RGB};
                unsigned* bits{};
                HDC dc = CreateCompatibleDC(nullptr);
                HBITMAP bmp = CreateDIBSection(dc,&info,DIB_RGB_COLORS,(void**)&bits,nullptr,0);
                HFONT f = game::Segoe(px(size),family);
                if (dc && bmp && f) {
                    auto old = SelectObject(dc,bmp), prev = SelectObject(dc,f);
                    RECT b{0,0,span,r.bottom-r.top};
                    PatBlt(dc,0,0,span,b.bottom,BLACKNESS);
                    SetBkMode(dc,TRANSPARENT);
                    SetTextColor(dc,RGB(255,255,255));
                    DrawTextA(dc,text,-1,&b,align|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
                    GdiFlush();
                    for (int y = 0; y < b.bottom; ++y) for (int x = 0; x < span; ++x) {
                        auto& dst = row(y+r.top)[x+r.left];
                        dst = game::Blend(dst,rgb,bits[y*span+x]&255);
                    }
                    SelectObject(dc,prev);
                    SelectObject(dc,old);
                }
                if (f) DeleteObject(f);
                if (bmp) DeleteObject(bmp);
                if (dc) DeleteDC(dc);
                return;
            }
            int h = std::min<int>(px(size),r.bottom-r.top);
            for (;;) {
                if (!font.Make(h,book,family,text)) { ok = false; return; }
                if (font.Width(text) <= span || h <= px(14)) break;
                --h;
            }
            char shortened[260];
            if (font.Width(text) > span) {
                if (!font.Make(h,book,family)) { ok = false; return; }
                strncpy_s(shortened,text,_TRUNCATE);
                int n = int(strlen(shortened));
                if (n > int(sizeof shortened) - 4) shortened[n = int(sizeof shortened) - 4] = 0;
                while (n && font.Width(shortened)+font.Width("...") > span) shortened[--n] = 0;
                strcat_s(shortened,"...");
                text = shortened;
            }
            int gap = span-font.Width(text);
            print(r.left+(align == DT_LEFT ? 0 : align == DT_RIGHT ? gap : gap/2),
                  (r.top+r.bottom-h)/2,text,rgb);
        };
        char picture[64];
        snprintf(picture,sizeof picture,"%d x %d    /    %s",width,height,vulkan ? "Vulkan" : "Direct3D");
        if (*title) caption(Title,title,titleSize,game::Blue,DT_LEFT,game::Headline);
        caption(Picture,picture,24,game::Blue,*title ? DT_RIGHT : DT_CENTER,*title ? game::Regular : game::Headline);
        caption(Rate,"FPS",30,game::Red,DT_CENTER,game::Bold);
        caption(One,"1% LOW   /   2s");
        caption(Tenth,"0.1% LOW   /   10s");
        caption(Mean,"FRAME TIME (ms)");
        caption(Worst,"SLOWEST FRAME (ms) / 10s",20);
        caption(Engine,"GAME STEPS PER SECOND",22,game::Steel,DT_LEFT);
        if (pieces) caption(Debris,"PIECES");
        caption(Reference,"16 ms");
        if (*note) caption(Note,note,26,game::Blue);
        for (int i = 0; i < Styles; ++i) {
            Face& a = face[i];
            if (!font.Make(a.height,book,game::Bold,Glyphs)) return false;
            int x = 0;
            for (int k = 0; Glyphs[k]; ++k) {
                a.advance[k] = font.advance[Glyphs[k]-32];
                x += a.advance[k];
            }
            if (x > stride) return false;
            box({0,a.top,x,a.top+a.height},game::Paper);
            print(0,a.top,Glyphs,i == Hero || i == WideRate ? game::Red : game::Blue);
        }
        return ok;
    }

    Style Fit(int field, const char* text) const {
        auto fits = [&](Style style) { return face[style].Width(text) <= l.field[field].right - l.field[field].left; };
        if (field == Fps && fits(Hero)) return Hero;
        if (field == Fps && fits(WideRate)) return WideRate;
        if (field < Steps && fits(Normal)) return Normal;
        if (field != Multiple && fits(Small)) return Small;
        if (fits(Ratio)) return Ratio;
        return Tiny;
    }

    // Compose a horizontal band. The destination points at its first row, with the driver's pitch.
    template<class Pixel>
    void Draw(void* dst, int pitch, int top, int bottom, const Numbers& numbers, const Reading& r) const {
        auto row = [&](int y) { return (Pixel*)((unsigned char*)dst + (y - top) * pitch); };
        auto src = [&](int y) { return (const Pixel*)data.get() + y * stride; };
        for (int y = top; y < bottom; ++y) memcpy(row(y), src(y), l.w * sizeof(Pixel));
        for (int i = 0; i < Fields; ++i) {
            const RECT& b = l.field[i];
            if (b.bottom <= top || b.top >= bottom) continue;
            const char* text = numbers.value[i];
            const Face& a = face[Fit(i, text)];
            if (a.Width(text) > b.right - b.left) text = "--";
            int x = (b.left + b.right - a.Width(text)) / 2;
            int y0 = (b.top + b.bottom - a.height) / 2;
            int begin = std::max<int>(top, std::max<int>(y0, b.top));
            int end = std::min<int>(bottom, std::min<int>(y0 + a.height, b.bottom));
            while (*text) {
                int k = int(strchr(Glyphs, *text++) - Glyphs);
                int offset = 0;
                for (int j = 0; j < k; ++j) offset += a.advance[j];
                for (int y = begin; y < end; ++y)
                    memcpy(row(y) + x, src(a.top + y - y0) + offset, a.advance[k] * sizeof(Pixel));
                x += a.advance[k];
            }
        }
        RECT g = l.plot;
        int first = std::max<int>(top, g.top), end = std::min<int>(bottom, g.bottom);
        if (first >= end) return;
        // Fixed 0..32 ms, 16 ms reference line in the background.
        int w = g.right - g.left, h = g.bottom - g.top, thickness = std::max(1, h / 22);
        for (int i = 0; i < Samples; ++i) {
            if (!r.graph[i]) continue;
            int x = g.left + i * w / Samples;
            int right = g.left + (i + 1) * w / Samples;
            int y0 = g.bottom - std::max(thickness, int(std::min(r.graph[i], 32.f) * h / 32 + .5f));
            // The bar is only one to four pixels wide at standard resolutions.
            auto bar = [&](int from, int to, Pixel c) {
                for (int y = from; y < to; ++y) {
                    Pixel* p = row(y);
                    if (x < right) p[x] = c;
                    if (x + 1 < right) p[x + 1] = c;
                    if (x + 2 < right) p[x + 2] = c;
                    if (x + 3 < right) p[x + 3] = c;
                    for (int j = x + 4; j < right; ++j) p[j] = c;
                }
            };
            bar(std::max(first, y0), std::min(end, y0 + thickness), Pixel(trace));
            bar(std::max(first, y0 + thickness), end, Pixel(fill));
        }
    }
    void Compose(void* dst, int pitch, int top, int bottom, const Numbers& n, const Reading& r) const {
        if (bytes == 8) Draw<uint64_t>(dst, pitch, top, bottom, n, r);
        else Draw<unsigned>(dst, pitch, top, bottom, n, r);
    }
};
} // namespace panel
