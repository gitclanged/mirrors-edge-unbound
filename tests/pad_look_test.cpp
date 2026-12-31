// Pure synthetic reports and polls. No engine, clock, DLL or device.
#include "../src/input/pad_motion.h"
#include "../src/input/pad_buttons.h"
#include "../src/input/controller.h"
#include <cstdio>

namespace {
using namespace ub::pad;
using namespace ub::dualsense;
int failures;
#define CHECK(x) do { if (!(x)) { ++failures; std::printf("FAIL %d %s\n", __LINE__, #x); } } while (0)
bool Near(double a, double b, double tolerance = .00002) { return std::abs(a-b) <= tolerance; }

void Swipes() {
    for (int hz : {30,62,125,250,500,1000,2000}) for (int fps : {62,144,250,500,1000}) {
        Look sum;
        TouchTrack track;
        Spread game;
        TouchPoint points[2]{{true,1,0,1000},{}};
        track.Update(sum,points,false,0);
        game.Poll(5,1,sum,false,0);
        int report = 1;
        double x = 0, y = 0;
        for (int frame = 1; frame <= fps + fps/10; ++frame) {
            while (report <= hz && report*fps <= frame*hz) {
                // The same straight diagonal (3:4:5) at every sample rate.
                const int step = 320*report/hz;
                points[0].x = uint16_t(step*4);
                points[0].y = uint16_t(1000-step*3);
                track.Update(sum,points,false,double(report)/hz);
                ++sum.reports;
                ++report;
            }
            auto m = game.Poll(5,1,sum,false,double(frame)/fps);
            x += m.touchX;
            y += m.touchY;
        }
        CHECK(Near(x,Delta(sum.touchX,0),1e-10) && Near(y,Delta(sum.touchY,0),1e-10));
        CHECK(Near(x,1584*.8/1920,.00066) && Near(y,1584*.6/1920,.000495));
    }

    TouchTrack track;
    Look sum;
    TouchPoint a{true,7,100,400}, b{true,8,1700,20};
    auto send = [&](double t, TouchPoint first, TouchPoint second = {}, bool click = false) {
        TouchPoint points[]{first,second};
        track.Update(sum,points,click,t);
    };
    send(0,a);
    a.x = 115; send(.01,a,b);
    a.x = 116; send(.02,b,a);
    CHECK(!sum.touchX && !sum.touchY);
    a.x = 146; send(.03,b,a);
    CHECK(Near(Delta(sum.touchX,0),30./1920));
    const auto before = sum.touchX;
    send(.04,b); // other finger stays down
    b.x = 1690; send(.05,b);
    send(.06,{}); // lift and reuse the same id across the pad
    b.x = 0; send(.07,b);
    b.x = 16; send(.08,b);
    CHECK(sum.touchX == before && !sum.touchY);
    b.x = 116; send(.09,b);
    CHECK(Near(Delta(sum.touchX,before),100./1920));
    const auto held = sum.touchX;
    send(.1,a,b,true);
    b.x = 1800; send(.12,b,{},true);
    send(.14,b);
    b.x = 0; send(.199,b);
    b.x = 800; send(.201,b);
    b.x = 815; send(.21,b);
    CHECK(sum.touchX == held && !sum.touchY);
    b.x = 700; send(.22,b);
    CHECK(Near(Delta(sum.touchX,held),-84./1920) && sum.clicks == 1);
}

void Timing() {
    Spread s;
    Look a{0xfffffff0u,5,0xfffffff0u,5,0xffffffffu};
    CHECK(!s.Poll(5,1,a,false,0).Any());
    double rest = 0;
    Add(a.touchX, rest, .25);
    Add(a.touchY, rest, -.25);
    Add(a.yaw, rest, 1);
    Add(a.pitch, rest, -1);
    ++a.reports;
    CHECK(!s.Poll(5,1,s.last,false,.002).Any());
    auto m = s.Poll(5,1,a,false,.004);
    CHECK(m.yaw == .5 && m.pitch == -.5 && m.touchX == .125 && m.touchY == -.125);
    m = s.Poll(5,1,a,false,.006);
    CHECK(m.yaw == .5 && m.pitch == -.5 && m.touchX == .125 && m.touchY == -.125);
    for (int i = 4; i < 504; ++i) {
        if (!(i%2)) { ++a.reports; Add(a.yaw,rest,1); }
        CHECK(Near(s.Poll(5,1,a,false,i*.002).yaw,.5,1e-10));
    }
    CHECK(!s.Poll(5,1,a,false,1.008).Any());
    s = {};
    s.Poll(5,1,a,false,0);
    for (int i = 1; i <= 62; ++i) {
        a.reports += 4;
        Add(a.yaw,rest,2);
        CHECK(s.Poll(5,1,a,false,i/62.).yaw == 2);
    }
    auto change = [&] { Add(a.touchX,rest,.5); ++a.reports; return a; };
    CHECK(!s.Poll(5,1,change(),false,1.11).Any());
    for (double gap : {.099,.1,.101}) { // a pause this long drops what came in meanwhile
        Spread p;
        p.Poll(5,1,a,false,0);
        CHECK(p.Poll(5,1,change(),false,gap).Any() == (gap < .1));
    }
    CHECK(!s.Poll(6,1,change(),false,1.12).Any());
    CHECK(!s.Poll(6,2,change(),false,1.13).Any());
    CHECK(!s.Poll(6,2,a,false,1.14).Any());
    CHECK(Near(s.Poll(6,2,change(),false,1.145).touchX,1./6));
    CHECK(!s.Poll(6,2,change(),true,1.15).Any()); // click cancels outstanding touch
    CHECK(!s.Poll(6,2,a,false,1.16).Any());
    ++a.clicks; // pressed and released between two polls
    CHECK(!s.Poll(6,2,change(),false,1.165).Any());
    CHECK(Near(s.Poll(6,2,change(),false,1.17).touchX,.5,1e-10));
    // Burst, early report, late report, sub-ms polls and drain.
    s = {};
    s.Poll(5,1,a,false,0);
    double total = 0;
    for (double t : {.00025,.0005,.00075,.03,.03025,.031,.05,.052})
        total += s.Poll(5,1,change(),false,t).touchX;
    total += s.Poll(5,1,a,false,.08).touchX;
    CHECK(Near(total,4,1e-12));
}

void Rotations() {
    for (int degrees : {0,45,80}) for (int hz : {30,62,250,1000,2000}) {
        const double tilt = degrees * .017453292519943295;
        Vector up{0,std::cos(tilt),std::sin(tilt)};
        for (double speed : {-90.,90.}) {
            Gyro gyro;
            Look sum;
            for (int i = 0; i <= hz; ++i)
                gyro.Update(sum,up*(-speed),up,uint32_t(3000000ull*i/hz));
            CHECK(Near(Delta(sum.yaw,0),speed) && !sum.pitch);
            gyro = {};
            sum = {};
            for (int i = 0; i <= hz; ++i)
                gyro.Update(sum,{speed,0,0},up,uint32_t(3000000ull*i/hz));
            CHECK(!sum.yaw && Near(Delta(sum.pitch,0),speed));
        }
    }
    Gyro g;
    Look sum;
    constexpr uint32_t start = 0xfffffff0u;
    g.Update(sum,{40,-50,0},{},start);
    CHECK(!sum.yaw && !sum.pitch);
    g.Update(sum,{40,-50,0},{},start+30000u);
    CHECK(Near(Delta(sum.yaw,0),.5) && Near(Delta(sum.pitch,0),.4));
    const auto before = sum;
    g.Update(sum,{40,-50,0},{},start+180001u);
    g.Update(sum,{40,-50,0},{},start+180001u);
    CHECK(sum.yaw == before.yaw && sum.pitch == before.pitch);
    g.Update(sum,{40,-50,0},{0,1,0},start+330001u);
    CHECK(Near(Delta(sum.yaw,before.yaw),2.5));
    g = {};
    sum = {};
    const Vector up{0,1,0};
    g.Update(sum,{},{0,1,0},0);
    g.Update(sum,{0,-10,-20},up,3000);
    CHECK(Near(Delta(sum.yaw,0),.0141)); // player-space gain below the speed cap
    for (int i = 2; i < 5000; ++i) {
        double noise = (i%2 ? -.04 : .04);
        g.Update(sum,{.16+noise,-.24,.08},{0,1,noise*.02},3000*i);
        if (i == 3900) CHECK(!g.bias.x && !g.bias.y);
        if (i == 4100) CHECK(Near(g.bias.x,.16,.001));
    }
    CHECK(Near(g.bias.x,.16,.001) && Near(g.bias.y,-.24,.001) && Near(g.bias.z,.08,.001));
    const auto rested = sum;
    for (int i = 5000; i < 6000; ++i) g.Update(sum,{.16,-.24,.08},up,3000*i);
    CHECK(Near(Delta(sum.yaw,rested.yaw),0,.001) && Near(Delta(sum.pitch,rested.pitch),0,.001));
    for (double speed : {.5,1.,2.5,3.,20.}) {
        g = {}; sum = {};
        for (int i = 0; i <= 5000; ++i) g.Update(sum,{0,-speed,0},up,3000*i);
        CHECK(!g.bias.y && Near(Delta(sum.yaw,0),speed*5));
    }
    // Without a factory calibration more may be learned, but never by default.
    for (bool wide : {false,true}) {
        g = {};
        if (wide) g.offset = 3;
        for (int i = 0; i < 2000; ++i) {
            g.Update(sum,{.5,-1.5,0},up,12000*i);
            if (i == 900) CHECK(!g.bias.y); // 3.6 seconds could still be a hand
        }
        CHECK(Near(g.bias.y,wide ? -1.5 : 0,.01));
    }
    // Settled first, then a slow and perfectly even turn, then rest again: the turn counts and nothing creeps back.
    for (bool wide : {false,true}) {
        g = {};
        if (wide) g.offset = 3;
        uint32_t t = 0;
        auto hold = [&](Vector rate, int samples) { for (int i = 0; i < samples; ++i) g.Update(sum,rate,up,t += 12000); };
        hold({0,.2,0},3000);
        CHECK(Near(g.bias.y,.2,.001));
        const auto from = sum;
        hold({0,.2-.7,0},1250); // 5 s at .7 deg/s to the right
        CHECK(Near(Delta(sum.yaw,from.yaw),3.5,.01));
        const auto to = sum;
        hold({0,.2,0},1250);
        CHECK(Near(Delta(sum.yaw,to.yaw),0,.01));
        // Warmth moves the reading slowly. It is followed.
        for (int i = 0; i < 30; ++i) hold({0,.2+.01*i,0},250);
        CHECK(Near(g.bias.y,.49,.04));
    }
    // Sensor noise well above the limits of the smoothed values does not hide a rest.
    for (int ticks : {3000,12000,48000}) {
        g = {};
        uint32_t seed = 1;
        auto noise = [&](double size) { seed = seed*1664525u + 1013904223u; return ((seed >> 16)/32767.5 - 1) * size; };
        for (int i = 0; i < 3000000/ticks*12; ++i)
            g.Update(sum,{.2+noise(.3),-.25+noise(.3),noise(.3)},{noise(.006),1+noise(.006),noise(.006)},uint32_t(ticks)*i);
        CHECK(Near(g.bias.x,.2,.06) && Near(g.bias.y,-.25,.06));
    }
    // Too much about the vertical for a quick correction does not hold up the other axes, and a long rest corrects it too.
    g = {}; sum = {};
    for (int i = 0; i < 2900; ++i) {
        g.Update(sum,{.5,.6,0},up,12000*i);
        if (i == 1100) CHECK(Near(g.bias.x,.5,.001) && !g.bias.y);
    }
    CHECK(Near(g.bias.y,.6,.001));
    // Held at a slant of 20 degrees, a fast look up must not reverse a slow turn to the right.
    g = {}; sum = {};
    for (int i = 0; i <= 250; ++i) g.Update(sum,{90,-.5,0},{.3420201433,.9396926208,0},12000*i);
    CHECK(Near(Delta(sum.pitch,0),90) && Delta(sum.yaw,0) > .3 && Delta(sum.yaw,0) < .5001);
    for (int variation = 0; variation < 3; ++variation) {
        g = {};
        for (int i = 0; i < 1500; ++i) {
            // Too fast, a hand that trembles, a hand that sways.
            const double t = i*.004*6.283185307179586;
            g.Update(sum,{variation == 0 ? 3. : .2, 0, variation == 1 ? std::sin(t*8) : 0},
                     {0,1,variation == 2 ? std::sin(t*2)*.01 : 0},12000*i);
        }
        CHECK(!g.bias.x);
    }
}

void Put(uint8_t* p, int n) { p[0] = uint8_t(n); p[1] = uint8_t(uint16_t(n) >> 8); }
void Sensors() {
    uint8_t feature[41]{5};
    for (int i = 0; i < 3; ++i) {
        Put(feature+1+2*i, 10+i);
        Put(feature+7+4*i, 10000);
        Put(feature+9+4*i, -10000);
        Put(feature+23+4*i, 7900);
        Put(feature+25+4*i, -8100);
    }
    Put(feature+19,500); Put(feature+21,500);
    Calibration c;
    CHECK(c.Decode(feature,sizeof feature));
    CHECK(Near(c.gyro[1].scale,.05) && c.gyro[2].bias == 12);
    CHECK(Near(c.accel[2].scale,1./8000) && c.accel[0].bias == -100);
    for (bool bt : {false,true}) {
        uint8_t bytes[78]{};
        bytes[0] = bt ? 0x31 : 1;
        auto* p = bytes+(bt ? 2 : 1);
        Put(p+15,810); Put(p+17,-989); Put(p+19,12);
        Put(p+21,-100); Put(p+23,7900); Put(p+25,-100);
        InputReport r;
        ReaderMotion reader;
        for (int i = 0; i <= 2; ++i) {
            WriteLe32(p+27,30000*i);
            CHECK(DecodeInput(bytes,sizeof bytes,bt,r,false));
            CHECK(!r.look.reports);
            reader.Update(r,p,c,Rotation,.01*i,false);
        }
        CHECK(r.look.reports == 3 && Near(Delta(r.look.pitch,0),.8) && Near(Delta(r.look.yaw,0),1));
        const auto previous = r.look;
        WriteLe32(p+27,90000);
        reader.Update(r,p,c,Rotation,.2,true);
        CHECK(previous.yaw == r.look.yaw && previous.pitch == r.look.pitch);
    }
    CHECK(!c.Decode(feature,34) && !c.Decode(nullptr,0));
    for (int offset : {1,7,19,23,33}) {
        uint8_t bad[41];
        std::memcpy(bad,feature,sizeof bad);
        Put(bad+offset,offset == 7 ? -10000 : 30000);
        CHECK(c.Decode(feature,sizeof feature));
        CHECK(!c.Decode(bad,sizeof bad));
        CHECK(c.gyro[0].bias == 0 && c.gyro[0].scale == 1./16 && c.accel[0].scale == 1./8192);
    }
}

void Scaling() {
    Movement m{1,.25,90,45};
    for (float sens : {.25f,1.f,4.f}) for (float speed : {.05f,1.f,4.f})
        for (bool even : {false,true}) for (bool invert : {false,true}) {
            const float sy = even ? speed/1.78f : speed;
            auto v = m.Mouse(100,1,sens,speed,sy,invert);
            CHECK(Near(v.x*sens*speed,49152,.01));
            CHECK(Near(v.y*sens*sy*1.78, invert ? 0 : 16384,.01));
        }
    CHECK(!m.Mouse(100,1,0,1,1,false).x && !m.Mouse(100,1,1,1,0,false).y);
    Spread use;
    for (int i = 0; i < 3000; ++i) CHECK(!use.Active({0,0,.002,.002},i*.001));
    CHECK(use.Active({0,0,.45,0},3.1));
    CHECK(!use.Active({.0001,0,0,0},3.2));
    CHECK(use.Active({.01,0,0,0},3.21));
}

void Buttons() {
    ButtonMap map;
    for (unsigned i = 0; i < std::size(buttonKeys); ++i) map.Set(i,buttonDefaults[i]);
    InputReport r;
    for (uint8_t bit : {L4,R4,L5,R5}) {
        r.buttons[2] = uint8_t(7 | (bit <= R4 ? bit << 6 : bit << 2));
        CHECK(EdgeButtons(r) == bit);
    }
    CHECK(map.Map(L4) == 0x4000 && map.Map(R4) == 0x8000 && map.Map(L5) == 0x2000 && map.Map(R5) == 0x1000);
    CHECK(map.Map(Share) == 0 && map.Map(31) == 0xf000);
    CHECK(map.Set(4,"RT") && !map.Set(4,"no") && map.Map(Share) == RT);
    for (const auto& d : destinations) {
        map.Set(4,d.name);
        CHECK(map.Map(Share) == d.mask);
    }
    map.Set(0,"lt"); map.Set(1,"rt"); map.Set(2,"0");
    GamePad p{0x4000,12,13};
    ApplyButtons(p,map.Map(31));
    CHECK(p.lt == 255 && p.rt == 255 && p.buttons == 0x5008);
    ub::controller::TriggerGate gate;
    CHECK(gate.Pass(p.rt,ub::controller::Click(ub::controller::Sniper)) == 255 && gate.down);
}
} // namespace

int main() {
    Swipes();
    Timing();
    Rotations();
    Sensors();
    Scaling();
    Buttons();
    return failures != 0;
}
