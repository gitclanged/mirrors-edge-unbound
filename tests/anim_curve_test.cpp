// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
// Call the real GetBoneAtom and the replacement with the same x86 stack. No game process.
#include "game_image.h"
#include "../src/rate/anim_curve.cpp"
#include <algorithm>

static void (*applySetting)(const char*);
namespace ub {
bool RegisterMenuSetting(const char* section, const char* key, void (*apply)(const char*)) {
    CHECK(!strcmp(section, "Rate") && !strcmp(key, "SmoothAnimation"));
    applySetting = apply;
    return true;
}
bool PatchCall(uintptr_t at, uintptr_t target, void* to, const char*) {
    CHECK(at == 0xD05238 && target == 0xD09400 && !memcmp((void*)at, "\xE8\xC3\x41\0\0", 5));
    game::Call(at, to);
    return true;
}
}

namespace {
GetBoneAtom ours;
struct Atom { float q[4], p[3], scale; };
struct Sequence {
    uint8_t seq[0xAC]{};
    Track tracks[74]{};
    uint8_t data[8192]{};
    Sequence(int format, int np, int nr) {
        At<float>(seq, 0x50) = std::max(np, nr) / 30.f;
        At<uint8_t>(seq, 0x89) = (uint8_t)format;
        At<Track*>(seq, 0xA4) = tracks;
        At<uint8_t*>(seq, 0xA8) = data;
        tracks[1] = {0, np, 12 * np, nr};
    }
    float Length() const { return At<float>(seq, 0x50); }
    Atom Read(GetBoneAtom fn, float t, int loop, int track = 1) {
        Atom a;
        fn(seq, a.q, track, t, loop, 0);
        CHECK(a.scale == 1);
        return a;
    }
    void Key(int i, float x, float y, float z, double angle) {
        const auto& h = tracks[1];
        if (i < h.np) {
            float pos[] = {x,y,z};
            memcpy(data + h.pos + 12*i, pos, sizeof pos);
        }
        if (i >= h.nr) return;
        double s = sin(angle / 2) * (cos(angle / 2) < 0 ? -1 : 1);
        float xyz[] = {float(0.36*s), float(0.48*s), float(0.8*s)};
        uint8_t* p = data + h.rot + (h.nr > 1 ? 24 : 0);
        int f = At<uint8_t>(seq, 0x89);
        if (h.nr == 1 || f == Float96) memcpy(p + 12*i, xyz, sizeof xyz);
        else if (f == Fixed48) {
            for (int j = 0; j < 3; ++j) ((uint16_t*)p)[3*i+j] = uint16_t(lround(xyz[j]*32767) + 32767);
        } else {
            auto pack = [&](int j, int bias) { return unsigned(lround(xyz[j]*bias) + bias); };
            ((unsigned*)p)[i] = (pack(0,1023)<<21) | (pack(1,1023)<<10) | pack(2,511);
        }
    }
};

void Keys(Sequence& seq, int n, int track = 1) {
    for (int loop : {0,1}) {
        int steps = n - !loop;
        for (int i = -1; i <= steps + 1; ++i) {
            float time = seq.Length() * i / steps;
            Atom a = seq.Read(Stock,time,loop,track), b = seq.Read(ours,time,loop,track);
            CHECK(!memcmp(&a,&b,sizeof a));
        }
    }
}

struct Vec { double x,y,z; };
double Change(Vec a, Vec b) {
    double x = a.x-b.x, y = a.y-b.y, z = a.z-b.z;
    return sqrt(x*x + y*y + z*z);
}
// Logarithm of the relative quaternion, in degrees. q and -q represent the same pose.
Vec Turn(const Atom& a, const Atom& b) {
    double x = a.q[0], y = a.q[1], z = a.q[2], w = a.q[3];
    const float* r = b.q;
    double i = w*r[0]-x*r[3]-y*r[2]+z*r[1], j = w*r[1]-y*r[3]-z*r[0]+x*r[2], k = w*r[2]-z*r[3]-x*r[1]+y*r[0];
    double d = x*r[0]+y*r[1]+z*r[2]+w*r[3], n = sqrt(i*i+j*j+k*k);
    double s = n ? 360/3.141592653589793 * atan2(n, fabs(d))/n : 0;
    if (d < 0) s = -s;
    return {i*s,j*s,k*s};
}
void Motion(Sequence& seq, const char* name, int track = 1, double rate = 1) {
    constexpr double dt = 0.002;     // pictures two milliseconds apart, including the seam
    const double step = dt*rate;
    double move[2]{}, turn[2]{};
    double offset = 0, angle = 0;
    for (int k : {0,1}) {
        GetBoneAtom fn = k ? ours : Stock;
        Atom prev = seq.Read(fn,float(seq.Length()-2*step),1,track);
        Vec dp{}, dq{};
        for (int j = -1; j*step < seq.Length(); ++j) {
            float t = float(j*step+(j < 0 ? seq.Length() : 0));
            Atom a = seq.Read(fn,t,1,track);
            CHECK(fabs(Dot(_mm_loadu_ps(a.q),_mm_loadu_ps(a.q))-1) < 1.e-5);
            if (k) {
                Atom b = seq.Read(Stock,t,1,track);
                offset = std::max(offset,Change({a.p[0],a.p[1],a.p[2]},{b.p[0],b.p[1],b.p[2]}));
                angle = std::max(angle,Change(Turn(a,b),{}));
            }
            Vec v{a.p[0]-prev.p[0],a.p[1]-prev.p[1],a.p[2]-prev.p[2]}, w = Turn(prev,a);
            if (j >= 0) {
                move[k] = std::max(move[k],Change(dp,v)/dt);
                turn[k] = std::max(turn[k],Change(dq,w)/dt);
            }
            prev = a; dp = v; dq = w;
        }
    }
    printf("%-16s peak delta v %.2f -> %.2f cm/s, turn %.2f -> %.2f deg/s\n",name,move[0],move[1],turn[0],turn[1]);
    printf("  peak difference from stock %.3f mm, %.3f degrees\n",10*offset,angle);
    CHECK(move[1] < move[0]*0.55 && turn[1] < turn[0]*0.55);
}

void Cycles(int f) {
    for (int run : {0,1}) {
        int n = run ? 20 : 30;
        Sequence seq(f,n,n);
        for (int i = 0; i < n; ++i) {
            double a = i*6.283185307179586/n;
            if (run) seq.Key(i,float(1.6*sin(a)),float(0.7*cos(2*a)),float(158+2*sin(2*a)+0.35*sin(4*a)),
                             0.35*sin(a)+0.18*cos(2*a)+0.04*sin(4*a));
            else seq.Key(i,float(8*sin(a)),0,0,0.9*sin(a));
        }
        Keys(seq,n);
        Motion(seq,run ? "run cycle" : "sine");
        Atom out;
        auto call = [&](GetBoneAtom fn) { fn(seq.seq,out.q,1,0.127f,1,0); };
        game::Compare(run ? "run (both moving)" : "sine (both moving)",30000,[&] { call(Stock); },[&] { call(ours); });
    }
}

void Holds(int f) {
    for (int np : {1,5}) for (int nr : {1,5}) {
        Sequence seq(f,np,nr);
        for (int i = 0; i < 5; ++i) seq.Key(i,3.25f+i,-1.2f,2,0.68+0.07*i);
        for (int j = 1; j < 40; ++j) {
            float t = seq.Length()*j/40;
            Atom a = seq.Read(Stock,t,1), b = seq.Read(ours,t,1);
            if (np == 1) CHECK(!memcmp(a.p,b.p,sizeof a.p));
            if (nr == 1) CHECK(!memcmp(a.q,b.q,sizeof a.q));
            applySetting("0");
            b = seq.Read(ours,t,1);
            CHECK(!memcmp(&a,&b,sizeof a));
            applySetting("1");
        }
    }

    Sequence seq(f,6,6);
    float x[] = {-1,1,1,41,41,42};
    for (int i = 0; i < 6; ++i) seq.Key(i,x[i],0,0,0.04*x[i]);
    Keys(seq,6);
    for (int j = 0; j <= 96; ++j) {
        float t = seq.Length()*(1+j/32.f)/5;
        Atom a = seq.Read(Stock,t,0), b = seq.Read(ours,t,0);
        CHECK(fabs(a.p[0]-b.p[0]) < 1.e-5 && Change(Turn(a,b),{}) < 0.0001);
        if (j % 32 == 0) CHECK(!memcmp(&a,&b,sizeof a));
        else if (j < 32 || j > 64) CHECK(b.p[0] == (j < 32 ? 1 : 41));
    }
    // A quaternion crossing the hemisphere boundary must keep turning through the short arc.
    for (int i = 0; i < 6; ++i) seq.Key(i,0,0,0,2.55+0.24*i);
    Keys(seq,6);
    for (int j = 1; j < 100; ++j) {
        float t = seq.Length()*j/100;
        Atom a = seq.Read(Stock,t,0), b = seq.Read(ours,t,0);
        CHECK(Change(Turn(a,b),{}) < 1);
    }
}

void Ends() {
    Sequence seq(Fixed48,4,1);
    for (int i = 0; i < 4; ++i) seq.Key(i,float(i*i),0,0,0);
    Keys(seq,4);
    auto mid = [&](int i, int loop) { return seq.Read(ours,seq.Length()*(i+0.5f)/(3+loop),loop).p[0]; };
    CHECK(fabs(mid(0,0)-0.375) < 1.e-5 && fabs(mid(2,0)-6.375) < 1.e-5);
    CHECK(fabs(mid(3,1)-4.625) < 1.e-5); // wrap 9 -> 0, slopes -2 and -3 (capped from -4)
    CHECK(fabs(mid(0,1)+0.125) < 1.e-5);
    seq.Key(0,0.9996f,0,0,0);
    CHECK(fabs(mid(1,0)-2) < 1.e-5);   // tiny previous step: m = 0, n = 4

    // A two-key loop reverses at each key. An open pair has one-sided slopes and stays linear.
    Sequence pair(Float96,2,1);
    pair.Key(0,0,0,0,0);
    pair.Key(1,1,0,0,0);
    CHECK(fabs(pair.Read(ours,pair.Length()/8,1).p[0]-0.15625) < 1.e-5);
    CHECK(fabs(pair.Read(ours,pair.Length()/4,0).p[0]-0.25) < 1.e-5);
    // A layout outside the cooked set takes the original path.
    Sequence mixed(Fixed48,5,3);
    for (int i = 0; i < 5; ++i) mixed.Key(i,float(i*i),0,0,0.1*i);
    Atom a = mixed.Read(Stock,0.05f,1), b = mixed.Read(ours,0.05f,1);
    CHECK(!memcmp(&a,&b,sizeof a));
}

// Optional local fixture. Offsets from the lab's upk.py, AnimSequence_192 in the unpacked first-person set.
// Read the track table and stream in place of embedding any asset in this test.
void RunFwd() {
    FILE* file = _wfopen((test_files::Lab() / L"runs/wf/_unpacked/AS_C1P_Unarmed.upk").c_str(), L"rb");
    if (!file) { puts("SKIP runfwd: unpacked first-person set unavailable"); return; }
    Sequence seq(Fixed48,20,20);
    int size;
    CHECK(!fseek(file,1444717,SEEK_SET) && fread(seq.seq+0x50,4,1,file)==1 && seq.Length()==20.f/30);
    CHECK(!fseek(file,1444805,SEEK_SET) && fread(&size,4,1,file)==1 && size==74*4);
    CHECK(fread(seq.tracks,sizeof seq.tracks,1,file)==1);
    CHECK(!fseek(file,1446001,SEEK_SET) && fread(&size,4,1,file)==1 && size==7752);
    CHECK(fread(seq.data,size,1,file)==1);
    fclose(file);
    for (int i = 1; i < 74; ++i) {
        const auto& h = seq.tracks[i];
        CHECK((h.np==1 || h.np==20) && (h.nr==1 || h.nr==20));
        CHECK(h.pos >= 0 && h.pos <= size - h.np*12 && h.rot >= 0 && h.rot <= size - (h.nr==1 ? 12 : 144));
        Keys(seq,20,i);
    }
    CHECK(seq.tracks[72].pos==7344 && seq.tracks[72].rot==7584);
    Motion(seq,"runfwd EyeJoint",72);
    Motion(seq,"runfwd at 1.4x",72,1.4);
    Atom out;
    int tick[2]{};
    auto pose = [&](int k, GetBoneAtom fn) {
        float t = (tick[k]++ % 317)/317.f * seq.Length();
        for (int i = 1; i < 74; ++i) fn(seq.seq,out.q,i,t,1,0);
    };
    game::Compare("runfwd pose (73 non-root calls)",4096,[&] { pose(0,Stock); },[&] { pose(1,ours); });
    auto six = [&](int k, GetBoneAtom fn) { for (int i = 0; i < 6; ++i) pose(k,fn); };
    game::Compare("six runfwd poses (438 non-root calls)",1024,[&] { six(0,Stock); },[&] { six(1,ours); });
}
}

int main() {
    game::Load();
    game::Jump(0x131172C,(void*)static_cast<double(*)(double)>(std::floor));
    CHECK(Early());
    Ready();
    CHECK(applySetting && smooth);
    ours = (GetBoneAtom)(0xD0523D + *(int32_t*)0xD05239);
    Ends();
    for (int f : {Fixed48,Fixed32,Float96}) {
        printf("rotation format %d\n",f);
        Holds(f);
        Cycles(f);
    }
    RunFwd();
    puts("animation curves passed");
}
