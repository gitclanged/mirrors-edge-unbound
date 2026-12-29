// UNBOUND_Harness_CharDraws=<file>. Collect the first N hits and N misses of
// one full picture. Do no formatting, file I/O or object walks in a draw.
#include "../core/paths.h"
#include "../render/character_light.h"
#include "start.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace ub::character {
namespace {
constexpr unsigned capacity = 128;
struct Binding {
    char sampler[32];
    Texture texture;
    D3DFORMAT format;
    UINT width, height;
    const void* address;
};
struct Row {
    unsigned ordinal;
    Section section;
    Draw draw;
    const char *reason, *result;
    Surface surface;
    uint32_t vs, ps;
    States states;
    DWORD separate, srcAlpha, dstAlpha, opAlpha;
    D3DVERTEXELEMENT9 decl[MAXD3DDECLLENGTH + 1];
    UINT elements;
    Binding bindings[16];
    float constants[2][21][4];
    bool validVS, validPS, validStates;
};
Row rows[2 * capacity];
ub::paths::Path path;
unsigned limit, hits, misses, used, frame;
float from, ready, time;
bool flyby;
enum Phase { Idle, Armed, Waiting, Collecting, Complete, Written };
std::atomic<Phase> phase;

const char* Pass(uintptr_t p) {
    switch (p) {
    case 0x01C548F8: return "depth";
    case 0x01C548D8: return "base";
    case LightPass: return "light";
    case 0x01CBCFA8: return "shadow-depth";
    case 0x01CBCFC8: return "modulated-shadow";
    default: return p ? "other" : "untagged";
    }
}

void Write() {
    FILE* f = _wfopen(path, L"w");
    if (!f) { Log("CharDraws: cannot open %s", ub::paths::Utf8(path).text); return; }
    fprintf(f, "picture=%u armed_at=%.4f recognised=%u rejected=%u limit_each=%u hashes=FNV1a32\n",
            frame, time, hits, misses, limit);
    for (unsigned i = 0; i < used; ++i) {
        const Row& r = rows[i];
        const auto& s = r.states;
        const auto& a = r.section;
        const auto& b = r.draw;
        fprintf(f, "\n%u %s %s result=%s pass=%s(%08X) dpg=%u material=%p surface=%u vs=%08X ps=%08X\n",
            r.ordinal, r.reason ? "rejected" : "recognised", r.reason ? r.reason : "SH", r.result,
            Pass(a.pass), unsigned(a.pass), a.dpg, a.material, unsigned(r.surface), r.vs, r.ps);
        fprintf(f, "section=%u+%u topology=%d base=%d min=%u vertices=%u draw=%u+%u decl(stream:offset:type:usage:index)",
            a.first, a.triangles, b.type, b.base, b.min, b.vertices, b.first, b.count);
        for (UINT j = 0; j < r.elements && r.decl[j].Stream != 0xff; ++j) {
            auto& e = r.decl[j];
            fprintf(f, " %u:%u:%u:%u:%u", e.Stream, e.Offset, e.Type, e.Usage, e.UsageIndex);
        }
        fprintf(f, "\nvalid=%d blend=%lu src=%lu dst=%lu op=%lu mask=%lu separate=%lu srcA=%lu dstA=%lu opA=%lu "
                   "z=%lu zwrite=%lu zfunc=%lu test=%lu stencil=%lu fog=%lu\n", int(r.validStates),
            s.blend, s.src, s.dst, s.op, s.mask, r.separate, r.srcAlpha, r.dstAlpha, r.opAlpha,
            s.z, s.write, s.func, s.test, s.stencil, s.fog);
        if (s.stencil) fprintf(f, "stencilFunc=%lu fail=%lu zfail=%lu pass=%lu twoSided=%lu\n",
                              s.stencilFunc, s.fail, s.zfail, s.pass, s.twoSided);
        for (unsigned j = 0; j < 16; ++j) {
            const auto& t = r.bindings[j];
            if (t.address || t.sampler[0]) fprintf(f, "s%u %s %p %s fmt=%08X %ux%u compression=%u group=%u\n", j,
                t.sampler[0] ? t.sampler : "-", t.address, t.texture.path[0] ? t.texture.path : t.address ? "<untracked>" : "<null>",
                unsigned(t.format), t.width, t.height, t.texture.compression, t.texture.group);
        }
        for (int stage = 0; stage < 2; ++stage) {
            fprintf(f, "%s valid=%d\n", stage ? "PS" : "VS", int(stage ? r.validPS : r.validVS));
            for (int j = 0; j < 21; ++j) {
                const float* c = r.constants[stage][j];
                fprintf(f, "c%d %.9g %.9g %.9g %.9g\n", j, c[0], c[1], c[2], c[3]);
            }
        }
    }
    if (fclose(f)) Log("CharDraws: write failed for %s", ub::paths::Utf8(path).text);
    else Log("CharDraws: picture %u, %u recognised, %u rejected, %u saved to %s", frame, hits, misses, used, ub::paths::Utf8(path).text);
}

// glint.cpp already has the owner at FTextureCubeResource::InitRHI.
void __fastcall DestroyCube(void* self, void*) {
    TextureDestroyed(At<void*>(self, 8));
    ((void(__thiscall*)(void*))0x018B7A90)(self);
}

bool EarlyCapture() {
    ub::paths::Diagnostic(path, "CharDraws");
    if (!path[0]) return true;
    if (!PatchCall(0x018B81D3, 0x018B7A90, (void*)DestroyCube, "character capture cube release")) return false;
    limit = unsigned(std::clamp(CfgInt("Harness", "CharDrawsCount", 64), 1, int(capacity)));
    from = CfgFloat("Harness", "CharDrawsFrom", 0);
    flyby = from >= 8 && CfgBool("Harness", "CharDrawsFlyby", false);
    ub::Shared().captureCharacters = true;
    return true;
}
void Tick(float dt) {
    if (!ub::Shared().captureCharacters) return;
    Phase p = phase.load();
    if (p == Complete) {
        phase.store(Written);
        Write();
    } else if (p == Idle) {
        ready = LevelReady(flyby) ? ready + dt : 0;
        if (ready <= .5f) return;
        char* w = Global<char*>(0x1FFBCA4);
        char* level = w ? At<char*>(w, 0x50) : nullptr;
        char** actors = level ? At<char**>(level, 0x3C) : nullptr;
        if (!actors || !actors[0]) return;
        time = At<float>(actors[0], 0xC34);
        if (time >= from) phase.store(Armed);
    }
}
} // namespace

bool Recording() {
    Phase p = phase.load();
    if (p == Armed) {
        frame = ub::Shared().presents;
        phase.store(Waiting);
    } else if (p == Waiting && frame != ub::Shared().presents) {
        frame = ub::Shared().presents;
        phase.store(Collecting);
        return true;
    } else if (p == Collecting) {
        if (frame == ub::Shared().presents) return true;
        phase.store(Complete);
    }
    return false;
}

void Record(IDirect3DDevice9* d, const Section& section, const Draw& draw, const Shader* vs,
            const Shader* ps, const char* reason, const char* result, Surface surface) {
    if (++(reason ? misses : hits) > limit) return;
    Row& r = rows[used++];
    r.ordinal = hits + misses;
    r.section = section;
    r.draw = draw;
    r.reason = reason;
    r.result = result;
    r.surface = surface;
    r.vs = vs ? vs->hash : 0;
    r.ps = ps ? ps->hash : 0;
    r.validStates = r.states.Read(d);
    d->GetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, &r.separate);
    d->GetRenderState(D3DRS_SRCBLENDALPHA, &r.srcAlpha);
    d->GetRenderState(D3DRS_DESTBLENDALPHA, &r.dstAlpha);
    d->GetRenderState(D3DRS_BLENDOPALPHA, &r.opAlpha);
    r.validVS = SUCCEEDED(d->GetVertexShaderConstantF(0, r.constants[0][0], 21));
    r.validPS = SUCCEEDED(d->GetPixelShaderConstantF(0, r.constants[1][0], 21));
    IDirect3DVertexDeclaration9* decl = nullptr;
    if (SUCCEEDED(d->GetVertexDeclaration(&decl)) && decl) {
        r.elements = MAXD3DDECLLENGTH + 1;
        if (FAILED(decl->GetDeclaration(r.decl, &r.elements))) r.elements = 0;
        decl->Release();
    }
    for (unsigned i = 0; i < 16; ++i) {
        auto& b = r.bindings[i];
        if (ps) memcpy(b.sampler, ps->sampler[i], sizeof b.sampler);
        IDirect3DBaseTexture9* t = nullptr;
        if (FAILED(d->GetTexture(i, &t)) || !t) continue;
        b.address = t;
        if (const Texture* meta = FindTexture(t)) b.texture = *meta;
        else {
            b.texture.compression = b.texture.group = 255;
            if (ps && ps->sh && i < 2)
                strcpy_s(b.texture.path, i ? "<SH-basis-1>" : "<SH-basis-0>");
        }
        D3DSURFACE_DESC desc{};
        if (t->GetType() == D3DRTYPE_TEXTURE) static_cast<IDirect3DTexture9*>(t)->GetLevelDesc(0, &desc);
        if (t->GetType() == D3DRTYPE_CUBETEXTURE) static_cast<IDirect3DCubeTexture9*>(t)->GetLevelDesc(0, &desc);
        b.width = desc.Width;
        b.height = desc.Height;
        b.format = desc.Format;
        t->Release();
    }
}
UB_MODULE(charDraws, "HarnessCharDraws", EarlyCapture, nullptr, nullptr, Tick);
} // namespace ub::character
