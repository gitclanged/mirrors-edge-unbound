// link: user32.lib gdi32.lib
// Standalone, synthetic clocks, inputs, world and surfaces. No game is started.
#include "../src/ui/practice.cpp"
#include <vector>

namespace ub {
void ScriptCall::original() { done = true; }
bool HookScript(const char*,ScriptHandler) { return false; }
void* FindObject(const char*,const char*) { return nullptr; }
int FieldOffset(void*,const char*) { return -1; }
namespace steps { Module* Find(const char*) { return nullptr; } }
struct Listener { const char* key; void (*set)(const char*); } listeners[4];
int listenerCount;
bool RegisterMenuSetting(const char* section,const char* key,void (*set)(const char*)) {
    if (strcmp(section,"Practice") || listenerCount == 4) return false;
    listeners[listenerCount++] = {key,set};
    return true;
}
}
namespace {
int checks;
void Check(bool ok, const char* label) {
    ++checks;
    if (!ok) { printf("Failed: %s\n",label); exit(1); }
}
Step step(int move,int phys) {
    Step s{};
    s.move = move; s.physics = phys; s.speed = 650; s.rollHeight = 200;
    return s;
}
void Switch() {
    Ready();
    Check(!active && !resolved && !practiceTools_module.preTick && !practiceTools_module.postTick &&
          options == Options{} && !exchange.visible,"defaults leave tick, HUD and script inactive");
    Check(ub::listenerCount == 4,"four live switches");
    auto change = [](const char* key,const char* value) {
        for (auto& l : ub::listeners) if (!strcmp(l.key,key)) { l.set(value); return; }
        Check(false,"setting missing");
    };
    change("Enabled","1");
    Check(!active && !practiceTools_module.preTick && !practiceTools_module.postTick,"unknown layout stays inactive");
    resolved = true;
    change("Enabled","1");
    change("Speedometer","1"); change("Keys","1"); change("Timing","1");
    Check(active && practiceTools_module.preTick == Pre && practiceTools_module.postTick == Post &&
          options == Options{true,true,true},"enabling registers both ticks");
    practice.slow = 2; exchange.visible = true;
    change("Enabled","0");
    Check(!practice.slow && !exchange.visible && !active && !practiceTools_module.preTick &&
          !practiceTools_module.postTick,"live disable stops slow motion and display");
    resolved = false;
}
void Measure() {
    Check(fabs(Kmh(Horizontal({300,400,-90})) - 18) < 1e-5,"cm/s to km/h");
    Check(Kmh(-100) < 0 && fabs(Kmh(650)-23.4f) < 1e-5,"signed vertical and sprint");
    Check(!strcmp(MoveName(28),"Zip line") && !strcmp(MoveName(93),"Cutscene") &&
          !strcmp(MoveName(100),"Unknown"),"names");
    Check(Buttons::Action(L"GBA_Jump | SkipCutscene") == Leap && Buttons::Action(L"GBA_LookBehind") == Turn &&
          Buttons::Action(L"GBA_MoveForward") == Up && Buttons::Action(L"GBA_Crouch") == Duck &&
          Buttons::Action(L"GBA_Fire") == Attack && !Buttons::Action(L"GBA_JumpMore"),"action binding");
    Buttons b{}; b.Read();
    Check(b.Shortcut(L"f5") == Save && b.Shortcut(L"F6") == Load && !b.Shortcut(L"F50"),"names, case and exact match");
    Check(Direction(.7f,-.8f) == (Down|Right) && !Direction(-.05f,0) && Stick(-2) == -1,"analog directions");
    auto walk = step(Walk,1), jump = step(Jump,2), fall = step(Fall,2);
    options = {true,true,true};
    for (int hz : {30,62,144,5*100,1000,2400}) {
        History h;
        double dt = 1./hz;
        for (int i = 0; i < 4*hz; ++i) {
            auto s = i < hz ? walk : jump;
            s.speed = i > 2*hz ? 300.f : 720.f;
            h.Update(s,{i < hz ? Up : Leap,0,0},dt/2,dt);
        }
        Check(h.trace.peak == 720 && h.first == 0 && h.last == 4 && h.gap == 1000,"peak and undilated interval");
        Check(abs(h.trace.next - 60) <= 1,"two seconds of simulation on plot");
        h.Update(fall,{},dt,dt);
        Step impact = walk;
        impact.touched = true;
        h.Update(impact,{},dt,dt);
        Check(h.trace.peak == 650,"peak resets on landing");
        h.Update(walk,{Leap|Left,0,0},dt,dt);
        Check(h.gap == 0,"simultaneous presses");
    }
    Trace t;
    t.Push(30,8,false);
    Check(t.samples[0] == 30 && t.samples[Samples-1] == 30,"long frame has bounded history");
}
void Timing() {
    auto walk = step(Walk,1), jump = step(Jump,2), wall = step(LeftWall,4), fall = step(Fall,2), kick = step(Kick,4);
    jump.canCoil = true;
    fall.drop = 300;
    Coach c;
    auto cue = [&](double t,Step a,Step b,unsigned key,bool land = false) {
        c.Observe(t,t,a,b,key,key,land);
    };
    cue(1,walk,step(Side,2),Leap|Left);
    Check(!strcmp(c.text,"Side jump: in time"),"actual dodge");
    cue(2,walk,jump,Leap); cue(2.03,jump,jump,Right);
    Check(!strcmp(c.text,"Side jump: 30 ms too early"),"strafe after jump");
    cue(3,walk,jump,Leap); cue(3.04,jump,jump,Leap); cue(3.06,jump,wall,0);
    Check(!strcmp(c.text,"Wall boost: 20 ms too early"),"press before wall contact");
    cue(3.08,wall,step(Boost,2),Leap);
    Check(!strcmp(c.text,"Wall boost: in time"),"boost");
    cue(4,wall,kick,Attack); cue(4.82,kick,kick,Leap); cue(4.832,kick,fall,0);
    Check(!strcmp(c.text,"Kick jump: 12 ms too early"),"observed animation exit");
    cue(4.86,fall,fall,Leap);
    Check(!strcmp(c.text,"Kick jump: 12 ms too late"),"kick poll ended");
    cue(5,jump,step(Coil,2),Duck);
    Check(!strcmp(c.text,"Coil: in time"),"coil");
    cue(6,jump,fall,0); cue(6.09,fall,fall,Duck);
    Check(!strcmp(c.text,"Coil: 90 ms too late"),"falling");
    auto impact = walk; impact.drop = 300;
    cue(6.34,fall,impact,0,true);
    Check(!strcmp(c.text,"Roll: 50 ms too early"),"roll before window");
    cue(6.35,walk,walk,Duck);
    Check(!strcmp(c.text,"Roll: 10 ms too late"),"press after impact");
    cue(7,fall,fall,Duck); cue(7.1,fall,step(Roll,1),0,true);
    Check(!strcmp(c.text,"Roll: in time"),"skill roll");
    cue(7.3,fall,fall,Duck); impact.rollAge = .4f; cue(7.4,fall,impact,0,true);
    Check(!strcmp(c.text,"Roll: crouch on cooldown"),"repeated crouch was not accepted");
    walk.lowStep = true; walk.nearest = .04f; walk.farthest = 1.f; walk.approach = 1.08f;
    cue(8,walk,jump,Leap);
    Check(!strcmp(c.text,"First step: 80 ms too early"),"springboard time to first step");
    walk.approach = .03f; cue(9,walk,jump,Leap);
    Check(!strcmp(c.text,"First step: 10 ms too late"),"springboard minimum distance");
    cue(10,walk,step(Board,4),Leap);
    Check(!strcmp(c.text,"Springboard: in time"),"second ledge confirmed");
    cue(13,walk,walk,0);
    Check(!*c.text,"short expiry");
}
void Guard() {
    alignas(8) Byte pc[0x700]{}, actor[0xa00]{}, game[0x400]{}, info[0xd00]{}, system[0x130]{}, state[48]{}, conn[0x120]{};
    Player p{info,game,pc,actor,nullptr};
    types.writable = true;
    int story, trial, speedrun, tp, offline, online, fesl;
    types.story = &story; types.boards = {&tp,&fesl,&offline};
    At<void*>(game,0x9C) = info; At<void*>(info,0xCC4) = game;
    for (auto mode : {&trial,&speedrun}) {
        At<void*>(game,0x34) = mode;
        for (Key key : {Save,Load,Next,Prev,Slow})
            Check(!p.Offline() && !strcmp(practice.Command(p,key),"Offline story only"),"every timed command denied");
    }
    At<void*>(game,0x34) = &story;
    At<Byte>(info,0xC9C) = 3; Check(!p.Offline(),"client");
    At<Byte>(info,0xC9C) = 0;
    At<unsigned>(game,0x33C) = 8; Check(!p.Offline(),"online option");
    At<unsigned>(game,0x33C) = 0; Check(!p.Offline(),"missing service fails closed");
    At<void*>(pc,0x478) = At<void*>(game,0x308) = system;
    At<void*>(system,0x34) = &tp; At<void*>(system,0x18) = state; At<void*>(system,0xD0) = conn;
    At<void*>(conn,0x34) = &fesl; At<void*>(conn,0x3C) = system; At<void*>(state,0x1C) = &online;
    Check(!p.Offline(),"connected state");
    At<void*>(state,0x1C) = &offline;
    uintptr_t table[96]{};
    At<uintptr_t*>(conn,0) = table;
    Check(!p.Offline(),"unknown connection implementation");
    Check(!practice.spots[0].move && !practice.slow && !practice.selected,"all denied commands inert");
    Check(Ordinary(Walk,1) && Ordinary(Fall,2) && Ordinary(Jump,2) && !Ordinary(Jump,4),"normal motion only");
    for (int move : {3,14,27,28,60,74,93}) Check(!Ordinary(move,1) && !Ordinary(move,2),"grab, zip, swing or cutscene");
    At<unsigned>(pc,0x2EC) = 0x4000; Check(!p.Free() && !p.Playing(),"cinematic");
    At<unsigned>(pc,0x2EC) = 0x2C01101; Check(p.Free(),"respawn retains the old death flag");
    At<unsigned>(pc,0x2EC) = 0;
    At<Byte>(pc,0x2FD) = 1; Check(!p.Free() && p.Playing(),"a side jump locks movement but keeps practice speed");
    At<Byte>(pc,0x2FD) = 0;
    At<Byte>(actor,0x4FE) = 93; Check(!p.Playing(),"scripted sequence ends slow motion");
    At<Byte>(actor,0x4FE) = Walk;
    At<Byte>(actor,0x68) = 1;
    At<unsigned>(actor,0x41C) = 0x1000;
    At<unsigned>(actor,0x40) = 0x80000000;
    At<uintptr_t*>(actor,0) = table;
    Byte move[0x158]{};
    void* moves[] = {nullptr,move};
    At<Array<void*>>(actor,0x5FC) = {moves,2,2};
    table[0xF4/4] = 0x114AB80; Check(!CanMove(p),"generic UObject event dispatcher is wrong for a pawn");
    table[0xF4/4] = 0xB8E5D0; Check(CanMove(p),"ordinary player with Actor event dispatcher");
    At<unsigned>(actor,0x41C) |= 0x400000; Check(!CanMove(p),"root motion");
    At<unsigned>(actor,0x41C) = 0x1000;
    At<unsigned>(move,0x4C) = 0x4000; Check(!CanMove(p),"precise location");
    Spot spot{};
    Area here{1,1,{123}};
    At<int>(actor,0x2B8) = 70;
    At<Vec>(actor,0xE8) = {10,20,30};
    At<Rot>(pc,0xF4) = {10,200,0};
    At<Vec>(actor,0x100) = {210,-30,40};
    spot.Capture(p,here);
    At<int>(actor,0x2B8) = 100;
    Check(spot.position.z == 30 && spot.velocity.y == -30 && spot.view.yaw == 200 &&
          spot.health == 70 && spot.move == Walk,"capture owns values independently of pawn");
    Area a{1,2,{12,14}}, b{1,3,{14,12,16}};
    Check(b.Includes(a) && !a.Includes(b),"streamed rooms");
    b.map = 2; Check(!b.Includes(a),"map switch");
    Dilation d{info,.25f};
    At<float>(info,0xC2C) = .25f; d.End(info);
    Check(At<float>(info,0xC2C) == 1,"restore own dilation");
    d = {info,.25f}; At<float>(info,0xC2C) = .7f; d.End(info);
    Check(At<float>(info,0xC2C) == .7f,"story effect wins");
    d = {info,.25f}; At<float>(info,0xC2C) = .25f; d.End(nullptr);
    Check(At<float>(info,0xC2C) == .25f && !d.info,"world gone");
}
int releases;
struct Surface : IUnknown {
    HRESULT WINAPI QueryInterface(REFIID,void**) override { return E_NOINTERFACE; }
    ULONG WINAPI AddRef() override { return 1; }
    ULONG WINAPI Release() override { ++releases; return 0; }
};
HRESULT WINAPI Previous(IDirect3DDevice9*,D3DPRESENT_PARAMETERS*) {
    Check(!overlay.source && !overlay.cached && !overlay.device && releases == 2,"released before reset");
    return D3DERR_DEVICELOST;
}
void ResetTest() {
    Surface resource;
    uintptr_t table[17]{}, v = (uintptr_t)table;
    auto d = (IDirect3DDevice9*)&v;
    table[16] = uintptr_t(Previous);
    overlay.device = d;
    overlay.source = overlay.cached = (IDirect3DSurface9*)&resource;
    Check(WatchReset(d) && Reset(d,nullptr) == D3DERR_DEVICELOST,"reuse chain and return previous result");
}
void DrawTest() {
    Display d{};
    d.up = -120.5f; d.speed = 34; d.peak = 41; d.move = 62; d.first = 6; d.last = 4;
    d.held = Attack|Leap; d.stickX = -100; d.stickY = 100;
    strcpy_s(d.advice,"Kick jump: 12 ms too early");
    for (int i = 0; i < Samples; ++i) d.graph[i] = float(i);
    Check(exchange.Put(d) && exchange.visible && exchange.Take(d) && !exchange.Take(d),"latest reading");
    exchange.Hide(); Check(!exchange.visible,"hidden");
    style::Book fallback{};
    for (int width : {270,360,540,630}) for (auto fmt : {D3DFMT_A8R8G8B8,D3DFMT_A16B16G16R16F,D3DFMT_A2R10G10B10}) {
        Canvas canvas;
        Check(canvas.Make(width,fallback,fmt),"font and palette");
        int bytes = panel::PixelSize(fmt), pitch = width*bytes+16;
        std::vector<Byte> data((canvas.h+1)*pitch,0x42);
        for (int mask = 0; mask < 8; ++mask) {
            d.show = {bool(mask&1),bool(mask&2),bool(mask&4)};
            int h = bytes == 8 ? canvas.Compose<uint64_t>(d,data.data(),pitch)
                               : canvas.Compose<unsigned>(d,data.data(),pitch);
            auto header = panel::Pack(fmt,style::Strip);
            Check(!memcmp(data.data(),&header,bytes),"opaque heading");
            Check(h > 0 && h <= canvas.h,"fits");
        }
        if (fmt == D3DFMT_A8R8G8B8) {
            auto late = data;
            d.inTime = true;
            strcpy_s(d.advice,"Kick jump: in time");
            canvas.Compose<unsigned>(d,data.data(),pitch);
            auto tint = [&](const std::vector<Byte>& pixels, int channel) {
                for (int y = canvas.Px(238); y < canvas.Px(261); ++y)
                    for (int x = 0; x < width; ++x) {
                        auto p = pixels.data()+y*pitch+4*x;
                        if (p[channel] > p[3-channel]+50) return true;
                    }
                return false;
            };
            Check(tint(late,2) && tint(data,1),"early or late is red, in time is green");
            d.inTime = false;
            strcpy_s(d.advice,"Kick jump: 12 ms too early");
        }
        bool ok = true;
        for (int y = 0; y <= canvas.h; ++y) for (int i = y == canvas.h ? 0 : width*bytes; i < pitch; ++i)
            ok &= data[y*pitch+i] == 0x42;
        Check(ok,"guard bytes and driver pitch");
    }
}
}
int main() {
    Switch(); Measure(); Timing(); Guard(); DrawTest(); ResetTest();
    printf("practice: %d checks passed\n",checks);
}
