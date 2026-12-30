// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
// Compare shader constants to two independent world-to-screen projections.
#include "game_image.h"
#include <d3d9.h>
#define TEMPORAL_TEST
#include "../src/render/temporal_aa.cpp"
#include "../src/render/temporal_inputs.h"
#include "../src/render/temporal_objects.h"
#include <cassert>
#include <cstdio>

using namespace temporal;
Camera Pose(float angle, float x, float y, float z, float aspect = 1.7777778f) {
    float c = std::cos(angle), s = std::sin(angle);
    Camera v{};
    v.p = {1,0,0,0, 0,aspect,0,0, .013f,-.005f,.999f,1, 0,0,-9.99f,0};
    v.v = {c,0,s,0, 0,1,0,0, -s,0,c,0, 0,0,0,1};
    v.eye = {x,y,z};
    v.w = 2560;
    v.h = 1440;
    v.scene = 1;
    v.pawn = 2;
    v.state = 3;
    return v;
}
struct Point { double x,y,z; };
Point Project(const Camera& v, Point world) {
    auto dot = [&](int i) {
        return (world.x-v.eye[0])*v.v[i]+(world.y-v.eye[1])*v.v[i+4]+(world.z-v.eye[2])*v.v[i+8];
    };
    return {(1+v.p[8]+v.p[0]*dot(0)/dot(2))*v.w/2, (1-v.p[9]-v.p[5]*dot(1)/dot(2))*v.h/2,
            v.p[10]+v.p[14]/dot(2)};
}

void Correspondence() {
    using namespace temporal::objects;
    // A burst can yield valid sections, duplicates or unsupported draws.
    // No shader queries, allocations or partial pose reuse after overflow.
    for (unsigned stride : {1u, 8u}) {
        Begin(false);
        for (unsigned k=0;k<6800;++k) {
            if (TakeProbe() && k%stride==0) ++now->n;
        }
        assert(rejectAll && !Pending());
        assert(probes==(stride==1 ? limit : probeLimit) && now->n<=limit);
        Finish(true);
        assert(!now->n && !last->n);
    }
    Begin(true);
    assert(!rejectAll && TakeProbe());
    ++now->n;
    assert(Pending());
    Finish(true);
    assert(last->n==1);
    Begin(false);
    assert(!last->n);
    static Picture old{};
    int a, b;
    Section s{};
    s.owner=&a;
    s.source=&b;
    s.stream.vb=reinterpret_cast<IDirect3DVertexBuffer9*>(&a);
    s.ib=reinterpret_cast<IDirect3DIndexBuffer9*>(&a);
    assert(!old.Find(s));
    old.list[old.n++]=s;
    assert(old.Find(s)==old.list);
    for (int k=0;k<14;++k) {
        auto t=s;
        switch (k) {
            case 0: t.owner=&b; break;
            case 1: t.source=&a; break;
            case 2: t.material=&a; break;
            case 3: ++t.group; break;
            case 4: ++t.first; break;
            case 5: ++t.triangles; break;
            case 6: ++t.min; break;
            case 7: ++t.vertices; break;
            case 8: t.ib=nullptr; break;
            case 9: ++t.stream.stride; break;
            case 10: ++t.stream.offset; break;
            case 11: t.gpu=true; break;
            case 12: t.ambiguous=true; break;
            case 13: t.stream.vb=nullptr; break;
        }
        assert(!old.Find(t));
    }
    old.list[old.n++]=s;
    assert(!old.Find(s)); // ambiguous previous picture
    old.n=1;
    old.list[0].cpu=s.cpu=true;
    old.list[0].serial=18;
    s.stream.vb=reinterpret_cast<IDirect3DVertexBuffer9*>(&b);
    s.serial=19;
    auto address=uintptr_t(&a);
    assert(!old.Find(s));
    Slot(address)={address,18};
    assert(old.Find(s)==old.list);
    ++Slot(address).serial; // DISCARD on the old pose
    assert(!old.Find(s));
    puts("Section, group, LOD, ambiguity and CPU upload generations passed.");
}

int main() {
    Correspondence();
    ub::TemporalInputs inputs;
    assert(inputs.bytes==sizeof(inputs) && inputs.version==1 && inputs.reset && !inputs.output);
    Camera cur = Pose(.1f, -27773, 1117, 7650), old = Pose(-.07f, -27786, 1118, 7645);
    old.p[0] = .96f;
    old.p[8] = -.03f;
    double largest = 0;
    unsigned n = 0;
    Offset sum{};
    for (unsigned count : {8u, 15u, 18u, 23u, 32u}) {
        for (unsigned i=0; i<count; ++i) {
            Offset j=Sample(i,false,count);
            assert(std::abs(j.x)<=.5f && std::abs(j.y)<=.5f);
            assert(Sample(i+count,false,count).x==j.x && Sample(i+count,false,count).y==j.y);
            for (unsigned k=0; k<i; ++k) assert(j.x!=Sample(k,false,count).x);
        }
    }
    for (unsigned i=0; i<16; ++i) {
        Offset j = Sample(i, false);
        sum.x+=j.x;
        sum.y+=j.y;
        Offset before = Sample((i+15)%16, false);
        assert(std::abs(j.x) < .5f && std::abs(j.y) < .5f);
        for (unsigned k=0; k<i; ++k) assert(j.x != Sample(k, false).x);
        assert(Sample(i+16,false).x == j.x && Sample(i+16,false).y == j.y);
        Matrix vp{1,0,0,0, 0,1,0,0, 0,0,1,1, 0,0,-10,0};
        Matrix m = Shift(vp,j,cur.w,cur.h);
        Matrix inverse{1,0,0,0, 0,1,0,0, 0,0,0,-.1f, 0,0,1,.1f};
        Matrix inv = ShiftInverse(inverse,j,cur.w,cur.h);
        for (int a=0;a<4;++a) for (int b=0;b<4;++b) {
            float x = 0;
            for (int k=0;k<4;++k) x += m[4*a+k]*inv[4*k+b];
            assert(std::abs(x-(a==b ? 1.f : 0.f)) < 1e-6f);
        }
        assert(std::abs(m[8]*1280-j.x)<1e-6 && std::abs(m[9]*720+j.y)<1e-6);
        for (int r=0;r<4;r++) for (int a=2;a<4;a++) assert(m[4*r+a]==vp[4*r+a]);
        for (int rate : {30,62,144,500,1000,2000}) {
            Camera prev = old;
            prev.eye[0] = cur.eye[0]-450.f/rate;
            auto map = Transform(cur,prev);
            // A moving triangle. PS inputs are perspective-correct using CURRENT
            // clip W even when the previous W and the projection differ.
            const Point points[]={{-27770,1107,7680},{-27788,1126,7724},{-27760,1081,7800}};
            double backX=0, backY=0, backW=0, weight=0;
            Point actual{};
            for (unsigned k=0; k<3; ++k) {
                Point p=points[k], q{p.x-500./rate,p.y+50.*k/rate,p.z+180.*k/rate};
                auto depth = [](const Camera& v, Point a) {
                    return (a.x-v.eye[0])*v.v[2]+(a.y-v.eye[1])*v.v[6]+(a.z-v.eye[2])*v.v[10];
                };
                double t=(k+1)/6./depth(cur,p), w=depth(prev,q);
                auto oldPixel=Project(prev,q);
                backX+=t*(oldPixel.x+before.x)*w;
                backY+=t*(oldPixel.y+before.y)*w;
                backW+=t*w;
                actual.x+=t*q.x;
                actual.y+=t*q.y;
                actual.z+=t*q.z;
                weight+=t;
            }
            auto back=Project(prev,{actual.x/weight,actual.y/weight,actual.z/weight});
            for (int axis=0; axis<2; ++axis) {
                double pixel=axis ? 720 : 1280;
                double rasterBack=(axis ? backY : backX)/backW;
                double motion=rasterBack-pixel+(axis ? j.y-before.y : j.x-before.x);
                double expected=(axis ? back.y : back.x)-(pixel-(axis ? j.y : j.x));
                assert(std::abs(motion-expected)<1e-5);
            }
            for (int z : {50,320,4600,96000}) for (int s=-4; s<=4; ++s) {
                Point p{cur.eye[0]+.13*s*z, cur.eye[1]-.09*s*z, cur.eye[2]+double(z)};
                auto a = Project(cur,p), b = Project(prev,p);
                float x = float(a.x+j.x), y = float(a.y+j.y);
                float u = (x-j.x)*2/cur.w-1, v = 1-(y-j.y)*2/cur.h;
                float depth = float(std::round(a.z*16777215.)/16777215.);
                float q = (depth-cur.p[10])/cur.p[14];
                auto dot = [&](int k) { return map[k]*u+map[k+1]*v+map[k+2]+map[k+3]*q; };
                double dx = (dot(0)/dot(8)-u)*cur.w/2, dy = (v-dot(4)/dot(8))*cur.h/2;
                largest = std::max(largest,std::hypot(dx-(b.x-a.x),dy-(b.y-a.y)));
                ++n;
            }
        }
    }
    assert(std::abs(sum.x)<1e-5f && std::abs(sum.y)<1e-5f);
    assert(largest < .002);
    assert(Continuous(cur,cur));
    for (int k=0; k<9; ++k) {
        auto v = cur;
        switch (k) {
            case 0: v.pawn++; break;
            case 1: v.state++; break;
            case 2: v.scene++; break;
            case 3: v.w++; break;
            case 4: v.eye[2]+=500; break;
            case 5: v.p[0]*=2; break;
            case 6: v.time=-.5f; break;
            case 7: v.v[10]=0; break;
            case 8: v.generation++; break;
        }
        assert(!Continuous(v,cur));
    }
    assert(Perspective(cur.p));
    cur.p[14]=10;
    assert(!Perspective(cur.p));
    printf("%u independent D24 point projections, max error %.7f px. Shift and cuts passed.\n",n,largest);

    // Exercise the same projection builder that the FOV module calls.
    game::Load();
    CHECK(!memcmp((void*)0x583880,"\xD9\x44\x24\x04\xF3\x0F\x10\x54\x24\x10",10));
    CHECK(!memcmp((void*)0xCE8221,"\xE8\x8A\xF8\xFF\xFF",5));
    CHECK(!memcmp((void*)0xCE5629,"\x8D\x86\x10\x01\x00\x00",6));
    CHECK(!memcmp((void*)0x1091251,"\x83\xB7\xC0\x04\x00\x00\x01",7));
    CHECK(!memcmp((void*)0x108AD90,"\x8B\x81\xC0\x04\x00\x00",6));
    CHECK(*(unsigned char*)0xCE7598==0xE8 && 0xCE759D+*(int*)0xCE7599==0xCD9DD0);
    CHECK(*(unsigned char*)0xCE7614==0xE8 && 0xCE7619+*(int*)0xCE7615==0xCD9DD0);
    CHECK(*(unsigned char*)0xCE0E61==0xE8 && 0xCE0E66+*(int*)0xCE0E62==0x105FEA0);
    using Build = Matrix*(__thiscall*)(Matrix*,float,float,float,float);
    for (float nearZ : {1.f,5.f,10.f}) for (float half : {.15f,.5f,.78539816f,1.2f}) {
        Matrix p{};
        CHECK(((Build)0x583880)(&p,half,16.f/9.f,1.f,nearZ) == &p);
        CHECK(Perspective(p) && p[10] == .999f);
        CHECK(std::abs(-p[14]/p[10]-nearZ)<1e-5);
        for (float z : {nearZ,100.f,1000.f,20000.f,120000.f}) {
            float d = std::round((p[10]+p[14]/z)*16777215.f)/16777215.f;
            CHECK(d >= 0 && d < p[10] && std::abs(p[14]/(d-p[10])/z-1) < .01f);
        }
    }
    puts("12 stock projections passed including zoom, depth round trip and infinite far plane");
}
