// With a CookedPC\Characters folder argument, additionally verify every real
// replacement chain against an independent decode of the game's top mip.
#define UB_BEST_TEST
#include "../src/render/character_best.cpp"
#include <cassert>

namespace ub { void RegisterEffect(const EffectHooks&) {} }
namespace ub::character {
void TextureCreated(void*, const void*, const char*, unsigned) {}
void TextureDestroyed(void*) {}
bool States::Read(IDirect3DDevice9*) { return false; }
bool States::Eligible() const { return false; }
}

// The two hair programs are checked by hash. These stand-ins were solved for
// the same FNV-1a values. They are not the game's bytecode.
constexpr uint8_t pixelCode[] = {0x55,0x42,0x00,0xA3,0xE1,0xF6,0x02,0x02};
constexpr uint8_t vertexCode[] = {0x55,0x42,0x00,0x40,0x1E,0xE6,0xF4,0x00};
template<class Base> struct Program : Base {
    const uint8_t* code;
    ULONG refs = 1;
    int reads = 0;
    explicit Program(const uint8_t* c) : code(c) {}
    HRESULT WINAPI QueryInterface(REFIID,void**) override { return E_NOINTERFACE; }
    ULONG WINAPI AddRef() override { return ++refs; }
    ULONG WINAPI Release() override { assert(refs); return --refs; }
    HRESULT WINAPI GetDevice(IDirect3DDevice9**) override { return E_FAIL; }
    HRESULT WINAPI GetFunction(void* out, UINT* n) override {
        ++reads;
        if (out && !code) return E_FAIL;
        if (out) memcpy(out,code,8);
        *n = 8;
        return S_OK;
    }
};
using Pixel = Program<IDirect3DPixelShader9>;
using Vertex = Program<IDirect3DVertexShader9>;
Pixel* boundPS;
Vertex* boundVS;
int accepted;
HRESULT WINAPI GetPS(void*, IDirect3DPixelShader9** s) { *s = boundPS; if (boundPS) boundPS->AddRef(); return S_OK; }
HRESULT WINAPI GetVS(void*, IDirect3DVertexShader9** s) { *s = boundVS; if (boundVS) boundVS->AddRef(); return S_OK; }
HRESULT WINAPI Material(void*,UINT,float*,UINT) { ++accepted; return E_FAIL; } // both programs matched
void __cdecl Stock(void*,void*) {}
void HairPrograms() {
    void* methods[119]{};
    methods[93] = (void*)GetVS;
    methods[108] = (void*)GetPS;
    methods[110] = (void*)Material;
    void** object = methods;
    uintptr_t pass = character::LightPass;
    alignas(4) uint8_t mesh[0xC0]{};
    At<unsigned>(mesh,0xB0)=52404; At<unsigned>(mesh,0xB4)=1396;
    At<unsigned>(mesh,0xB8)=10181; At<unsigned>(mesh,0xBC)=12000;
    Pixel ours(pixelCode), ps(pixelCode), next(pixelCode), wrong(vertexCode);
    Vertex vs(vertexCode);
    submit = Stock;
    auto start = [&] { device = reinterpret_cast<IDirect3DDevice9*>(&object); hair = &ours; ours.AddRef(); };
    auto draw = [&](Pixel& p) {
        int before = accepted;
        boundPS = &p;
        Submit(&pass,mesh);
        return accepted != before;
    };
    start();
    boundVS = &vs;
    // Read and hash each program once (size, then bytes), then hold it.
    for (int i=0; i<10; ++i) assert(draw(ps));
    assert(ps.reads==2 && vs.reads==2 && ps.refs==2 && vs.refs==2);
    // A second pass uses the same sections with an unrelated pixel shader.
    for (int i=0; i<10; ++i) assert(!draw(wrong) && draw(ps));
    assert(wrong.reads==2 && wrong.refs==2 && vs.reads==2);
    assert(draw(ps) && ps.reads==2);
    Pixel retry(nullptr);
    assert(!draw(retry) && retry.refs==1 && otherPS==&wrong);
    retry.code=vertexCode;
    assert(!draw(retry) && !draw(retry) && retry.reads==4);
    assert(wrong.refs==1 && retry.refs==2);
    boundPS = nullptr;
    Submit(&pass,mesh);
    // The game frees its shader. Ours keeps the address occupied until a
    // reloaded copy at another address has been verified and takes over.
    ps.Release();
    assert(ps.refs==1);
    assert(draw(next) && draw(next) && next.reads==2 && next.refs==2 && !ps.refs);
    // A device reset lets go of everything. The same address with another
    // program behind it is read again and refused.
    Reset();
    assert(!hairPS && !hairVS && !otherPS && retry.refs==1 && next.refs==1 && vs.refs==1 && ours.refs==1);
    next.code = vertexCode;
    start();
    assert(!draw(next) && next.reads==4 && next.refs==2);
    Reset();
    assert(next.refs==1 && !otherPS);
    start();
    next.code = pixelCode;
    assert(draw(next) && vs.reads==4 && next.refs==2 && vs.refs==2);
    Release();
    assert(!hairPS && !hairVS && !otherPS && next.refs==1 && vs.refs==1 && ours.refs==1);
}

int wmain(int argc, wchar_t** argv) {
    uint8_t compressed[] = {21, 'a','b','c','d', 0x40,0, 17,0,0};
    uint8_t out[7]{};
    assert(Expand(compressed,out) && !memcmp(out,"abcdddd",7));
    for (unsigned i = 0; i < sizeof compressed; ++i) assert(!Expand(Bytes(compressed,i),out));
    assert(!Expand(compressed,Buffer(out,6)));
    compressed[6] = 128;
    assert(!Expand(compressed,out));
    assert(Checksum(Bytes(reinterpret_cast<const uint8_t*>("123456789"),9)) == 0xCBF43926);
    assert(ChainBytes(1024)==699064 && ChainBytes(2048)==2796216);
    // A raw block and its packed-size and block-size guards.
    unsigned raw[] = {kTag,131072,4,4,4,4,0x61626364};
    Bytes stream(reinterpret_cast<const uint8_t*>(raw),sizeof raw);
    assert(Unpack(stream,Buffer(out,4)) && !memcmp(out,"dcba",4));
    for (unsigned i = 0; i < std::size(raw)-1; ++i) {
        ++raw[i];
        assert(!Unpack(stream,Buffer(out,4)));
        --raw[i];
    }

    auto d = reinterpret_cast<IDirect3DDevice9*>(0x1000);
    auto t = reinterpret_cast<IDirect3DBaseTexture9*>(0x2000);
    auto other = reinterpret_cast<IDirect3DBaseTexture9*>(0x12000);
    assert(t!=other && Tag(t)==Tag(other));
    auto high = reinterpret_cast<IDirect3DTexture9*>(0x4000);
    alignas(4) uint8_t obj[0x110]{};
    At<unsigned>(obj,0x3C)=1;
    At<unsigned>(obj,0xBC)=10;
    At<unsigned>(obj,0xC4)=At<unsigned>(obj,0xC8)=512;
    obj[0xD4]=5;
    obj[0x92]=3;
    device=d;
    textures[0]=high;
    Track(t,obj,maps[0].original);
    assert(SelectTexture(d,t)==t);
    active=true;
    assert(SelectTexture(d,t)==high && SelectTexture(nullptr,t)==t);
    Track(other,obj,maps[0].original);
    assert(candidates[Tag(t)]==2);
    Forget(t);
    assert(candidates[Tag(t)]==1);
    assert(SelectTexture(d,t)==t && SelectTexture(d,other)==high);
    Track(other,obj,"Wrong.Asia_Fixer_Face_C_shaded");
    assert(!candidates[Tag(t)]);
    assert(SelectTexture(d,other)==other);
    obj[0xD4]=7;
    Track(t,obj,maps[0].original);
    assert(SelectTexture(d,t)==t);
    obj[0xD4]=5; obj[0x3C]=0;
    Track(t,obj,maps[0].original);
    assert(SelectTexture(d,t)==t);
    textures[0]=nullptr;
    for (unsigned i=0; i<kCount; ++i) {
        const Map& m=maps[i];
        At<unsigned>(obj,0x3C)=m.normal ? 0 : 1;
        At<unsigned>(obj,0xC4)=At<unsigned>(obj,0xC8)=m.oldSide;
        At<unsigned>(obj,0xBC)=m.oldSide==512 ? 10 : 11;
        obj[0x90]=uint8_t(m.normal);
        obj[0x92]=uint8_t(m.group);
        textures[i]=high;
        Track(t,obj,m.original);
        assert(SelectTexture(d,t)==high);
        // A reused pointer must lose the previous identity on every mismatch.
        for (unsigned field : {0x90u,0x92u,0xBCu,0xC4u,0xC8u}) {
            ++obj[field];
            Track(t,obj,m.original);
            assert(SelectTexture(d,t)==t);
            --obj[field];
            Track(t,obj,m.original);
            assert(SelectTexture(d,t)==high);
        }
        Forget(t);
        textures[i]=nullptr;
    }
    assert(IsHair(52404,1396,10181,12000) && IsHair(56592,1133,11252,12000));
    assert(!IsHair(52404,1396,10181,11999));
    assert(!candidates[Tag(t)]);
    active = false;
    HairPrograms();
    active = true;
    Reset();
    assert(!active && !device && reload.exchange(false));
    Change(false);
    assert(!WantChange() && !pending.load());

    if (argc > 1) {
        constexpr uint32_t top[] = {0x7419DECD,0x5EAF648D,0xB5B8EBB0,0x5D7C64D5,0x409717E8,
            0x1517344C,0x30E6B697,0x7C511D49,0x38C18213,0xF0959A1C,0x4BA04257,0x5288D4FF,0xB54E36D0};
        static_assert(std::size(top)==kChains);
        wchar_t dir[MAX_PATH]; swprintf_s(dir,L"%ls\\",argv[1]);
        unsigned total=0;
        for (unsigned i=0;i<kChains;++i) {
            auto m=maps[i];
            auto p=ReadMap(dir,m);
            if (!p || Checksum({p.get(),LevelBytes(m.side)})!=top[i]) {
                printf("failed %s\n",m.original);
                return 1;
            }
            if (!i) {
                Neck line;
                assert(ReadNeck(dir,line));
                auto blocks=reinterpret_cast<Block*>(p.get());
                PadNeck(blocks,1024,line);
                PadNeck(blocks+256*256,512,line);
                // Regression checks for both padded levels, independently
                // decoded and compared along the split in the head atlas.
                assert(Checksum({p.get(),LevelBytes(1024)})==0x2E7B01E4);
                assert(Checksum({p.get()+LevelBytes(1024),LevelBytes(512)})==0x2A081FDE);
            }
            total+=ChainBytes(m.side);
            ++m.crc;
            assert(!ReadMap(dir,m));
        }
        printf("%u verified DXT1 chains, %u bytes. All wrong CRCs rejected.\n",kChains,total);
    }
    puts("CharacterModels tests passed");
    return 0;
}
