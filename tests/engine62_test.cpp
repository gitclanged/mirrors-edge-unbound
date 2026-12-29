#include "../src/rate/engine62_pose.h"
#include <cassert>
#include <limits>

using namespace engine62;
namespace {
bool close(Vec a,Vec b) { return length2(a-b)<1e-6f; }
void rates() {
    for (int hz : {30, 60, 62, 63, 144, 200, 1000, 2048}) {
        Clock c;
        int ticks=0;
        double last=-1;
        for (int n=1; n<=hz*60; ++n) {
            Batch b=c.advance(1./hz);
            assert(!b.cut && b.count>=0 && b.count<=4 && 0<=b.alpha && b.alpha<=1);
            ticks+=b.count;
            assert(std::abs(ticks+c.rest-n*62./hz)<1e-8);
            assert(ticks+b.alpha>=last);
            if (hz<=62) assert(b.alpha==1);
            last=ticks+b.alpha;
        }
        assert(ticks==62*60);
    }
    Clock c;
    for (int i=0; i<2000; ++i) assert(c.advance(step).count==1);
    assert(c.advance(ub::kStockDt/4).count==0);
    auto longFrame=c.advance(ub::kStockDt*9);
    assert(longFrame.count==1 && longFrame.cut && longFrame.alpha==1 && c.rest==0);
    assert(std::abs(longFrame.interval-9.25*ub::kStockDt)<1e-12);
    auto fast=c.advance(ub::kStockDt/4);
    assert(fast.count==0 && fast.alpha==1);
    assert(c.advance(ub::kStockDt*.6).count==0);
    assert(c.advance(ub::kStockDt*.2).count==1);
    assert(c.advance(-1).cut && c.rest==0);
    assert(c.advance(std::numeric_limits<double>::quiet_NaN()).cut);
    Clock stalls;
    double real=0,world=0;
    unsigned seed=23;
    for (int i=0; i<100000; ++i) {
        seed=1664525u*seed+1013904223u;
        const double dt=(seed%((i%7) ? 65000 : 370000)+1)*1e-6;
        const double due=dt+stalls.rest*ub::kStockDt;
        const Batch b=stalls.advance(dt);
        real+=dt;
        world+=b.interval*b.count;
        assert(std::abs(world+stalls.rest*ub::kStockDt-real)<1e-8);
        if (due>=5*ub::kStockDt+1e-10) {
            assert(b.count==1 && b.interval==due && b.cut && b.alpha==1 && stalls.rest==0);
        } else if (due<5*ub::kStockDt-1e-10) {
            assert(b.count<=4 && !b.cut && b.interval==ub::kStockDt);
        }
    }
    const Batch four=Clock{}.advance(4*ub::kStockDt);
    assert(four.count==4 && !four.cut);
    const Batch five=Clock{}.advance(5*ub::kStockDt);
    assert(five.count==1 && five.cut);
    // The game clamps after applying slow motion, not at the input.
    assert(Clock{}.advance(.6).interval==.6);
    Clock jitter;
    int ticks=0;
    double elapsed=0,last=-1;
    for (int i=0; i<10000; ++i) {
        double dt=.0003+(i*7919%2603)*.00001;
        elapsed+=dt;
        auto b=jitter.advance(dt);
        ticks+=b.count;
        assert(!b.cut && ticks+b.alpha>=last);
        last=ticks+b.alpha;
        assert(std::abs(ticks+jitter.rest-elapsed/ub::kStockDt)<1e-7);
    }
}
void stick() {
    StickAxis longTurn;
    longTurn.consume(1,0,.5f,false);
    assert(std::abs(longTurn.hitch(0,.5f,10*ub::kStockDt)-.05f)<1e-7);
    assert(longTurn.pending==0);
    StickAxis axis;
    axis.consume(1,0,.25f,false);
    axis.consume(0,.25f,.7f,false);
    assert(axis.pending==.25f);
    assert(axis.consume(0,.7f,.1f,true)==.25f && axis.pending==0);
    assert(std::abs(axis.consume(-1,.1f,.2f,true)+.9f)<1e-6f);
    assert(std::abs(axis.pending+.2f)<1e-6f);
    for (Acceleration curve : {Acceleration{.65f,true},Acceleration{1,true},Acceleration{0,false}}) {
        for (float x : {-1.f,-.75f,0.f,.4f,.9f,1.f}) {
            assert(curve.inverse(curve.apply(x),x)==x);
            float mixed=.65f*curve.apply(x)+.35f*curve.apply(1);
            assert(std::abs(curve.apply(curve.inverse(mixed,1))-mixed)<1e-5f);
        }
    }
}
void camera() {
    Sample a{{{10,10,10},{10,32760,0},85},{12,32760,0},true};
    Sample b{{{16,14,18},{22,-32760,-10},89},{22,-32760,0},true};
    assert(!cut(a.view,b.view));
    // Grab (move 3) keeps the teleport bit while hanging. Contacts during
    // ordinary movement and small corrections must also stay continuous.
    assert(!displaced(true,{1,2,3},{1,2,3}));
    assert(!displaced(true,{1,2,3},{1,2,4}));
    assert(!displaced(true,{1,2,3},{25,34,3}));
    assert(!displaced(true,{0,0,0},{0,128,0}));
    assert(displaced(true,{1,2,3},{100,102,3}));
    assert(!displaced(false,{0,0,0},{0,200,0}));
    auto mid=picture(a,b,.5f,{-4,50,0});
    assert(close(mid.pos,{13,12,14}) && mid.fov==87);
    assert(mid.rot.yaw==-32710 && mid.rot.pitch==17 && mid.rot.roll==-5);
    b.free=false;
    assert(picture(a,b,.5f,{-4,50,0}).rot.yaw==-32768);
    b.view.fov=110; assert(cut(a.view,b.view));
    b.view.fov=85; b.view.pos.z+=420; assert(cut(a.view,b.view));
    b.view.pos=a.view.pos; b.view.rot.yaw=0; assert(cut(a.view,b.view));
}
void bones() {
    auto a=eye({{7,8,9},{0,0,0},85});
    auto b=eye({{17,12,11},{2048,8192,-4096},85});
    assert(close(changeEye(a,b,a).origin(),changeEye(a.origin(),b,a)));
    auto f=changeEye(a,a,b);
    for (int i=0; i<4; ++i) assert(close(f.r[i].v,b.r[i].v));
    auto m=pose(a,b,.5f);
    assert(close(m.origin(),{12,10,10}));
    assert(std::abs(dot(m.r[0].v,m.r[1].v))<1e-5f);
    for (int i=0; i<3; ++i) assert(std::abs(length2(m.r[i].v)-1)<1e-5f);
    m.r[1].v=m.r[1].v*-2;
    Matrix inv;
    assert(invert(m,inv));
    const Vec p{4,7,21};
    assert(close(inv.origin()+inv.rotate(m.origin()+m.rotate(p)),p));
    assert(!invert({},inv));
}
}
int main() { rates(); stick(); camera(); bones(); }
