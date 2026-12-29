// Keep only the game-thread inputs to the engine's normal render copies.
// No animation evaluation, movement, physics or attachment callbacks here.
#include "engine62_scene.h"
#include "engine62_pose.h"
#include "../harness/step_trace.h"
#include "../core/step_hooks.h"
#include <cstring>
#include <vector>

namespace engine62::scene {
namespace {
using ub::At;
using ub::Global;
using Skin = void(__thiscall*)(void*,int,void*,void*);
using Update = void(__thiscall*)(void*,void*);
const auto gpu = (Skin)0x1089E20, cpu = (Skin)0x108EAB0;
const auto update = (Update)0xBC3C70;
constexpr int maxBones=256;
constexpr size_t maxTracks=256;
alignas(16) Matrix scratch[maxBones];
void *space, *player;
bool collecting;

struct Object {
    void *ptr, *outer, *type;
    uint64_t name;
    int index;
    static Object get(void* c) {
        return {c,At<void*>(c,0x28),At<void*>(c,0x34),At<uint64_t>(c,0x2C),At<int>(c,4)};
    }
    bool operator==(const Object&) const = default;
    bool alive() const {
        void** table=Global<void**>(0x204A344);
        return table && index>=0 && index<Global<int>(0x204A348) && table[index]==ptr &&
               *this==get(ptr) && !(At<unsigned>(ptr,0xC)&0x20000002);
    }
};
// The world asks active particle components for dynamic data once per
// step. Rebuild only the render copy. Never tick or spawn emitters here.
using CopyParticles=void(__thiscall*)(void*);
const auto copyParticles=(CopyParticles)0xD54CD0;
constexpr int limit=8192, maxEmitters=128;
constexpr uintptr_t glass=0x1CBF0C8, physSprite=0x1CBF1B0;
struct Saved {
    Vec* at;
    Vec from, to;
    void show(float alpha) const {
        const Vec shown=mix(from,to,alpha);
        // Velocity-aligned sprites need the full step vector even at alpha 0.
        *at=shown;
        At<Vec>((char*)at-0x10,0)=shown-(to-from);
    }
    void restore() const { *at=to; At<Vec>((char*)at-0x10,0)=from; }
};
ub::MemoryWarning noSceneMemory;
std::vector<Saved> saved;

// Mesh emitters can share an output across several particle components.
// Only the component which took it during the step may submit it again.
// Retained keys are identities only. Reacquire them through live emitters.
struct Glass {
    void *type, *render, *set;
    bool operator==(const Glass&) const = default;
    static Glass read(void* em) {
        auto type=At<void*>(em,0x158);
        auto render=type ? At<void*>(type,0x6C) : nullptr;
        return {type,render,render ? At<void*>(render,4) : nullptr};
    }
    void*& buffer() const { return At<void*>(render,0x18); }
    bool ready() const {
        auto list=At<void**>(render,8);
        return At<void*>(render,0)==type && At<int>(render,0xC)>0 && list && *list &&
            set && At<uintptr_t>(set,0)==0x1CC13D0 && At<void*>(set,0x40)==type &&
            At<void*>(set,0x44)==render && At<void*>(set,0x3C) &&
            (At<int>(set,0x10)>0 || At<int>(render,0x14)>0);
    }
    void build() const {
        // Cached Debris endpoints. No new simulation or post-step work.
        ((void(__thiscall*)(void*,float,int))0x10D1BA0)(set,0,0);
    }
    void discard() const {
        // Same disposal as the engine's buffer replacement at 0x10D02E0.
        // Only unclaimed buffers created for this picture can reach here.
        if (void* data=buffer()) {
            ((void(__thiscall*)(void*,int))ub::VT(data,0))(data,1);
            buffer()=nullptr;
        }
    }
};
std::vector<Glass> holders;
struct Effect {
    Object owner;
    void* proxy;
    size_t first, count;
    void observe(Glass g) {
        if (!g.render || !g.buffer()) return;
        for (size_t i=first; i<holders.size(); ++i) if (holders[i]==g) return;
        holders.push_back(g);
    }
    void consumed() {
        // The synchronous copy takes render+18 once, regardless of which
        // emitter is first in the renderer's registration list.
        for (size_t i=first; i<holders.size(); ++i)
            if (!holders[i].buffer()) holders[first+count++]=holders[i];
        holders.resize(first+count);
    }
};
std::vector<Effect> effects;
struct BatchGlass {
    Glass meshes[maxEmitters];
    size_t n=0;
    bool add(const Effect& e, Glass g) {
        if (!g.render) return true;
        if (g.buffer()) return false; // never steal another component's buffer
        for (size_t i=0; i<e.count; ++i) if (holders[e.first+i]==g) {
            for (size_t j=0; j<n; ++j) if (meshes[j]==g) return true;
            if (!g.ready()) return false;
            meshes[n++]=g;
            break;
        }
        return true;
    }
    void discard() const {
        for (size_t i=0; i<n; ++i) meshes[i].discard();
    }
    template<class Build> bool prepare(const Effect& e, Build build) const {
        // Replacing only part of a component would hide its other shards.
        if (n!=e.count) return false;
        for (size_t i=0; i<n; ++i) {
            build(meshes[i]);
            if (!meshes[i].buffer()) { discard(); return false; }
        }
        return true;
    }
};
void Particles(const Effect& e,float alpha) {
    auto c=e.owner.ptr;
    if (!e.owner.alive() || At<void*>(c,0x48)!=space || !(At<unsigned>(c,0x50)&1) ||
        At<void*>(c,0x58)!=e.proxy || (At<unsigned>(c,0x1E4)&0x4080)!=0x80 ||
        ub::VT(c,0x260)!=0xD5A070) return;
    auto emitters=At<void**>(c,0x1C0);
    int n=At<int>(c,0x1C4);
    if (!emitters || n<1 || n>maxEmitters) return;
    BatchGlass batch;
    try {
        saved.clear();
        for (int i=0; i<n; ++i) {
            void* em=emitters[i];
            if (!em || At<void*>(em,8)!=c) continue;
            if (At<uintptr_t>(em,0)==glass) {
                if (!batch.add(e,Glass::read(em))) return;
                continue;
            }
            // PhysX sprite simulation owns its own lifetime and ageing scratch.
            // A second call to its update is unsafe even with zero time.
            if (At<uintptr_t>(em,0)==physSprite) continue;
            auto data=At<char*>(em,0x30);
            auto slots=At<uint16_t*>(em,0x34);
            int stride=At<int>(em,0xC0), active=At<int>(em,0xC4), capacity=At<int>(em,0xC8);
            if (!data || !slots || stride<0x40 || stride>16384 || active<=0 || active>capacity ||
                capacity>65536 || active>limit-int(saved.size())) continue;
            for (int k=0; k<active; ++k) if (slots[k]<capacity) {
                auto p=data+size_t(slots[k])*stride;
                auto& pos=At<Vec>(p,0x10);
                float distance=length2(At<Vec>(p,0)-pos);
                if (distance>0 && distance<384*384) saved.push_back({&pos,At<Vec>(p,0),pos});
            }
        }
    } catch (const std::exception&) { noSceneMemory("scene particles"); return; }
    static const bool debris=ub::steps::Find("Debris")!=nullptr;
    if (e.count ? !debris || !batch.prepare(e,[](Glass g){ g.build(); }) : saved.empty()) return;
    for (const auto& v:saved) v.show(alpha);
    auto& flags=At<unsigned>(c,0x1E4);
    auto& method=At<uint8_t>(c,0x220);
    auto old=flags; auto lod=method;
    flags|=0x400; method=1; // use the current LOD, never choose one again
    copyParticles(c);
    flags=old; method=lod;
    for (const auto& v:saved) v.restore();
    batch.discard();
}
struct Bounds { Vec center, extent; float radius; };
struct Frame { Matrix transform; Bounds bounds; };
struct Track {
    Object component, source;
    void *proxy, *mesh, *object;
    Skin skin;
    int lod;
    bool seen, pair, first, changed, deferred, cloth;
    Frame a, b;
    std::vector<Matrix> before, after;
    bool valid() const {
        void* c=component.ptr;
        return component.alive() && At<void*>(c,0x48)==space && (At<unsigned>(c,0x50)&1) &&
               proxy && At<void*>(c,0x58)==proxy && At<void*>(c,0x1C8)==mesh &&
               At<void*>(c,0x238)==object && source.alive() &&
               (source.ptr==c || At<void*>(c,0x264)==source.ptr) &&
               At<Matrix*>(source.ptr,0x240) && At<int>(source.ptr,0x244)==int(after.size());
    }
};
std::vector<Track> tracks;
Track* Find(const Object& key) {
    for (auto& t:tracks) if (t.component==key) return &t;
    if (tracks.size()>=maxTracks) return nullptr;
    try { tracks.emplace_back(); }
    catch (const std::exception&) { noSceneMemory("scene meshes"); return nullptr; }
    tracks.back().component=key;
    return &tracks.back();
}
bool Observe(Skin fn,void* obj,int lod,void* c,void* morph) {
    if (!c || At<void*>(c,0x48)!=space || At<void*>(c,0x238)!=obj || morph!=(char*)c+0x298) return false;
    auto arms=At<void*>(player,0x5D8), legs=At<void*>(player,0x5E0);
    const bool first=c==arms || c==legs || (At<unsigned>(c,0xFC)&0x800 && At<uint8_t>(c,0xF4)>=2);
    auto mesh=At<void*>(c,0x1C8), parent=At<void*>(c,0x264), proxy=At<void*>(c,0x58);
    if (!mesh || !proxy || lod<0 || lod>=At<int>(mesh,0xCC)) return false;
    auto src=parent && At<int>(c,0x26C)==At<int>(mesh,0x80) ? parent : c;
    int n=At<int>(src,0x244);
    if (!At<void*>(src,0x240) || n<=0 || n>maxBones) return false;
    auto t=Find(Object::get(c));
    if (!t) return false;
    Object source=Object::get(src);
    if (t->proxy!=proxy || t->mesh!=mesh || t->object!=obj || t->source!=source ||
        t->lod!=lod || t->skin!=fn || int(t->after.size())!=n || t->first!=first) {
        t->pair=false;
        t->before.clear();
        t->after.clear();
    }
    t->proxy=proxy; t->mesh=mesh; t->object=obj; t->skin=fn; t->lod=lod; t->first=first;
    t->source=source; t->seen=true;
    if (t->after.empty()) {
        // Finish swaps these after the original upload can already have been deferred.
        try { t->before.reserve(n); t->after.resize(n); }
        catch (const std::exception&) { t->seen=false; t->deferred=false; noSceneMemory("scene meshes"); return false; }
    }
    // CPU skinning accepts the first upload only (MeshObject +0x64 is
    // GFrameNumber). For a stable mesh, issue one upload with the final
    // pose at draw. Cloth needs the original copy to learn a physics step.
    t->cloth=fn==cpu && At<void*>(c,0x35C);
    t->deferred=!t->before.empty() && !t->cloth;
    return t->deferred;
}
// A light update replaces its proxy. Observe the fresh proxy after the
// original call. The inverse must be computed from the displayed transform.
const auto lightUpdate=(Update)0xBBED20;
struct Mover {
    Object component;
    void* proxy;
    bool light, seen, sampled, moving;
    Frame a,b;
    bool valid() const {
        auto c=component.ptr;
        return component.alive() && (At<unsigned>(c,0x50)&1) && At<void*>(c,0x48)==space &&
            proxy && At<void*>(c,0x58)==proxy && (!light || (At<unsigned>(c,0x10C)&1));
    }
};
std::vector<Mover> movers;
void ObserveMover(void* c,bool light) {
    auto proxy=At<void*>(c,0x58);
    if (!proxy || !(At<unsigned>(c,0x50)&1) || At<void*>(c,0x48)!=space) return;
    if (light ? !(At<unsigned>(c,0x10C)&1) : ((int(__thiscall*)(void*))ub::VT(c,0x1D4))(c)!=0) return;
    auto key=Object::get(c);
    // Sync restores the rigid body's component on return. Capture the
    // actual submitted transform now, keeping the last update in a step.
    const Frame f=light ? Frame{At<Matrix>(c,0xA0),{}} : Frame{At<Matrix>(c,0x70),At<Bounds>(c,0xCC)};
    for (auto& t:movers) if (t.component==key) {
        if (!light && proxy!=t.proxy) t.sampled=false;
        if (!t.seen) t.a=t.b;
        t.proxy=proxy; t.seen=true; t.b=f;
        return;
    }
    if (movers.size()<maxTracks) {
        try { movers.push_back({key,proxy,light,true,false,false,{},f}); }
        catch (const std::exception&) { noSceneMemory("scene movers"); }
    }
}
void SendPrimitive(void* c,const Frame& f) {
    auto& transform=At<Matrix>(c,0x70);
    auto& bounds=At<Bounds>(c,0xCC);
    auto& stamp=At<float>(c,0x1AC);
    const float priorStamp=stamp;
    const Frame old{transform,bounds};
    transform=f.transform; bounds=f.bounds;
    update(space,c);
    transform=old.transform; bounds=old.bounds; stamp=priorStamp;
}
void SendMover(Mover& t, const Frame& f) {
    auto c=t.component.ptr;
    if (!t.light) return SendPrimitive(c,f);
    auto& transform=At<Matrix>(c,0xA0);
    auto& inverse=At<Matrix>(c,0x60);
    Matrix inv;
    if (!invert(f.transform,inv)) return;
    Matrix old=transform, back=inverse;
    transform=f.transform; inverse=inv;
    lightUpdate(space,c);
    transform=old; inverse=back;
    t.proxy=At<void*>(c,0x58);
}
void CaptureMovers(bool continuous) {
    for (size_t i=0; i<movers.size();) {
        auto& m=movers[i];
        if (!m.valid() || !m.seen) {
            if (!m.seen && m.moving && m.valid()) SendMover(m,m.b);
            m=movers.back();
            movers.pop_back();
            continue;
        }
        m.moving=continuous && m.sampled && std::memcmp(&m.a.transform,&m.b.transform,sizeof(Matrix)) &&
            length2(m.a.transform.origin()-m.b.transform.origin())<384*384;
        if (m.moving) {
            // Only the combined submission below handles skinned meshes,
            // including the view-relative placement of hands and weapons.
            for (auto& t:tracks) if (t.component==m.component && (t.pair || t.cloth)) { m.moving=false; break; }
        }
        m.sampled=true;
        ++i;
    }
}
Frame Blend(const Frame& x,const Frame& y,float alpha) {
    const auto& u=x.bounds; const auto& v=y.bounds;
    return {pose(x.transform,y.transform,alpha),
            {mix(u.center,v.center,alpha),mix(u.extent,v.extent,alpha),u.radius+(v.radius-u.radius)*alpha}};
}
void Send(Track& t, const Frame& frame, float alpha) {
    void* c=t.component.ptr;
    Matrix& transform=At<Matrix>(c,0x70);
    Bounds& bounds=At<Bounds>(c,0xCC);
    float& stamp=At<float>(c,0x1AC);
    const float priorStamp=stamp;
    const Frame old{transform,bounds};
    transform=frame.transform; bounds=frame.bounds;
    if (!((int(__thiscall*)(void*))ub::VT(c,0x1D4))(c)) update(space,c);
    auto& bones=At<Matrix*>(t.source.ptr,0x240);
    auto keep=bones;
    for (size_t i=0; i<t.after.size(); ++i) scratch[i]=pose(t.before[i],t.after[i],alpha);
    bones=scratch;
    t.skin(t.object,t.lod,c,(char*)c+0x298);
    t.deferred=false;
    bones=keep;
    transform=old.transform; bounds=old.bounds; stamp=priorStamp;
}
} // namespace

void __fastcall ParticleCopy(void* c,void*) {
    if (!collecting || At<void*>(c,0x48)!=space || !At<void*>(c,0x58) || effects.size()>=maxTracks)
        return copyParticles(c);
    auto emitters=At<void**>(c,0x1C0);
    int n=At<int>(c,0x1C4);
    if (!emitters || n<1 || n>maxEmitters) return copyParticles(c);
    Effect e{Object::get(c),At<void*>(c,0x58),holders.size(),0};
    try {
        for (int i=0; i<n; ++i) {
            auto em=emitters[i];
            if (em && At<uintptr_t>(em,0)==glass && At<void*>(em,8)==c)
                e.observe(Glass::read(em));
        }
    } catch (const std::exception&) { noSceneMemory("scene particles"); holders.resize(e.first); return copyParticles(c); }
    copyParticles(c);
    e.consumed();
    try { effects.push_back(e); }
    catch (const std::exception&) { holders.resize(e.first); noSceneMemory("scene particles"); }
}
void __fastcall Primitive(void* scene,void*,void* c) {
    update(scene,c);
    if (collecting && scene==space) ObserveMover(c,false);
}
void __fastcall Light(void* scene,void*,void* c) {
    lightUpdate(scene,c);
    if (collecting && scene==space) ObserveMover(c,true);
}
void __fastcall SkinGPU(void* obj,void*,int lod,void* c,void* morph) {
    if (!collecting || !Observe(gpu,obj,lod,c,morph)) gpu(obj,lod,c,morph);
}
void __fastcall SkinCPU(void* obj,void*,int lod,void* c,void* morph) {
    if (!collecting || !Observe(cpu,obj,lod,c,morph)) cpu(obj,lod,c,morph);
}
void Clear(bool settle) {
    collecting=false;
    auto world=Global<void*>(0x1FFBCA4);
    if (settle && world && space && At<void*>(world,0x40)==space) {
        for (auto& t:tracks) if (t.pair && t.valid()) Send(t,t.b,1);
        for (auto& m:movers) if (m.moving && m.valid()) SendMover(m,m.b);
    }
    effects.clear();
    holders.clear();
    tracks.clear();
    movers.clear();
    player=space=nullptr;
}
void Begin(void* world,void* pawn) {
    if (space!=At<void*>(world,0x40)) Clear(false);
    space=At<void*>(world,0x40);
    player=pawn;
    effects.clear();
    holders.clear();
    collecting=space!=nullptr;
    for (auto& t:tracks) t.seen=false;
    for (auto& m:movers) m.seen=false;
}
void Finish(bool continuous) {
    collecting=false;
    for (size_t i=0; i<tracks.size();) {
        auto& t=tracks[i];
        if (!t.valid() || !t.seen) {
            if (!t.seen && t.pair && t.valid()) Send(t,t.b,1);
            if (i+1!=tracks.size()) t=std::move(tracks.back());
            tracks.pop_back();
            continue;
        }
        void* c=t.component.ptr;
        t.a=t.b;
        t.b={At<Matrix>(c,0x70),At<Bounds>(c,0xCC)};
        t.pair=continuous && !t.cloth && !t.before.empty() &&
            length2(t.a.transform.origin()-t.b.transform.origin())<384*384;
        size_t n=t.after.size();
        t.before.swap(t.after);
        t.after.resize(n);
        std::memcpy(t.after.data(),At<Matrix*>(t.source.ptr,0x240),n*sizeof(Matrix));
        t.changed=t.first ||
            std::memcmp(&t.a,&t.b,sizeof(Frame)) ||
            std::memcmp(t.before.data(),t.after.data(),n*sizeof(Matrix));
        if (t.deferred && (!t.changed || !t.pair)) {
            t.skin(t.object,t.lod,c,(char*)c+0x298);
            t.deferred=false;
        }
        ++i;
    }
    CaptureMovers(continuous);
    if (!continuous) effects.clear();
}
void Submit(const View& a, const View& b, const View& shown, float alpha) {
    if (!space) return;
    if (alpha<1) for (const auto& e:effects) Particles(e,alpha);
    if (tracks.empty() && movers.empty()) return;
    for (auto& m:movers) if (m.moving && m.valid()) {
        Frame f=Blend(m.a,m.b,alpha);
        SendMover(m,f);
        if (ub::Shared().traceSteps) step_trace::Component(m.component.ptr,f.transform,nullptr,nullptr,0);
    }
    const Matrix old=eye(a), now=eye(b), target=eye(shown);
    for (auto& t:tracks) {
        // ClothGlide owns vertex smoothing. CPU skin accepts only the first
        // upload per picture, so keep its step pose on intervening pictures
        // too. A blended upload there would undo part of the previous step.
        if (t.cloth) {
            if (!t.valid()) continue;
            if (At<unsigned>(t.object,0x64)!=Global<unsigned>(0x20186D0) || Global<int>(0x20186D4))
                t.skin(t.object,t.lod,t.component.ptr,(char*)t.component.ptr+0x298);
            if (ub::Shared().traceSteps)
                step_trace::Component(t.component.ptr,t.b.transform,t.mesh,t.after.data(),int(t.after.size()));
            continue;
        }
        if (!t.pair || !t.changed || !t.valid()) continue;
        auto x=t.a, y=t.b;
        if (t.first) {
            x.transform=changeEye(x.transform,old,target);
            y.transform=changeEye(y.transform,now,target);
            x.bounds.center=changeEye(x.bounds.center,old,target);
            y.bounds.center=changeEye(y.bounds.center,now,target);
        }
        Frame f=Blend(x,y,alpha);
        const bool alreadySent=ub::Shared().traceSteps && t.skin==cpu &&
            At<unsigned>(t.object,0x64)==Global<unsigned>(0x20186D0) && !Global<int>(0x20186D4);
        Send(t,f,alpha);
        if (ub::Shared().traceSteps && !alreadySent)
            step_trace::Component(t.component.ptr,f.transform,t.mesh,scratch,int(t.after.size()));
    }
}
} // namespace engine62::scene
