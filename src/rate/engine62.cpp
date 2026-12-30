// Optional world clock. FEngineLoop still polls, submits and presents once
// per picture. All callbacks and pose history here belong to the game thread.
#include "engine62.h"
#include "engine62_scene.h"
#include "../core/script.h"
#include "../core/step_hooks.h"
#include "../phys/glide.h"
#include "../harness/step_trace.h"
#include <cstdio>
#include <cstring>

namespace ub {
void PreviewTurn(float turn, float look, double scale, int& yaw, int& pitch);
bool OriginalMouseSmoothing(bool game);
void MouseWorldMode(bool fixed);
void AnalogWorldMode(bool fixed);
}
namespace engine62 {
namespace {
using ub::At;
using ub::Global;
using Tick = void(__thiscall*)(void*,int,float);
using Paint = void(__thiscall*)(void*,void*,void*);
auto const tick = (Tick)0xB5B830;
auto const paint = (Paint)0xB421C0;
void *playerClass, *padClass, *pawnClass, *gameClass, *menuClass, *consoleInput, *hudClass;
bool enabled, wanted, drawing;
void (*adjustMouse)(float&, float&, bool);
bool Original62() { return enabled; }
bool Early() {
    // Optional modules need the mode actually applied, including after Cancel or a failed switch.
    return ub::Offer("Original62", (void*)Original62);
}
struct Player {
    void *world, *info, *pc, *pawn, *camera, *input;
    bool operator==(const Player&) const = default;
    View& cache() const { return At<View>(camera,0x4D4); }
    float& time() const { return At<float>(info,0xC34); }
    float& real() const { return At<float>(info,0xC38); }
    float& delta() const { return At<float>(info,0xC40); }
};
Player Current() {
    Player p{};
    p.world = Global<void*>(0x1FFBCA4);
    auto level = p.world ? At<void*>(p.world,0x50) : nullptr;
    auto actors = level && At<int>(level,0x40) ? At<void**>(level,0x3C) : nullptr;
    p.info = actors ? actors[0] : nullptr;
    auto engine = Global<void*>(0x1FF8B20);
    if (!p.info || !engine || At<int>(engine,0x2C0)!=1) return {};
    auto list = At<void**>(engine,0x2BC);
    p.pc = list && list[0] ? At<void*>(list[0],0x40) : nullptr;
    void* game=At<void*>(p.info,0xCC4);
    if (!ub::IsA(p.pc,playerClass) || !ub::IsA(game,gameClass) || ub::IsA(game,menuClass)) return {};
    p.camera = At<void*>(p.pc,0x2D0);
    p.pawn = At<void*>(p.pc,0x1C0);
    p.input = At<void*>(p.pc,0x420);
    return p.camera && ub::IsA(p.pawn,pawnClass) && ub::IsA(p.input,padClass) ? p : Player{};
}
bool Paused(void* world) { return ((int(__thiscall*)(void*))0xB53A30)(world) != 0; }

bool Free(const Player& p) {
    // Aim assist has an extra, target-specific adjustment during PlayerInput.
    if (ub::IsA(p.input,consoleInput) && At<void*>(p.input,0x188)) return false;
    if (At<unsigned>(p.pc,0x2EC)&0x4000 || At<uint8_t>(p.pc,0x2FE) ||
        At<void*>(p.pc,0x548) || At<void*>(p.pc,0x56C) || At<void*>(p.pc,0x570) ||
        !(At<unsigned>(p.pc,0x52C)&0x10) || (At<unsigned>(p.pawn,0x41C)&0x800004)) return false;
    int state = At<uint8_t>(p.pawn,0x4FE);
    auto moves = At<void**>(p.pawn,0x5FC);
    if (!moves || state >= At<int>(p.pawn,0x600) || !moves[state] || (At<unsigned>(moves[state],0x4C)&0x640)) return false;
    return state==1 || state==2 || state==11 || state==15 || state==16;
}
Sample Read(const Player& p) { return {p.cache(), At<Rot>(p.pc,0xF4), Free(p)}; }

// Axis commands add mouse counts and stick deflections to PlayerInput.
// A count survives until consumed, a stick position is replaced at the
// next device poll. A catch-up tick reuses the held stick, never a count.
struct Stick {
    float forward, strafe, yaw, pitch;
    void put(void* in) const {
        At<float>(in,0x100)=forward; At<float>(in,0x118)=strafe;
        At<float>(in,0x114)=yaw; At<float>(in,0x120)=pitch;
    }
};
Rot Preview(const Player& p, float yaw, float pitch, bool consumed) {
    void* in = p.input;
    float x = At<float>(in,0x108), y = At<float>(in,0x10C);
    unsigned flags = At<unsigned>(in,0xE4), options = At<unsigned>(in,0x170);
    if (consumed || ub::OriginalMouseSmoothing((flags&0x800)!=0)) x = y = 0;
    if (!x && !y && !yaw && !pitch) return {};
    float scale = At<float>(in,0x180)*step;
    float sensitivity = At<float>(in,0xF8);
    float fov = ((At<unsigned>(p.camera,0x1D0)&1) ? At<float>(p.camera,0x1D4) : p.cache().fov)*.01111f;
    float mobility = ((float(__thiscall*)(void*))ub::VT(p.pawn,0x420))(p.pawn);
    if (options&2) mobility *= At<float>(in,0x184);
    int aim = angle(At<int>(p.pc,0xF4));
    bool slow = std::abs(angle(aim-At<int>(p.pawn,0xF4))) >= 11469;
    x *= sensitivity;
    y *= sensitivity;
    if (adjustMouse) adjustMouse(x, y, slow);
    yaw = (yaw*scale*At<float>(in,0x14C)+x)*fov*mobility;
    pitch = (pitch*scale*At<float>(in,0x150)+y)*(fov*1.78f)*mobility;
    if (flags&2) pitch=-pitch;
    if ((flags&1) && (options&4)) pitch=-pitch;
    Rot r{};
    if (!(std::abs(yaw)<1000000 && std::abs(pitch)<1000000)) return {};
    ub::PreviewTurn(yaw,pitch,slow ? .4 : 1.,r.yaw,r.pitch);
    int lo=int(At<float>(p.pawn,0x384)), hi=int(At<float>(p.pawn,0x388));
    if (lo < hi) r.pitch = std::clamp(aim+r.pitch,lo,hi)-aim;
    return r;
}

struct Route {
    ub::Module* module;
    void (*pre)(float);
    void (*post)(float);
};
Route routes[8];
int count;
void RouteSteps(bool on) {
    if (!on) {
        for (int i=0; i<count; ++i) {
            Route& r=routes[i]; r.module->preTick=r.pre; r.module->postTick=r.post;
        }
        count=0;
        return;
    }
    const char* const names[]={"FrameRateCounter","EffectsPhysics","Debris","Glide","StockWindows","Play"};
    for (auto name : names) if (auto m=ub::steps::Find(name)) {
        routes[count++]={m,m->preTick,m->postTick};
        m->preTick=m->postTick=nullptr;
    }
}
// The manager of PhysX glass and debris (0xF8F260) works once per picture, told
// by the number of the picture. In a further step of the same picture it would
// build no shards, and the new render copy would go out without them.
void ShardsAgain(void* world) {
    char* physics=At<char*>(world,0x160);
    if (char* manager=physics ? At<char*>(physics,0x74) : nullptr)
        At<unsigned>(manager,0x38)=ub::Global<unsigned>(0x20186D0)-1; // as its constructor does
}
void Simulate(void* world,int type,float dt) {
    for (int i=0; i<count; ++i) if (routes[i].pre) routes[i].pre(dt);
    tick(world,type,dt);
    for (int i=0; i<count; ++i) if (routes[i].post) routes[i].post(dt);
}

struct State {
    Clock clock;
    Player player;
    Sample from, to;
    float previous, now, alpha, pictureDt;
    StickAxis horizontal, vertical;
    Rot pending;
    int steps;
    int shownYaw;
    double elapsed;
    bool pair;
} s;
unsigned runs, pictures, skips, hitches;
double next;
struct PictureCost {
    double seconds;
    unsigned n;
    double mean() const { return n ? seconds*1000/n : 0; }
} costs[2];
void __fastcall World(void* world,void*,int type,float dt) {
    const Player p=Current();
    if (!enabled || type!=2 || world!=p.world || !(dt>0) || Paused(world)) {
        ub::Shared().pictureDelta.store(0,std::memory_order_relaxed);
        scene::Clear(p.world && p==s.player);
        s={};
        return Simulate(world,type,dt);
    }
    if (p!=s.player || p.time()!=s.now) {
        ub::Shared().pictureDelta.store(0,std::memory_order_relaxed);
        scene::Clear(false);
        s={}; s.player=p; s.from=s.to=Read(p); s.now=s.previous=p.time();
    }
    double seconds = Global<double>(0x1F723E0);
    if (float(seconds)!=dt) seconds=dt;
    // This interval began with the preceding picture's work. Classify
    // it before replacing its step count. Includes any frame-limit wait.
    if (s.pictureDt>0) {
        auto& cost=costs[s.steps!=0];
        cost.seconds+=seconds;
        ++cost.n;
    }
    const double start=ub::Shared().traceSteps ? ub::Now() : 0;
    float before=float(s.clock.rest);
    Batch batch=s.clock.advance(seconds);
    s.steps=batch.count; s.alpha=batch.alpha; s.pictureDt=dt;
    Stick stick{At<float>(p.input,0x100),At<float>(p.input,0x118),At<float>(p.input,0x114),At<float>(p.input,0x120)};
    const float after=float(s.clock.rest);
    const Acceleration curve{At<float>(p.input,0x174), (At<unsigned>(p.input,0x170)&1)!=0};
    const float rate=curve.apply(stick.yaw);
    if (s.to.free && ub::IsA(p.input,consoleInput)) {
        auto integrate=[&](StickAxis& axis,float value) {
            return batch.cut && batch.count ? axis.hitch(value,before,batch.interval)
                                           : axis.consume(value,before,after,batch.count!=0);
        };
        float yaw=integrate(s.horizontal,rate);
        float pitch=integrate(s.vertical,stick.pitch);
        if (batch.count) {
            At<float>(p.input,0x114)=curve.inverse(yaw,stick.yaw);
            At<float>(p.input,0x120)=pitch;
        }
    } else {
        s.horizontal.pending=rate*after;
        s.vertical.pending=stick.pitch*after;
    }
    for (int i=0; i<batch.count; ++i) {
        if (i) { stick.put(p.input); ShardsAgain(world); }
        s.from=s.to; s.previous=s.now;
        const Vec origin=At<Vec>(p.pawn,0xE8);
        scene::Begin(world,p.pawn);
        stepDt=float(batch.interval);
        ub::Shared().inStep=true;
        // TickSpecial uses real time for saturation and real-time fades.
        // PostRender recomputes this field for each actual picture.
        void* hud=At<void*>(p.pc,0x338);
        if (hud && ub::IsA(hud,hudClass)) At<float>(hud,0x4C4)=stepDt;
        Simulate(world,type,stepDt);
        ub::Shared().inStep=false;
        stepDt=step;
        if (p!=Current() || Paused(world)) {
            ub::Shared().pictureDelta.store(0,std::memory_order_relaxed);
            scene::Clear(false); s={}; return;
        }
        s.to=Read(p); s.now=p.time();
        s.pair=!batch.cut && s.now>s.previous && !cut(s.from.view,s.to.view) &&
               !displaced((At<unsigned>(p.pawn,0x44)&0x100)!=0,origin,At<Vec>(p.pawn,0xE8));
        scene::Finish(s.pair);
        if (!s.pair) s.from=s.to;
    }
    if (!batch.count) Stick{}.put(p.input);
    s.pending = s.to.free && !batch.cut ?
        Preview(p,s.horizontal.pending,s.vertical.pending,batch.count!=0) : Rot{};
    if (ub::Shared().traceSteps) s.elapsed=(ub::Now()-start)*1000;
    ++pictures; runs+=batch.count; skips+=batch.count==0; hitches+=batch.cut;
    if (p.real()>=next || p.real()+6<next) {
        ub::Log("Engine62: %u pictures, %u steps, %u without, %u stalls, game %.4f real %.4f, frame ms %.3f with step, %.3f without",
                pictures,runs,skips,hitches,p.time(),p.real(),costs[1].mean(),costs[0].mean());
        costs[0]=costs[1]={};
        next=p.real()+5; pictures=runs=skips=hitches=0;
    }
}

void __fastcall Draw(void* self,void*,void* viewport,void* canvas) {
    const Player p=s.player;
    if (drawing) return paint(self,viewport,canvas);
    if (!enabled || !p.world || p!=Current() || Paused(p.world)) {
        ub::Shared().pictureDelta.store(0,std::memory_order_relaxed);
        return paint(self,viewport,canvas);
    }
    drawing=true;
    const View raw=p.cache();
    const float game=p.time(), real=p.real(), dt=p.delta();
    const double oldClock=ub::Shared().glideClock;
    float alpha=s.pair ? s.alpha : 1;
    const View shown=picture(s.from,s.to,alpha,s.pending);
    p.cache()=shown;
    p.time()=s.previous+(s.now-s.previous)*alpha;
    p.real()=real+float(s.clock.rest)*step;
    p.delta()=s.pictureDt*At<float>(p.info,0xC2C);
    ub::Shared().pictureDelta.store(p.delta(),std::memory_order_relaxed);
    ub::Shared().glideClock+=dt*float(s.clock.rest);
    if (ub::Shared().traceSteps) step_trace::Picture(p.time(),s.pictureDt,s.steps,alpha,s.to.free,shown,
                                                 s.to.aim.yaw,s.pending.yaw,p.pawn,p.input,s.elapsed);
    scene::Submit(s.from.view,s.to.view,shown,alpha);
    if (ub::Shared().onWorldPicture) {
        ub::Shared().onWorldPicture(p.real(),s.from.free && s.to.free && angle(shown.rot.yaw-s.shownYaw)!=0);
        s.shownYaw=shown.rot.yaw;
    }
    paint(self,viewport,canvas);
    ub::Shared().glideClock=oldClock;
    if (p==Current()) {
        p.time()=game; p.real()=real; p.delta()=dt;
        p.cache()=raw;
    }
    drawing=false;
}

// Each site belongs to the game thread. Keep both checked byte sequences,
// including the opcode of calls, so an external change blocks either switch.
struct Site {
    uintptr_t at;
    uint32_t target;
    void* handler;
    bool call;
    struct Bytes { uint8_t data[5]; };
    Bytes image(bool active) const {
        Bytes b{};
        uintptr_t v=active ? (uintptr_t)handler : target;
        if (call) { b.data[0]=0xE8; v-=at+5; }
        memcpy(b.data+int(call),&v,4);
        return b;
    }
    size_t length() const { return call ? 5 : 4; }
    bool matches(bool active) const { return !memcmp((void*)at,image(active).data,length()); }
    bool set(bool active) const {
        return ub::PatchBytes(at,image(active).data,image(!active).data,length(),"Engine62 site");
    }
};
using scene::SkinGPU;
using scene::SkinCPU;
using scene::Primitive;
using scene::Light;
using scene::ParticleCopy;
const Site sites[]={
    {0xECD737, 0xB5B830, (void*)World, true},
    {0x1D178A8, 0xB421C0, (void*)Draw, false},
    {0x1C1B580, 0xB421C0, (void*)Draw, false},
    {0x1CBDC28, 0x1089E20, (void*)SkinGPU, false},
    {0x1CBDE10, 0x108EAB0, (void*)SkinCPU, false},
    {0x1C358B8, 0xBC3C70, (void*)Primitive, false},
    {0x1C358C4, 0xBBED20, (void*)Light, false},
    {0x1AC199C, 0xD54CD0, (void*)ParticleCopy, false},
};
bool Check(bool on) {
    for (auto& site:sites) if (!site.matches(on)) {
        ub::Log("SKIP Engine62: unexpected site at %08X",unsigned(site.at)); return false;
    }
    return true;
}
void Ready();
bool Classes() {
    if (playerClass && pawnClass && padClass && gameClass && hudClass) return true;
    playerClass=ub::FindObject("Class","TdGame.TdPlayerController");
    pawnClass=ub::FindObject("Class","TdGame.TdPlayerPawn");
    padClass=ub::FindObject("Class","TdGame.TdPlayerInput");
    gameClass=ub::FindObject("Class","TdGame.TdSPGame");
    consoleInput=ub::FindObject("Class","TdGame.TdPlayerInputConsole");
    menuClass=ub::FindObject("Class","TdGame.TdMenuGameInfo");
    hudClass=ub::FindObject("Class","TdGame.TdHUD");
    if (playerClass && pawnClass && padClass && gameClass && hudClass) return true;
    ub::Log("SKIP Engine62: missing player classes");
    return false;
}
UB_MODULE(engine62, "Engine62", Early, Ready, nullptr, nullptr);
void Apply(float) {
    engine62_module.postTick=nullptr;
    const double begin=ub::Now();
    if (wanted==enabled || !Check(enabled) || (wanted && !Classes())) return;
    size_t changed=0;
    while (changed<_countof(sites) && sites[changed].set(wanted)) ++changed;
    if (changed!=_countof(sites) || !ub::steps::Stock(wanted)) {
        while (changed) if (!sites[--changed].set(enabled)) ub::Log("ERROR Engine62 rollback");
        ub::Log("SKIP Engine62: could not change timing");
        return;
    }
    ub::Shared().pictureDelta.store(0,std::memory_order_relaxed);
    scene::Clear(enabled && s.player.world && s.player==Current());
    s={}; next=0; enabled=wanted;
    ub::MouseWorldMode(enabled);
    ub::AnalogWorldMode(enabled);
    RouteSteps(enabled);
    costs[0]=costs[1]={};
    ub::Log("Engine62: %s, switch %.2f ms",enabled ? "62 world steps per second" : "every frame",
            (ub::Now()-begin)*1000);
}
void Request(const char* value) {
    wanted=!strcmp(value,"62");
    engine62_module.postTick=Apply;
}
void Ready() {
    adjustMouse = (decltype(adjustMouse))ub::Want("AdjustMouse");
    ub::RegisterMenuSetting("Rate","EngineRate",Request);
    if (ub::CfgInt("Rate","EngineRate",0)==62) Request("62");
}
} // namespace
} // namespace engine62
