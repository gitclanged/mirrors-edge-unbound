// link: user32.lib gdi32.lib
// All glyphs and DXT blocks here are invented. No game data or graphics driver.
#include "../src/ui/overlay_style.cpp"
#include "../src/ui/counter.cpp"
#include <cassert>
#include <vector>

namespace ub {
int fallbacks;
void Log(const char* format,...) { if (strstr(format,"Segoe UI")) ++fallbacks; }
void* FindObject(const char*,const char*) { return nullptr; }
int FieldOffset(void*,const char*) { return -1; }
void EachObject(void (*)(void*,void*),void*) {}
}

namespace g = panel::game;
static void Compression() {
    BYTE b[16] = {210,0};
    for (int i = 0; i < 16; ++i) {
        unsigned k = (i%8) << (3*i%8);
        b[2+3*i/8] |= BYTE(k);
        b[3+3*i/8] |= BYTE(k>>8);
    }
    for (int mode = 0; mode < 2; ++mode) {
        const BYTE expected[][8] = {{210,0,180,150,120,90,60,30},{0,210,42,84,126,168,0,255}};
        for (unsigned i = 0; i < 16; ++i) assert(g::Alpha(b,i%4,i/4) == expected[mode][i%8]);
        std::swap(b[0],b[1]);
    }
    BYTE blocks[96]{};
    for (int i = 0; i < 4; ++i) blocks[i/2*48+i%2*16] = BYTE(20+i);
    D3DLOCKED_RECT lock{48,blocks};
    g::Glyph glyph;
    assert(g::Extract(glyph,{3,3,2,2,0,1},lock,8,8));
    for (int i = 0; i < 4; ++i) assert(glyph.mask[i] == i+20);
    for (g::Character bad : {g::Character{3,7,2,2}, {-1,0,3,3}, {INT_MAX,2,3,4}, {0,0,INT_MAX,1}, {0,0,1,0}})
        assert(!g::Extract(glyph,bad,lock,8,8));
    lock.Pitch = 31;
    assert(!g::Extract(glyph,{1,1,2,2},lock,8,8));
}

static void Synthetic(g::Book& book) {
    book.available = true;
    for (auto& family : book.pages) for (int p = 0; p < 3; ++p) {
        int h = (p+1)*10;
        for (int i = 0; i < 95; ++i) {
            auto& glyph = family[p].glyph[i];
            glyph.h = i == '.'-32 ? 3 : h;
            glyph.w = i == '1'-32 ? 2 : h*2/3;
            glyph.offset = h-glyph.h;
            if (!i) continue;
            glyph.mask.reset(new BYTE[glyph.h*glyph.w]);
            std::fill_n(glyph.mask.get(),glyph.h*glyph.w,BYTE(255));
        }
    }
    assert(book.Pick(g::Bold,10).Height() == 10);
    assert(book.Pick(g::Regular,11).Height() == 20);
    assert(book.Pick(g::Headline,5000).Height() == 30);
    g::Font f;
    assert(f.Make(28,book));
    assert(f.Width("1111") == f.Width("8200"));
    int top = 28;
    f.Print(0,0,".",[&](int,int y,BYTE){ top = std::min(top,y); });
    assert(top >= 16 && top < 28);
}

static void Layout(const g::Book& book) {
    for (int h : {720,1080,1440,2160,4320}) {
        int w = h*16/9;
        panel::Atlas a{};
        assert(a.MakeGame(w,h,true,"UNBOUND",true,true,"FRAME TIMES",book,D3DFMT_A8R8G8B8));
        assert(a.bytes == 4 && a.l.x == (w-a.l.w)/2);
        for (auto& face : a.face) {
            assert(face.Width("1024") == face.Width("8888"));
            assert(face.Width(panel::Glyphs) <= a.stride);
        }
        panel::Reading r{1041, .96, 890, 642, 9.87, 62, 17};
        panel::Numbers n;
        n.Format(r);
        for (int i = 0; i < panel::Fields; ++i) {
            auto& f = a.face[a.Fit(i,n.value[i])];
            assert(f.Width(n.value[i]) <= a.l.field[i].right-a.l.field[i].left);
        }
        int stride = a.l.w+7;
        std::vector<unsigned> pixels(stride*a.l.h,0);
        for (int j = 0; j < a.l.h; j += 13)
            a.Compose(pixels.data()+j*stride,stride*4,j,std::min(a.l.h,j+13),n,r);
        for (int j = 0; j < a.l.h; ++j) {
            assert(pixels[j*stride+a.l.w] == 0);
            for (int x = 0; x < a.l.w; ++x) assert((pixels[j*stride+x]>>24) == 255);
        }
        assert(std::find(pixels.begin(),pixels.end(),g::Red) != pixels.end());
        if (h == 1080) for (auto fmt : {D3DFMT_A16B16G16R16F,D3DFMT_A2B10G10R10,D3DFMT_A2R10G10B10}) {
            panel::Atlas other{};
            assert(other.MakeGame(w,h,true,"UNBOUND",true,true,"FRAME TIMES",book,fmt));
            int pitch = stride*other.bytes;
            std::vector<BYTE> packed(pitch*a.l.h,0xAA);
            other.Compose(packed.data(),pitch,0,a.l.h,n,r);
            for (int y = 0; y < a.l.h; ++y) for (int x = 0; x < a.l.w; ++x) {
                auto color = panel::Pack(fmt,pixels[y*stride+x]);
                assert(!memcmp(packed.data()+y*pitch+x*other.bytes,&color,other.bytes));
            }
            g::OpaquePanel bar{{pitch,packed.data()},a.l.w,a.l.h,fmt};
            bar.Clear();
            g::Font label;
            assert(label.Make(22,book));
            bar.Text(label,-1,0,"Enter save");
            auto paper = panel::Pack(fmt,g::Paper);
            assert(!memcmp(packed.data()+pitch*30,&paper,other.bytes));
            for (int y = 0; y < a.l.h; ++y) assert(packed[y*pitch+a.l.w*other.bytes] == 0xAA);
        }
        int cap = h/40, pad = cap/2;
        CompactCache compact;
        compact.width = 4*(cap*5/9+cap/6)+2*(pad/2);
        compact.height = pad+cap+cap*7/10+pad-pad/2;
        int count = compact.width*compact.height;
        compact.mask.reset(new BYTE[count*2]);
        assert(compact.large.Make(MulDiv(cap,100,61),book,g::Regular));
        assert(compact.lowFont.Make(MulDiv(cap*6/10,100,61),book));
        pixels.assign(count+1,0x12345678);
        compact.Compose(pixels.data(),compact.width,cap,1098,999);
        assert(pixels.back() == 0x12345678 && !(pixels.front()>>24));
        assert(std::find(pixels.begin(),pixels.end(),0xFFFFFFFFu) != pixels.end());
    }
}

int main() {
    Compression();
    g::Ready();
    g::Enable();
    assert(!g::Typeface().available);
    Layout(g::Typeface());
    g::Enable();
    assert(!g::Typeface().available && ub::fallbacks == 1);
    g::Book synthetic;
    Synthetic(synthetic);
    Layout(synthetic);
    puts("Overlay style: alpha, bounds, page selection, fallback, compact and detailed panels passed");
}
