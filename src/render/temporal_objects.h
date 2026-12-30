#pragma once

// Render thread only. Captured immediately after the dynamic base draw.
// No actor enumeration, readback, or dependence on simulation tick order.
namespace temporal::objects {
template<class T> void Drop(T*& p) { if (p) p->Release(); p = nullptr; }

IDirect3DVertexDeclaration9 *decl, *skinDecl;
IDirect3DVertexShader9 *vs, *skinVS;
IDirect3DTexture9* palette;
IDirect3DPixelShader9* ps;
IDirect3DDevice9* device;
constexpr unsigned limit = 128;
using Bones = std::array<float,225*4>;

// Both smooth and stock CPU skin uploads end here before swapping buffers.
// Retain a previous stream only until the next write to that buffer.
struct Upload { uintptr_t address; unsigned serial; } uploads[1024];
Upload& Slot(uintptr_t address) {
    unsigned slot=((address>>5) ^ (address>>14)) & 1023;
    for (unsigned i=0;i<4;++i) {
        auto& entry=uploads[(slot+i)&1023];
        if (!entry.address || entry.address==address) return entry;
    }
    return uploads[slot];
}
unsigned Serial(void* vb) {
    auto& s = Slot(uintptr_t(vb));
    return s.address==uintptr_t(vb) ? s.serial : 0;
}
#ifndef TEMPORAL_TEST
void __fastcall Uploaded(void* buffer) {
    static unsigned serial;
    auto address = At<uintptr_t>(buffer,0x14)-4;
    Slot(address) = {address,++serial};
}
void* flip;
// Cloth has a separate copy path into the other member of the same pair.
using ClothFn = void(__thiscall*)(void*,void*,unsigned);
ClothFn cloth;
void __fastcall Cloth(void* self, void*, void* source, unsigned bytes) {
    auto buffer=static_cast<char*>(self)+(At<unsigned>(self,0x4C0)==1 ? 0x480 : 0x4A0);
    cloth(self,source,bytes);
    Uploaded(buffer);
}
__declspec(naked) void UploadHere() {
    __asm {
        mov ecx, [esp+18h]
        call Uploaded
        jmp dword ptr [flip]
    }
}
#endif

struct Stream {
    IDirect3DVertexBuffer9* vb;
    UINT offset, stride;
    bool Read(IDirect3DDevice9* d, unsigned i) {
        return SUCCEEDED(d->GetStreamSource(i,&vb,&offset,&stride));
    }
    bool Bind(IDirect3DDevice9* d, unsigned i) const {
        return SUCCEEDED(d->SetStreamSource(i,vb,offset,stride));
    }
};

struct Section {
    void *owner, *material, *source;
    unsigned group, first, triangles, min, vertices;
    IDirect3DIndexBuffer9* ib;
    Stream stream;
    unsigned serial;
    Matrix projection;
    Matrix world;
    Bones bones;
    bool gpu, cpu, ambiguous;
    D3DVIEWPORT9 viewport;
    DWORD cull;
    void Release() { Drop(ib); Drop(stream.vb); }
    bool Matches(const Section& s) const {
        return owner && owner==s.owner && material==s.material && source==s.source && group==s.group &&
            first==s.first && triangles==s.triangles && min==s.min && vertices==s.vertices &&
            ib==s.ib && stream.stride==s.stream.stride && stream.offset==s.stream.offset &&
            gpu==s.gpu && cpu==s.cpu && (cpu || stream.vb==s.stream.vb);
    }
};
struct Picture {
    Section list[limit];
    unsigned n;
    void Clear() { while (n) list[--n].Release(); }
    const Section* Find(const Section& s) const {
        if (s.ambiguous) return nullptr;
        const Section* match = nullptr;
        for (unsigned i=0;i<n;++i) if (s.Matches(list[i])) {
            if (match || list[i].ambiguous) return nullptr;
            match = &list[i];
        }
        if (match && s.cpu && (!s.serial || !match->serial || match->serial!=Serial(match->stream.vb))) return nullptr;
        return match;
    }
} pictures[2];
Picture *now = pictures, *last = pictures+1;
// Failed and duplicate draws can vastly outnumber retained sections in a
// glass burst. Bound the D3D probes as well as storage and replay per view.
constexpr unsigned probeLimit = 4*limit;
unsigned processed, probes;
bool rejectAll;
bool TakeProbe() {
    if (rejectAll) return false;
    if (now->n>=limit || probes>=probeLimit) {
        rejectAll=true;
        return false;
    }
    ++probes;
    return true;
}
bool Pending() { return !rejectAll && processed<now->n; }
void Begin(bool valid) {
    rejectAll=false;
    processed=probes=0;
    now->Clear();
    if (!valid) last->Clear();
}
void Finish(bool ok) {
    last->Clear();
    if (ok && !rejectAll) std::swap(now,last);
    else now->Clear();
}

#ifndef TEMPORAL_TEST
struct Layout {
    IDirect3DVertexShader9* shader;
    int vp, world, bones;
    IDirect3DVertexDeclaration9* validated = nullptr;
    void Release() { Drop(shader); Drop(validated); }
};
Layout layouts[128];
unsigned count, victim;
Layout Inspect(IDirect3DVertexShader9* shader) {
    Layout result{shader,-1,-1,-1};
    static DWORD code[16384];
    UINT size=sizeof code;
    if (FAILED(shader->GetFunction(code,&size)) || size<44 || size>sizeof code ||
        code[0]!=D3DVS_VERSION(3,0) || (code[1]&65535)!=D3DSIO_COMMENT ||
        code[2]!=MAKEFOURCC('C','T','A','B')) return result;
    unsigned words=code[1]>>16;
    if (words<8 || words>size/4-3 || code[3]!=28) return result;
    const auto t=reinterpret_cast<const char*>(code+3);
    unsigned bytes=4*words-4, start=code[7], n=code[6];
    if (start>bytes || n>(bytes-start)/20) return result;
    for (unsigned i=0;i<n;++i) {
        auto p=t+start+i*20;
        auto off=At<unsigned>(p,0);
        if (off>=bytes || !memchr(t+off,0,bytes-off) || At<uint16_t>(p,4)!=2) continue;
        auto name=t+off;
        unsigned slot=At<uint16_t>(p,6), regs=At<uint16_t>(p,8);
        if (slot+regs>256) continue;
        if (!strcmp(name,"ViewProjectionMatrix") && regs==4) result.vp=slot;
        if (!strcmp(name,"LocalToWorld") && regs==4) result.world=slot;
        if (!strcmp(name,"BoneMatrices") && regs==225) result.bones=slot;
    }
    return result;
}
Layout* Shader(IDirect3DDevice9* d) {
    IDirect3DVertexShader9* shader=nullptr;
    if (FAILED(d->GetVertexShader(&shader)) || !shader) return nullptr;
    for (unsigned i=0;i<count;++i) if (layouts[i].shader==shader) {
        shader->Release();
        return &layouts[i];
    }
    // Material variants can accumulate across chapters without a device reset.
    unsigned slot;
    if (count<std::size(layouts)) slot=count++;
    else {
        slot=victim;
        victim=(victim+1)%std::size(layouts);
        layouts[slot].Release();
    }
    layouts[slot]=Inspect(shader);
    return &layouts[slot];
}

// POSITION0 must be a contiguous float3. The GPU factory additionally binds
// four byte indices and normalized weights. Ignore other vertex factories.
bool Positions(IDirect3DVertexDeclaration9* declaration, bool gpu) {
    D3DVERTEXELEMENT9 elements[MAXD3DDECLLENGTH+1];
    UINT n=MAXD3DDECLLENGTH+1;
    HRESULT result=declaration->GetDeclaration(elements,&n);
    if (FAILED(result) || n<2 || n>MAXD3DDECLLENGTH+1) return false;
    unsigned found=0;
    for (unsigned i=0;i+1<n;++i) {
        auto e=elements[i];
        if (e.Stream || e.Method || e.UsageIndex) continue;
        if (e.Usage==D3DDECLUSAGE_POSITION && e.Type==D3DDECLTYPE_FLOAT3 && !e.Offset) found|=1;
        if (e.Usage==D3DDECLUSAGE_BLENDINDICES && e.Type==D3DDECLTYPE_UBYTE4 && e.Offset==20) found|=2;
        if (e.Usage==D3DDECLUSAGE_BLENDWEIGHT && e.Type==D3DDECLTYPE_UBYTE4N && e.Offset==24) found|=4;
    }
    return found==(gpu ? 7u : 1u);
}
bool Validate(IDirect3DDevice9* d, Layout& layout) {
    IDirect3DVertexDeclaration9* declaration=nullptr;
    if (FAILED(d->GetVertexDeclaration(&declaration)) || !declaration) return false;
    if (declaration==layout.validated) { declaration->Release(); return true; }
    if (!Positions(declaration,layout.bones>=0)) { declaration->Release(); return false; }
    Drop(layout.validated);
    layout.validated=declaration;
    return true;
}
bool Collect(void* mesh, void* owner, Section& s) {
    auto d=draw.dev;
    auto layout=Shader(d);
    if (!layout || layout->vp<0 || layout->world<0 || !s.stream.Read(d,0) || !s.stream.vb) return false;
    s.group=(At<unsigned>(mesh,0xCC)>>9)&7;
    s.gpu=layout->bones>=0;
    s.cpu=!s.gpu && s.stream.stride==44;
    s.serial=s.cpu ? Serial(s.stream.vb) : 0;
    if (!s.group || (s.gpu ? s.stream.stride<28 : !s.cpu && s.stream.stride!=12)) return false;
    if (!Validate(d,*layout) || FAILED(d->GetIndices(&s.ib)) || !s.ib ||
        FAILED(d->GetViewport(&s.viewport)) || FAILED(d->GetRenderState(D3DRS_CULLMODE,&s.cull))) return false;
    s.owner=owner;
    s.source=At<void*>(mesh,0);
    s.material=At<void*>(mesh,0x18);
    s.first=At<unsigned>(mesh,0xB0);
    s.triangles=At<unsigned>(mesh,0xB4);
    s.min=At<unsigned>(mesh,0xB8);
    s.vertices=At<unsigned>(mesh,0xBC)-s.min+1;
    if (!s.triangles || s.triangles>(UINT_MAX-s.first)/3 || !s.vertices || s.vertices>65536 ||
        s.viewport.X || s.viewport.Y ||
        s.viewport.Width!=draw.frame.camera.w || s.viewport.Height!=draw.frame.camera.h ||
        FAILED(d->GetVertexShaderConstantF(layout->vp,s.projection.data(),4))) return false;
    if (FAILED(d->GetVertexShaderConstantF(layout->world,s.world.data(),4))) return false;
    if (s.gpu && FAILED(d->GetVertexShaderConstantF(layout->bones,s.bones.data(),225))) return false;
    // Some group 2 sections are submitted twice. Reject ambiguous instances.
    s.ambiguous=false;
    for (unsigned i=0;i<now->n;++i) {
        auto& same=now->list[i];
        if (!s.Matches(same)) continue;
        if (same.world==s.world && same.projection==s.projection &&
            (!s.gpu || same.bones==s.bones) && (!s.cpu || s.stream.vb==same.stream.vb)) return false;
        same.ambiguous=s.ambiguous=true;
    }
    return true;
}
using BaseDraw = int(__cdecl*)(void*,unsigned,void*,unsigned,unsigned,void*,void*);
int __cdecl Dynamic(void* view, unsigned group, void* mesh, unsigned side, unsigned flag, void* owner, void* hit) {
    int ok=((BaseDraw)0x105FEA0)(view,group,mesh,side,flag,owner,hit);
    if (ok && draw.view && view==draw.view && TakeProbe()) {
        auto& s=now->list[now->n];
        if (Collect(mesh,owner,s)) ++now->n;
        else s.Release();
    }
    return ok;
}

unsigned rows;
void Reset() {
    last->Clear();
    now->Clear();
    while (count) layouts[--count].Release();
    victim=0;
    Drop(decl); Drop(vs); Drop(ps);
    Drop(skinDecl); Drop(skinVS); Drop(palette);
    rows=0;
    memset(uploads,0,sizeof uploads);
    device=nullptr;
}
bool Reserve(IDirect3DDevice9* d, unsigned n) {
    if (palette && n<=rows) return true;
    Drop(palette);
    for (rows=8;rows<n;rows*=2) {}
    return SUCCEEDED(d->CreateTexture(512,rows,1,D3DUSAGE_DYNAMIC,D3DFMT_A32B32G32R32F,D3DPOOL_DEFAULT,&palette,nullptr));
}
bool Prepare(IDirect3DDevice9* d) {
    if (d==device && vs && ps && decl && skinDecl && palette) return true;
    Reset();
    const D3DVERTEXELEMENT9 streams[] = {
        {0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},
        {1,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,1},
        D3DDECL_END()
    };
    const D3DVERTEXELEMENT9 skin[] = {
        {0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},
        {0,20,D3DDECLTYPE_UBYTE4,0,D3DDECLUSAGE_BLENDINDICES,0},
        {0,24,D3DDECLTYPE_UBYTE4N,0,D3DDECLUSAGE_BLENDWEIGHT,0},
        D3DDECL_END()
    };
    return ub::EnsurePixelShader(d,device,ps,(const DWORD*)g_sh_temporal_mesh) &&
           SUCCEEDED(d->CreateVertexShader((const DWORD*)g_sh_temporal_mesh_vs,&vs)) &&
           SUCCEEDED(d->CreateVertexDeclaration(streams,&decl)) &&
           SUCCEEDED(d->CreateVertexShader((const DWORD*)g_sh_temporal_skin_vs,&skinVS)) &&
           SUCCEEDED(d->CreateVertexDeclaration(skin,&skinDecl)) &&
           Reserve(d,8);
}
bool Replay(IDirect3DDevice9* d) {
    if (!Pending()) return true;
    // Compact before locking the palette or changing device state.
    struct Item { const Section *cur, *prev; unsigned row; };
    Item active[limit];
    unsigned gpu=0, n=0;
    for (unsigned i=processed;i<now->n;++i) {
        auto& s=now->list[i];
        // A second upload between collection and replay invalidates even
        // the footprint of the current mesh. A local mask is then unsafe.
        if (s.cpu && s.serial && s.serial!=Serial(s.stream.vb)) { rejectAll=true; return true; }
        auto p=last->Find(s);
        if (p && s.group==1 && s.world==p->world &&
            (!s.gpu || !memcmp(&s.bones,&p->bones,sizeof(Bones))) &&
            (!s.cpu || (s.stream.vb==p->stream.vb && s.serial==p->serial))) continue;
        active[n++]={&s,p,s.gpu ? gpu++ : 0};
    }
    processed=now->n;
    if (!n) return true;
    if (gpu) {
        D3DLOCKED_RECT locked{};
        if (!Reserve(d,gpu) || FAILED(palette->LockRect(0,&locked,nullptr,D3DLOCK_DISCARD))) return false;
        for (unsigned i=0;i<n;++i) if (active[i].cur->gpu) {
            auto [s,p,row]=active[i];
            char* dest=(char*)locked.pBits+row*locked.Pitch;
            memcpy(dest,s->bones.data(),sizeof(Bones));
            memcpy(dest+4096,(p ? p : s)->bones.data(),sizeof(Bones));
        }
        if (FAILED(palette->UnlockRect(0))) return false;
    }
    // DeviceStateGuard in World owns stream 0, shader bindings and c0-c1.
    IDirect3DIndexBuffer9* saved=nullptr;
    Stream other{};
    float constants[60];
    if (!other.Read(d,1) || FAILED(d->GetVertexShaderConstantF(2,constants,15)) ||
        FAILED(d->GetIndices(&saved))) { Drop(other.vb); return false; }
    constexpr DWORD sampler=D3DVERTEXTEXTURESAMPLER0;
    IDirect3DBaseTexture9* tex=nullptr;
    DWORD states[3]{};
    if (gpu) {
        d->GetTexture(sampler,&tex);
        for (unsigned i=0;i<3;++i) {
            auto state=D3DSAMPLERSTATETYPE(D3DSAMP_MAGFILTER+i);
            d->GetSamplerState(sampler,state,&states[i]);
            d->SetSamplerState(sampler,state,i==2 ? D3DTEXF_NONE : D3DTEXF_POINT);
        }
        d->SetTexture(sampler,palette);
    }
    auto& f=draw.frame;
    float screen[]={.5f*f.camera.w,.5f*f.camera.h,f.jitter.x-previous.jitter.x,f.jitter.y-previous.jitter.y};
    bool ok=SUCCEEDED(d->SetPixelShader(ps)) && SUCCEEDED(d->SetPixelShaderConstantF(0,screen,1));
    const Section* bound=nullptr;
    std::array<float,4> lastParams{};
    for (unsigned i=0;ok && i<n;++i) {
        const auto& s=*active[i].cur;
        auto p=active[i].prev;
        std::array<float,4> params{s.viewport.MinZ,s.viewport.MaxZ-s.viewport.MinZ,1/f.camera.p[10],p ? 0.f : 1.f};
        if (!p) p=&s;
        // One D3D9 update for both poses. Keep the original multiplication
        // order on the GPU so depth agrees even far from the level origin.
        float transforms[68];
        memcpy(transforms,s.projection.data(),sizeof(Matrix));
        memcpy(transforms+16,p->projection.data(),sizeof(Matrix));
        memcpy(transforms+32,s.world.data(),sizeof(Matrix));
        memcpy(transforms+48,p->world.data(),sizeof(Matrix));
        transforms[64]=(active[i].row+.5f)/rows;
        transforms[65]=transforms[66]=transforms[67]=0;
        bool same=bound && s.gpu==bound->gpu;
        ok=s.stream.Bind(d,0) && (s.gpu || p->stream.Bind(d,1)) &&
            (same || (SUCCEEDED(d->SetVertexShader(s.gpu ? skinVS : vs)) &&
                      SUCCEEDED(d->SetVertexDeclaration(s.gpu ? skinDecl : decl)))) &&
            ((bound && s.ib==bound->ib) || SUCCEEDED(d->SetIndices(s.ib))) &&
            ((bound && s.cull==bound->cull) || SUCCEEDED(d->SetRenderState(D3DRS_CULLMODE,s.cull))) &&
            SUCCEEDED(d->SetVertexShaderConstantF(0,transforms,s.gpu ? 17 : 16)) &&
            ((bound && params==lastParams) || SUCCEEDED(d->SetPixelShaderConstantF(1,params.data(),1))) &&
            SUCCEEDED(d->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,s.min,s.vertices,s.first,s.triangles));
        bound=&s;
        lastParams=params;
    }
    if (gpu) {
        d->SetTexture(sampler,tex);
        Drop(tex);
        for (unsigned i=0;i<3;++i)
            d->SetSamplerState(sampler,D3DSAMPLERSTATETYPE(D3DSAMP_MAGFILTER+i),states[i]);
    }
    d->SetVertexShaderConstantF(2,constants,15);
    d->SetIndices(saved);
    other.Bind(d,1);
    Drop(other.vb);
    Drop(saved);
    return ok;
}
bool Install() {
    return ub::PatchCall(0xCE0E61,0x105FEA0,(void*)Dynamic,"Temporal dynamic base pass") &&
        ub::HookFn(0x108AD90,(void*)Cloth,(void**)&cloth,"\x8B\x81\xC0\x04\x00\x00",6,"Temporal cloth copy") &&
        ub::HookFn(0x1091251,(void*)UploadHere,&flip,"\x83\xB7\xC0\x04\x00\x00\x01",7,"Temporal skin generation");
}
#endif
} // namespace temporal::objects
