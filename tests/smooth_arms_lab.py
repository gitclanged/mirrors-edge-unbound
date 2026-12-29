"""Replay the local 1P package through smooth_arms_test.exe over pipes. No extracted assets on disk."""
import argparse
import ctypes
import struct
import subprocess
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from pkg_reader import UEPackage, parse_skeletal_mesh

ctypes.windll.kernel32.SetPriorityClass(-1, 0x4000)  # BelowNormal (reader selects idle on import)
vertex = np.dtype([("p","3f"),("t","4u1"),("n","4u1"),("b","4u1"),("w","4u1"),("uv","2e")])
posed = np.dtype([("p","3f"),("t","4u1"),("n","4u1"),("uv","6f")])
eye = np.eye(4)


def read(pkg, name):
    export = next(e for e in pkg.exports if e["name"] == "SK_" + name + "Body")
    g = parse_skeletal_mesh(pkg, export, True)["lods"][0]["geom"]
    v = np.zeros(len(g["positions"]), vertex)
    v["p"], v["uv"] = g["positions"], g["uv0"]
    v["b"], v["w"] = g["inf_bones"], g["inf_weights"]
    for k, d in (("n","tangent_z"), ("t","tangent_x")):
        v[k] = np.rint((g[d]+1)*127.5)
    assert v.tobytes() in pkg.data and g["indices"].tobytes() in pkg.data
    g["v"] = v
    return g


def encode(g):
    raw = bytearray(g["v"].tobytes() + g["indices"].tobytes())
    for s, c in zip(g["sections"], g["chunks"]):
        raw.extend(struct.pack("<HHIH2x4I", s["mat_idx"], s["chunk_idx"], s["first_idx"], s["num_tris"],
                               c["base_vertex"], c["num_rigid"], c["num_soft"], c["max_influences"]))
        raw.extend(np.asarray(c["bone_map"], "u2").tobytes())
    return raw


def edges(g):
    f = g["indices"].reshape(-1,3)
    return np.unique(np.sort(f[:,[[0,1],[1,2],[2,0]]].reshape(-1,2)),axis=0).T


def alternative(g):
    # Same edge count, UVs and palette sizes for timing the extra skinning in b.
    # Only relative cost matters here. Omit curvature and morph expansion.
    v = g["v"]
    chunks, data, offset = [], [], 0
    x, y = edges(g)
    for c in g["chunks"]:
        start = c["base_vertex"]
        end = start+c["num_rigid"]+c["num_soft"]
        a, b = np.array([x,y])[:, (x>=start)&(x<end)]
        m = v[a].copy()
        m["p"] = (v["p"][a]+v["p"][b])*.5
        m["uv"] = (v["uv"][a].astype("f")+v["uv"][b])*.5
        w = np.zeros((len(a),c["bone_map_len"]),"f")
        for t in (a,b):
            np.add.at(w,(np.arange(len(a))[:,None],v["b"][t]),v["w"][t]*.5)
        m["b"] = np.argsort(-w,axis=1)[:,:4]
        kept = np.take_along_axis(w,m["b"],1)
        scaled = np.rint(kept * 255/kept.sum(1)[:,None]).astype(int)
        scaled[:,0] += 255-scaled.sum(1)
        m["w"] = scaled
        both = np.concatenate((v[start:end],m))
        rigid = both["w"][:,0]==255
        data.extend([both[rigid],both[~rigid]])
        chunks.append(dict(c,base_vertex=offset,num_rigid=rigid.sum(),num_soft=(~rigid).sum(),max_influences=4))
        offset += len(both)
    return encode(dict(g,v=np.concatenate(data),chunks=chunks))


def skeleton(g):
    bind = []
    for i, bone in enumerate(g["bones"]):
        x,y,z,w = bone["quat"]
        t = eye.copy()
        t[:3,:3] = [[1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w)],
                    [2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)],
                    [2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)]]
        t[:3,3] = bone["pos"]
        bind.append(bind[bone["parent"]]@t if i else t)
    return np.array(bind)


def rotations(g):
    # Rotate in joint-local coordinates about the actual rest-pose pivots.
    bind = skeleton(g)
    inv = np.linalg.inv(bind)
    def pose(angles):
        out = []
        for i, bone in enumerate(g["bones"]):
            t = out[bone["parent"]] if i else eye
            if i in angles:
                k, angle = angles[i]
                a, b = (k+1)%3, (k+2)%3
                r = eye.copy()
                r[a,a] = r[b,b] = np.cos(angle)
                r[b,a],r[a,b] = np.sin(angle), -np.sin(angle)
                t = t @ bind[i] @ r @ inv[i]
            out.append(t)
        return np.array(out, dtype="f")
    yield pose({})
    bones = sorted(set(b for c in g["chunks"] for b in c["bone_map"]))
    for bone in bones:
        for axis in range(3):
            for angle in (-.35,.35):
                yield pose({bone:(axis,angle)})
    for k in range(1,25):
        # Coordinated bends plus roll. These are synthetic poses, not recorded moves.
        t = k/24
        if len(g["v"]) == 4037:
            angles = {18:(1,1.15*t),47:(1,-1.15*t),19:(0,.9*t),48:(0,-.9*t)}
            for b in bones:
                if "Hand" in g["bones"][b]["name"] and g["bones"][b]["name"][-1] in "123":
                    angles[b] = (2,.8*t)
        else:
            angles = {5:(1,1.4*t),11:(1,.7*t),4:(1,-t),10:(1,-.5*t),6:(1,-.4*t),12:(1,-.15*t)}
        yield pose(angles)


def shapes(pkg, g):
    for e in pkg.exports:
        if pkg.class_name(e["class_idx"]) != "MorphTarget":
            continue
        r,_ = pkg.start_export_reader(e)
        assert r.i32()==1
        d = np.frombuffer(r.bytes(18*r.i32()),dtype=[("p","3f"),("n","4u1"),("i","u2")])
        if r.i32() != len(g["v"]):
            continue
        v = g["v"].copy()
        v["p"][d["i"]] += d["p"]
        z = v["n"][d["i"],:3].astype("f")+d["n"][:,:3]-255
        v["n"][d["i"],:3] = np.rint(unit(z)*127.5+127.5)
        yield v


def unit(x):
    return x/np.maximum(np.linalg.norm(x,axis=-1,keepdims=True),1e-12)


def normals(p,f):
    a,b,c = p[f].transpose(1,0,2)
    return np.cross(b-a,c-a)


class Verify:
    def __init__(self,g,f):
        self.f, self.orig, self.n = f,g["indices"].reshape(-1,3),len(g["v"])
        mapping = np.empty((len(edges(g)[0]),2),dtype=int)
        split = f.reshape(-1,4,3)[:,3,:].astype(int)-self.n
        mapping[split] = self.orig[:,[[0,1],[1,2],[2,0]]]
        self.a,self.b = mapping.T
        _,ids,inv = np.unique(g["v"]["p"],axis=0,return_index=True,return_inverse=True)
        _,i,j = np.unique(np.sort(np.column_stack((inv[self.a],inv[self.b]))),axis=0,return_index=True,return_inverse=True)
        self.same = np.r_[ids[inv],self.n+i[j]]
        self.reversed = set()
        self.count, self.worst, self.flips, self.bad = 0,0,0,0
        assert len(f)==4*len(self.orig) and f.max()==len(self.same)-1
        assert np.array_equal(self.orig, f.reshape(-1,4,3)[:,np.arange(3),np.arange(3)])

    def check(self,p):
        assert np.isfinite(p).all()
        different = (p.view("u4") != p[self.same].view("u4")).any(1)
        assert not different.any(), "seam"
        n = normals(p,self.orig)
        child = normals(p,self.f).reshape(-1,4,3)
        assert np.all((child*child).sum(2)>1e-16), "degenerate child"
        flips = ((child*n[:,None,:]).sum(2)<=0).sum()
        self.reversed.update(np.flatnonzero(((child*n[:,None,:]).sum(2)<=0).any(1)).tolist())
        self.flips += flips
        self.bad += bool(flips)
        d = np.linalg.norm(p[self.n:]-(p[self.a]+p[self.b])*.5,axis=1)
        if not self.count:
            print("bind moved", (d>.001).sum(),"of",len(d),"max cm",d.max(),"flips",flips)
            assert not flips and d.max()<.181
        self.worst = max(self.worst,d.max())
        self.count += 1

    def report(self):
        print("reversed parents",len(self.reversed),sorted(self.reversed)[:40])
        print(self.n, "poses",self.count,"bit-identical seam pairs",np.count_nonzero(self.same!=np.arange(len(self.same))),
              "flipped children",self.flips,"in",self.bad,"poses. Worst midpoint deviation in cm",self.worst)


def lower(g,f,v):
    verify = Verify(g,f)
    assert np.array_equal(v[:verify.n],g["v"])
    assert np.all(v["w"].sum(1)==255)
    bone = np.zeros_like(v["b"])
    for c,s in zip(g["chunks"],g["sections"]):
        faces = f[s["first_idx"]*4//3:][:s["num_tris"]*4]
        ids = np.unique(faces)
        bone[ids] = np.array(c["bone_map"])[v["b"][ids]]
    assert np.allclose(v["uv"][verify.n:].astype("f"),(v["uv"][verify.a].astype("f")+v["uv"][verify.b])*.5,atol=.00025)
    for r in rotations(g):
        m = (r[bone,:,:]*(v["w"].astype("f")/255)[:,:,None,None]).sum(axis=1)
        p = (m[:,:3,:3]@v["p"][:,:,None])[:,:,0]+m[:,:3,3]
        verify.check(p)
    verify.report()


def raster(p,n,f,axes,center,span,width,height,wire):
    # Orthographic, two samples per axis. Ray/triangle barycentrics in screen coordinates.
    w,h = width*2,height*2
    points = (p-center)@axes.T*(w/span)+[w*.5,h*.5,0]
    normals = n@axes.T
    z = np.full((h,w),-np.inf)
    pixels = np.empty((h,w,3),"f")
    pixels[:] = np.linspace([36,49,62],[14,23,34],h)[:,None,:]
    triangles = points[f]
    lo = np.maximum(0,np.ceil(triangles.min(1)[:,:2]).astype(int))
    hi = np.minimum([w-1,h-1],np.floor(triangles.max(1)[:,:2]).astype(int))
    for t in np.flatnonzero((lo<=hi).all(1)):
        a,b,c = triangles[t]
        ba,ca = b-a,c-a
        d = ba[0]*ca[1]-ba[1]*ca[0]
        if abs(d)<1e-6:
            continue
        x,y = lo[t]
        X,Y = hi[t]+1
        u,v = np.arange(x,X)-a[0], np.arange(y,Y)[:,None]-a[1]
        wb,wc = (u*ca[1]-v*ca[0])/d,(v*ba[0]-u*ba[1])/d
        wa = 1-wb-wc
        depth = a[2]+ba[2]*wb+ca[2]*wc
        buf = z[y:Y,x:X]
        mask = (wa>=0)&(wb>=0)&(wc>=0)&(depth>buf)
        if not mask.any():
            continue
        buf[mask] = depth[mask]
        weights = np.stack([wa[mask],wb[mask],wc[mask]],axis=1)
        normal = unit(weights@normals[f[t]])
        key = np.maximum(0,normal@unit(np.array([-.7,-.6,.8])))
        rim = np.maximum(0,normal@unit(np.array([.8,.1,-.3])))
        shade = (.37+.65*key[:,None])*[244,192,152]+rim[:,None]**2*[85,102,128]
        if wire:
            lengths = np.linalg.norm(np.array([b-c,ca,ba])[:,:2],axis=1)
            dist = (weights*abs(d)/np.maximum(lengths,1e-8)).min(1)
            shade *= (.3+.7*np.clip(dist,0,1))[:,None]
        pixels[y:Y,x:X][mask] = shade
    return Image.fromarray(np.clip(pixels,0,255).astype("u1")).resize((width,height),Image.Resampling.LANCZOS),np.isfinite(z)


def render(top, f, v, build):
    bind = skeleton(top)
    forward = unit(bind[24,:3,3]-bind[22,:3,3])
    side = unit(bind[34,:3,3]-bind[30,:3,3])
    toward = unit(np.cross(forward,side))
    right = unit(np.cross(toward,forward))
    axes = np.array([right,-forward,toward])
    palm = bind[22,:3,3]+forward*2
    tip = bind[24,:3,3]+forward*1.1
    p,n = v["p"],unit(v["n"][:,:3].astype("f")-127.5)
    panel = Image.new("RGB",(1456,1300),"#101721")
    draw = ImageDraw.Draw(panel)
    def label(x,y,size,text,color="#eef4fc"):
        draw.text((x,y),text,fill=color,font=ImageFont.truetype("segoeui.ttf",size))
    label(24,8,30,"Faith   /   First-person hand in the reference pose")
    masks = []
    for j,(mesh,caption) in enumerate([(top["indices"].reshape(-1,3),"Original"),(f,"Smooth arms")]):
        x = 24+j*712
        label(x,64,24,f"{caption}    {len(mesh):,} triangles", "#92d5ef")
        image,mask = raster(p,n,mesh,axes,palm,16,696,666,False)
        masks.append(mask)
        panel.paste(image,(x,112))
        detail,_ = raster(p,n,mesh,axes,tip,5.4,696,420,True)
        panel.paste(detail,(x,794))
    label(24,1231,22,"Matched orthographic views with neutral shading. The lower panels show the fingertip mesh.", "#bdc9d9")
    panel.save(build/"smooth_arms_hand.png")
    print("hand silhouette XOR/union",np.count_nonzero(masks[0]^masks[1])/np.count_nonzero(masks[0]|masks[1]))



def run():
    parser = argparse.ArgumentParser()
    parser.add_argument("package")
    parser.add_argument("build",type=Path)
    parser.add_argument("--bench",action="store_true")
    parser.add_argument("--gpu",nargs=2,metavar=("D3D9_DLL","SM3_CACHE"))
    args = parser.parse_args()
    pkg = UEPackage(args.package)
    top, bottom = read(pkg,"Upper"), read(pkg,"Lower")
    morphs = list(shapes(pkg,top))
    assert len(morphs)==4
    poses = list(rotations(top))
    replay = [(r,top["v"]) for r in poses] + [(r,v) for v in morphs for r in (poses[0],*poses[-24:])]
    payload = encode(bottom)+encode(top)+struct.pack("<I",len(replay))
    for r,v in replay:
        payload.extend(r.transpose(0,2,1).tobytes())
        payload.extend(v.tobytes())
    if args.bench:
        payload.extend(alternative(top))
    if args.gpu:
        payload = encode(bottom)+encode(top)+struct.pack("<I",1)+poses[0].tobytes()+top["v"].tobytes()
    done = subprocess.run([args.build/"smooth_arms_test.exe","bench" if args.bench and not args.gpu else "lab",*(args.gpu or [])],
                          input=payload,stdout=subprocess.PIPE)
    if done.returncode:
        raise RuntimeError(done.stdout[-140:])
    if args.gpu:
        return
    raw = memoryview(done.stdout)
    def take(n,dtype):
        nonlocal raw
        a = np.frombuffer(raw,dtype,count=n)
        raw = raw[a.nbytes:]
        return a
    f = take(5378*12,"u2").reshape(-1,3)
    lower(bottom,f,take(11600,vertex))
    f = take(6876*12,"u2").reshape(-1,3)
    verify = Verify(top,f)
    for i in range(len(replay)):
        v = take(14935,posed)
        verify.check(v["p"])
        if i==0:
            uv = v["uv"]
            assert np.allclose(uv[verify.n:,:2],(uv[verify.a,:2]+uv[verify.b,:2])*.5,atol=.00001)
            preview = v
    verify.report()
    assert not verify.flips
    assert not raw
    render(top, f, preview, args.build)


if __name__=="__main__":
    run()
