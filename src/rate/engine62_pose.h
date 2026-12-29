#pragma once
#include "engine62.h"

namespace engine62 {
// UE3 uses row vectors. These are copies, never references to animation data.
struct Row { Vec v; float w; };
struct Matrix {
    Row r[4];
    Vec& origin() { return r[3].v; }
    Vec origin() const { return r[3].v; }
    Vec rotate(Vec v) const { return r[0].v*v.x + r[1].v*v.y + r[2].v*v.z; }
    Vec unrotate(Vec v) const { return {dot(v,r[0].v), dot(v,r[1].v), dot(v,r[2].v)}; }
};
static_assert(sizeof(Matrix)==64);
inline Matrix eye(const View& v) {
    constexpr float unit = 6.28318530718f/65536;
    const float p=unit*angle(v.rot.pitch), y=unit*angle(v.rot.yaw), r=unit*angle(v.rot.roll);
    const float sp=std::sin(p), cp=std::cos(p), sy=std::sin(y), cy=std::cos(y), sr=std::sin(r), cr=std::cos(r);
    return {{{{cp*cy,cp*sy,sp},0}, {{sr*sp*cy-cr*sy,sr*sp*sy+cr*cy,-sr*cp},0},
             {{-cr*sp*cy-sr*sy,sr*cy-cr*sp*sy,cr*cp},0}, {v.pos,1}}};
}
inline Vec changeEye(Vec p, const Matrix& before, const Matrix& after) {
    return after.origin()+after.rotate(before.unrotate(p-before.origin()));
}
inline Matrix changeEye(Matrix m, const Matrix& before, const Matrix& after) {
    for (int i=0; i<3; ++i) m.r[i].v=after.rotate(before.unrotate(m.r[i].v));
    m.origin()=changeEye(m.origin(),before,after);
    return m;
}
inline Vec cross(Vec a, Vec b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
inline bool invert(const Matrix& m, Matrix& out) {
    Vec a=m.r[0].v, b=m.r[1].v, c=m.r[2].v;
    Vec u=cross(b,c), v=cross(c,a), w=cross(a,b);
    const float d=dot(a,u);
    if (!(std::abs(d)>1e-12f)) return false;
    out={{{{u.x/d,v.x/d,w.x/d},0},{{u.y/d,v.y/d,w.y/d},0},{{u.z/d,v.z/d,w.z/d},0},{{},1}}};
    out.origin()=out.rotate(m.origin())*-1;
    return true;
}
// Normalise the blended basis, keeping each scale and handedness. If an
// axis collapses or changes sign, take the new transform at the cut.
inline Matrix pose(const Matrix& a, const Matrix& b, float t) {
    if (t<=0) return a;
    if (t>=1) return b;
    Matrix m=b;
    float scale2[3];
    for (int i=0; i<3; ++i) {
        const Vec u=a.r[i].v, v=b.r[i].v;
        scale2[i]=length2(u)+(length2(v)-length2(u))*t;
        if (!(scale2[i]>1e-10f) || dot(u,v)<0) return b;
        m.r[i].v=mix(u,v,t);
    }
    auto& x=m.r[0].v; auto& y=m.r[1].v; auto& z=m.r[2].v;
    Vec normal=cross(x,y);
    if (!(length2(normal)>1e-16f)) return b;
    y=cross(normal,x);
    z=normal*(dot(normal,z)<0 ? -1.f : 1.f);
    for (int i=0; i<3; ++i) {
        auto& v=m.r[i].v;
        v=v*std::sqrt(scale2[i]/length2(v));
    }
    m.origin()=mix(a.origin(),b.origin(),t);
    return m;
}
} // namespace engine62
