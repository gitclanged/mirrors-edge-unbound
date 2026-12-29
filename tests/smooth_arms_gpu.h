// Optional offscreen D3D9 test. Only included in the explicit lab build.
// Stock vertex programs, synthetic rest pose, constant colour pixel shader.
// The test owns the window and device. No game process, Present or file writes.
#include <d3dcompiler.h>
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "user32.lib")
namespace gpu {
void CheckHR(HRESULT hr, int line) {
    if (FAILED(hr)) { fprintf(stderr,"D3D failure %08lx on line %d\n",hr,line); exit(1); }
}
#define OK(expr) CheckHR((expr),__LINE__)
struct Array {
    void* data;
    unsigned size;
    bool discarded = false;
    virtual void* Data() { return data; }
    virtual unsigned Size() { return size; }
    virtual void Discard() { CHECK(!discarded); discarded = true; }
    Array(void* ptr, unsigned n) : data(ptr), size(n) {}
};
IDirect3DDevice9* device;
struct Program {
    uint32_t hash;
    IDirect3DVertexShader9* vs;
} programs[] = {
    {0x68E21F42}, {0xCCCFDFB1}, {0x40C5A5B0}, {0x148E12E2}, {0x1FFC0EDC},
    {0x8FC55C4F}, {0x7F146B47}, {0xC0BCF0EE}, {0xA4AA77A7}, {0x5D8788B1}, {0x3862D897}
};

void Shaders(const char* path) {
    FILE* f = fopen(path,"rb");
    CHECK(f && !fseek(f,0,SEEK_END));
    std::vector<char> data(ftell(f));
    rewind(f);
    CHECK(fread(data.data(),1,data.size(),f) == data.size());
    fclose(f);
    for (size_t i = 12; i+32<data.size(); ++i) {
        if (data[i]!='C' || memcmp(data.data()+i,"CTAB",4)) continue;
        const DWORD* code = (const DWORD*)&data[i-8];
        if (*code != D3DVS_VERSION(3,0)) continue;
        unsigned len = code[-1];
        CHECK(len <= data.size()-i+8);
        uint32_t hash = Hash(code,len);
        for (auto& p : programs) if (!p.vs && p.hash == hash) OK(device->CreateVertexShader(code,&p.vs));
    }
    for (auto& p : programs) CHECK(p.vs);
    constexpr char shader[] = "float4 main():COLOR0{return float4(.2,.4,.6,1);}";
    ID3DBlob* bytes{};
    OK(D3DCompile(shader,sizeof shader-1,nullptr,nullptr,nullptr,"main","ps_3_0",0,0,&bytes,nullptr));
    IDirect3DPixelShader9* ps{};
    OK(device->CreatePixelShader((const DWORD*)bytes->GetBufferPointer(),&ps));
    OK(device->SetPixelShader(ps));
    ps->Release();
    bytes->Release();
}

struct Buffers {
    IDirect3DVertexBuffer9 *vb{}, *stock{}, *other{};
    IDirect3DIndexBuffer9* ib{};
    IDirect3DVertexDeclaration9* declaration{};
    char proxy[0xA0]{}, object[0x60]{}, skeletal[0xD8]{}, perLod[0x6F0]{}, state[0x24]{};
    void* factories[3]{};
    char* lod;
    bool cpu;

    void Init(Mesh& mesh, bool dynamic) {
        cpu = dynamic;
        lod = mesh.lod;
        At<void*>(proxy,0x88) = skeletal;
        At<void*>(proxy,0x8C) = object;
        At<void*>(skeletal,0xC8) = &lod;
        At<int>(skeletal,0xCC) = 1;
        At<uintptr_t>(object,0) = cpu ? 0x1CBDE00 : 0x1CBDC18;
        At<void*>(object,0x34) = perLod;
        At<void*>(object,0x50) = state;
        At<void*>(perLod,0x228) = factories;
        At<int>(perLod,0x22C) = 3;
        for (auto& ptr : factories) ptr = &ptr;
        // Exercise the actual engine's buffer constructors with a test RHI.
        void* ref{};
        Array indices(mesh.ib.data(),unsigned(mesh.ib.size())*2);
        CHECK(Indices(&ref,2,indices.size,&indices,0)==&ref && indices.discarded);
        ib = Buffer<IDirect3DIndexBuffer9>(ref);
        At<void*>(lod,0x44) = ref;
        D3DINDEXBUFFER_DESC id{};
        OK(ib->GetDesc(&id));
        CHECK(id.Size == indices.size*5 && Tag(ib) == (cpu ? upper.ib : lower.ib));
        if (cpu) {
            mesh.vb[1].uv[0] ^= 1;
            CHECK(DynamicVertices(&ref,armBytes,nullptr,lod)==&ref);
            mesh.vb[1].uv[0] ^= 1;
            stock = Buffer<IDirect3DVertexBuffer9>(ref);
            D3DVERTEXBUFFER_DESC desc{};
            OK(stock->GetDesc(&desc));
            CHECK(!Tag(stock) && desc.Size == armBytes);
            CHECK(DynamicVertices(&ref,armBytes,nullptr,lod)==&ref);
            At<void*>(perLod,0x494) = ref;
            other = Buffer<IDirect3DVertexBuffer9>(ref);
            CHECK(DynamicVertices(&ref,armBytes,nullptr,lod)==&ref);
            At<void*>(perLod,0x4B4) = ref;
            CHECK(other != Buffer<IDirect3DVertexBuffer9>(ref) && Tag(other) == pending);
        } else {
            Array data(mesh.vb.data(),lower.vertices*sizeof(Vertex));
            CHECK(StaticVertices(&ref,data.size,&data,0)==&ref && data.discarded);
            At<void*>(lod,0x9C) = ref;
        }
        vb = Buffer<IDirect3DVertexBuffer9>(ref);
        CHECK(Tag(vb) == (cpu ? pending : lower.vb));
        D3DVERTEXBUFFER_DESC vd{};
        OK(vb->GetDesc(&vd));
        CHECK(vd.Size == (cpu ? arms : legs).plan.Bytes());
        D3DVERTEXELEMENT9 desc[] = {
            {0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},
            {0,12,D3DDECLTYPE_UBYTE4,0,D3DDECLUSAGE_TANGENT,0},
            {0,16,D3DDECLTYPE_UBYTE4,0,D3DDECLUSAGE_NORMAL,0},
            {0,20,D3DDECLTYPE_UBYTE4,0,D3DDECLUSAGE_BLENDINDICES,0},
            {0,24,D3DDECLTYPE_UBYTE4N,0,D3DDECLUSAGE_BLENDWEIGHT,0},
            {0,28,D3DDECLTYPE_FLOAT16_2,0,D3DDECLUSAGE_TEXCOORD,0},D3DDECL_END()};
        if (cpu) for (BYTE j=0;j<3;++j) desc[3+j] = {0,WORD(20+8*j),D3DDECLTYPE_FLOAT2,0,D3DDECLUSAGE_TEXCOORD,j};
        OK(device->CreateVertexDeclaration(desc,&declaration));
    }

    void Copy(const Posed* src, bool on) {
        if (on) { CHECK(Upload(vb,src,arms.plan,true)); return; }
        void* dest{};
        OK(stock->Lock(0,armBytes,&dest,D3DLOCK_DISCARD));
        memcpy(dest,src,armBytes);
        OK(stock->Unlock());
    }
    void SectionRange(unsigned index, char* element, bool on) {
        const Model& m = cpu ? upper : lower;
        const Section& s = At<Section*>(lod,0)[index];
        At<void*>(element,0) = lod+0x30;
        auto factory = (void*(__thiscall*)(void*,int,int))ub::VT(object,0x14);
        At<void*>(element,4) = factory(object,0,index);
        At<unsigned>(element,0xB0) = s.first;
        At<unsigned>(element,0xB4) = s.triangles;
        At<unsigned>(element,0xB8) = m.part[index].first;
        At<unsigned>(element,0xBC) = m.vertices-1;
        if (on) Adjust(element,proxy);
    }
    void Draw(bool on) {
        const Model& m = cpu ? upper : lower;
        OK(device->SetVertexDeclaration(declaration));
        OK(device->SetStreamSource(0,cpu && !on ? stock : vb,0,cpu ? sizeof(Posed) : sizeof(Vertex)));
        OK(device->SetIndices(ib));
        const float identity[] = {1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
        const float view[] = {.008f,0,0,0, 0,-.013f,0,0, 0,0,.005f,0, 0,-1,.5f,1};
        OK(device->SetVertexShaderConstantF(0,view,4));
        OK(device->SetVertexShaderConstantF(cpu ? 5 : 230,identity,4));
        OK(device->SetVertexShaderConstantF(cpu ? 9 : 234,view,4));
        OK(device->SetVertexShaderConstantF(cpu ? 13 : 238,identity,4));
        // Recorded six passes apiece, including the second base draw for
        // lower and the CharacterLight repeat. One submission per section.
        const unsigned upperVS[] = {0,1,2,3,3,4}, lowerVS[] = {5,6,7,7,5,8}, atlas[] = {9,10,7,7,9,8};
        for (int pass=0;pass<6;++pass) for (unsigned i = 0; i<m.parts; ++i) {
            OK(device->SetVertexShader(programs[(cpu ? upperVS : i==1 ? atlas : lowerVS)[pass]].vs));
            char e[0xC0];
            SectionRange(i,e,on);
            unsigned first=At<unsigned>(e,0xB0), count=At<unsigned>(e,0xB4), min=At<unsigned>(e,0xB8);
            CHECK(count == m.part[i].triangles*(on?4:1));
            CHECK(first+3*count <= m.triangles*15);
            OK(device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,min,At<unsigned>(e,0xBC)-min+1,first,count));
        }
    }
    void Release() {
        declaration->Release();
        if (stock) stock->Release();
        if (other) other->Release();
        vb->Release();
        ib->Release();
    }
};

struct Stamp {
    IDirect3DQuery9* q;
    explicit Stamp(D3DQUERYTYPE type=D3DQUERYTYPE_TIMESTAMP) { OK(device->CreateQuery(type,&q)); }
    ~Stamp() { q->Release(); }
    void Issue() { OK(q->Issue(D3DISSUE_END)); }
    UINT64 Read() {
        UINT64 result{};
        HRESULT hr;
        while ((hr=q->GetData(&result,sizeof result,D3DGETDATA_FLUSH))==S_FALSE) Sleep(0);
        OK(hr);
        return result;
    }
};
void Measure(Buffers& top, Buffers& bottom, const Posed* pose) {
    Stamp freq(D3DQUERYTYPE_TIMESTAMPFREQ), start, stop;
    freq.Issue();
    double us = 1e6/double(freq.Read());
    const float rows[] = {1,0,0,0,0,1,0,0,0,0,1,0};
    for (unsigned i=0;i<75;++i) OK(device->SetVertexShaderConstantF(5+3*i,rows,3));
    std::vector<double> card[2],copy[2],thread[2];
    for (int k=0;k<224;++k) {
        bool on = (k ^ (k>>1)) & 1;
        OK(device->BeginScene());
        double t = ub::Now();
        top.Copy(pose,on);
        double t1 = ub::Now();
        start.Issue();
        BeginPicture();
        top.Draw(on);
        bottom.Draw(on);
        stop.Issue();
        double t2 = ub::Now();
        OK(device->EndScene());
        auto a = start.Read(), b = stop.Read();
        if (k<24) continue;
        card[on].push_back((b-a)*us);
        copy[on].push_back((t1-t)*1e6);
        thread[on].push_back((t2-t)*1e6);
    }
    for (auto series : {copy,thread,card}) {
        for (int i=0;i<2;++i) std::sort(series[i].begin(),series[i].end());
        fprintf(stderr,"%s us off %.2f on %.2f delta %.2f\n",series==copy ? "upload" : series==card ? "GPU" : "CPU incl draws",
                series[0][50],series[1][50],series[1][50]-series[0][50]);
    }
}

void Run(Mesh& upperMesh, Mesh& lowerMesh, const Posed* pose, const char* backend, const char* cache) {
    auto dll = LoadLibraryA(backend);
    CHECK(dll);
    auto create = (decltype(&Direct3DCreate9))GetProcAddress(dll,"Direct3DCreate9");
    CHECK(create);
    auto factory = create(D3D_SDK_VERSION);
    CHECK(factory);
    HWND w = CreateWindowA("STATIC","arms",WS_POPUP,0,0,64,64,nullptr,nullptr,nullptr,nullptr);
    CHECK(w);
    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed=TRUE;
    pp.hDeviceWindow=w;
    pp.SwapEffect=D3DSWAPEFFECT_DISCARD;
    pp.BackBufferWidth=2560;
    pp.BackBufferHeight=1440;
    pp.BackBufferFormat=D3DFMT_X8R8G8B8;
    pp.EnableAutoDepthStencil=TRUE;
    pp.AutoDepthStencilFormat=D3DFMT_D24S8;
    OK(factory->CreateDevice(0,D3DDEVTYPE_HAL,w,D3DCREATE_HARDWARE_VERTEXPROCESSING|D3DCREATE_FPU_PRESERVE,&pp,&device));
    D3DADAPTER_IDENTIFIER9 adapter{};
    OK(factory->GetAdapterIdentifier(0,0,&adapter));
    fprintf(stderr,"offscreen %s, %s\n",adapter.Description,backend);
    char rhi[0x20]{};
    At<unsigned>(rhi,0)=0x1DBEC20;
    At<void*>(rhi,0x10)=device;
    ub::Global<void*>(0x1FF8AF0)=rhi;
    for (int i=0;i<2;++i) {
        Buffers top,bottom;
        top.Init(upperMesh,true);
        bottom.Init(lowerMesh,false);
        CHECK(!Upload(top.stock,pose,arms.plan,true));
        for (int step=0;step<4;++step) {
            int which = step % 2;
            std::swap(top.vb,top.other);
            char e[0xC0]{};
            At<int>(top.perLod,0x4C0)=which;
            BeginPicture();
            CHECK(!Upload(top.vb,pose,arms.plan,false));
            top.SectionRange(0,e,true);
            CHECK(At<unsigned>(e,0xB4)==4967);
            top.Copy(pose,true);
            top.SectionRange(0,e,true);
            CHECK(At<unsigned>(e,0xB4)==4967); // entire picture remains stock
            BeginPicture();
            top.SectionRange(0,e,true);
            CHECK(At<unsigned>(e,0xB4)==4967*4);
        }
        if (!i) {
            Shaders(cache);
            OK(device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1,0));
            Measure(top,bottom,pose);
            for (auto& p:programs) p.vs->Release();
        }
        top.Release();
        bottom.Release();
        OK(device->Reset(&pp));
    }
    device->Release();
    factory->Release();
    DestroyWindow(w);
    fprintf(stderr,"two resource cycles and device resets passed\n");
}
} // namespace gpu
