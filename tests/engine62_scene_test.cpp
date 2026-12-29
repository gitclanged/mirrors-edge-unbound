// Exercise the render-copy bookkeeping with private emitter and particle data.
#include "../src/rate/engine62_scene.cpp"
#include <cassert>

ub::Module* ub::steps::Find(const char*) { return nullptr; }
void step_trace::Component(void*,const engine62::Matrix&,void*,const engine62::Matrix*,int) {}

namespace engine62::scene {
namespace {
int released;
void __fastcall Release(void*,void*,int freeMemory) {
    assert(freeMemory==1);
    ++released;
}
struct Fixture {
    alignas(void*) char render[0x20]{}, set[0x48]{}, type[0x70]{};
    alignas(void*) char first[0x160]{}, other[0x160]{};
    void* list[2]{first,other};
    void* destroy=(void*)Release;
    void* buffer=&destroy;
    Fixture() {
        At<void*>(first,0x158)=At<void*>(other,0x158)=type;
        At<void*>(type,0x6C)=render;
        At<void*>(render,0)=type;
        At<void*>(render,4)=set;
        At<void*>(render,8)=list;
        At<int>(render,0xC)=2;
        At<uintptr_t>(set,0)=0x1CC13D0;
        At<int>(set,0x10)=10;
        At<void*>(set,0x3C)=this;
        At<void*>(set,0x40)=type;
        At<void*>(set,0x44)=render;
        Glass::read(first).buffer()=&buffer;
    }
};
void glassTest() {
    Fixture a,b,c,d;
    Glass x=Glass::read(a.other), y=Glass::read(b.other), z=Glass::read(c.other);
    Glass extra=Glass::read(d.other);
    Effect e{};
    for (Glass g : {x,x,y,z,extra}) e.observe(g);
    // A component other than the first registered emitter consumed three
    // outputs. A fourth output was left for another component.
    x.buffer()=y.buffer()=z.buffer()=nullptr;
    e.consumed();
    assert(e.count==3 && holders.size()==3);
    BatchGlass batch;
    assert(!batch.add(e,extra)); // an unrelated pending buffer cannot be taken
    extra.buffer()=nullptr;
    assert(batch.add(e,extra) && batch.n==0);
    assert(batch.add(e,x) && batch.add(e,x) && batch.add(e,y) && batch.n==2);
    int made=0;
    auto build=[&](Glass g){ ++made; g.buffer()=&a.buffer; };
    assert(!batch.prepare(e,build) && made==0); // missing emitter
    At<int>(c.set,0x10)=0;
    assert(!batch.add(e,z));
    At<int>(c.render,0x14)=8; // resting shards only
    assert(batch.add(e,z));
    assert(!batch.prepare(e,[&](Glass g){ if (g!=z) build(g); }));
    assert(made==2 && released==2 && !x.buffer() && !y.buffer() && !z.buffer());
    made=0;
    assert(batch.prepare(e,build) && made==3 && x.buffer() && y.buffer() && z.buffer());
    x.buffer()=y.buffer()=z.buffer()=nullptr; // the normal copy took all three
    batch.discard();
    assert(released==2);
    holders.clear();
}
void arrowTest() {
    struct Particle { Vec old; float pad; Vec pos; } p{{2,-3,4},0,{3,-1,7}};
    Saved s{&p.pos,p.old,p.pos};
    for (float alpha : {0.f,1.e-6f,.25f,1.f}) {
        s.show(alpha);
        assert(length2(p.pos-mix(s.from,s.to,alpha))==0);
        assert(length2((p.pos-p.old)-(s.to-s.from))<1.e-10f);
        s.restore();
        assert(!memcmp(&p.old,&s.from,sizeof(Vec)) && !memcmp(&p.pos,&s.to,sizeof(Vec)));
    }
}
}
}
int main() {
    engine62::scene::arrowTest();
    engine62::scene::glassTest();
}
