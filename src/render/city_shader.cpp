// The way of the city picture into the game's glass (GlassReflections=3).
//
// One rule for all materials: every program reads its cube with the same plain instruction, so after each of these reads comes
//     cube.rgb = mix(cube.rgb, picture.rgb, picture.a)
// and mask, tint, fresnel, light and fog of the material go on as before. The program of the game stays what it is and stays the one the game holds;
// ours is a second one, made when the game first binds it for the main view and swapped in at that call. The game makes its own programs just as late
// (bInitializeShadersOnDemand). With the settings 0, 1 and 2 nobody calls Begin: no second programs, not even the patch.
//
// Which draws may do this? The picture already knows its glass: alpha is 0 wherever the city's own triangles show no reflecting material. What it does
// not know are things that stand in front of that glass and are not part of the city: people, doors, trains, helicopters. They read a cube too. But only
// what never moves has baked light, and the light is compiled into the program. So the program says it, and no draw costs anything more.
#include "city_shader.h"
#include "effects.h"
#include "../core/core.h"
#include <cstring>
#include <vector>

namespace ub::city {
namespace {
// Free in every program of the game: the highest constant is 58, and 4 of 20,703 programs with a cube use sampler 15. They keep their cube.
constexpr unsigned kSampler = 15, kPlace = 60;

constexpr DWORD Reg(unsigned type) {
    return 0x80000000u | (type << D3DSP_REGTYPE_SHIFT & D3DSP_REGTYPE_MASK) | (type << D3DSP_REGTYPE_SHIFT2 & D3DSP_REGTYPE_MASK2);
}
constexpr DWORD kType = 0x80000000u | D3DSP_REGTYPE_MASK | D3DSP_REGTYPE_MASK2;
constexpr DWORD kTemp = Reg(D3DSPR_TEMP), kInput = Reg(D3DSPR_INPUT), kConst = Reg(D3DSPR_CONST), kSamp = Reg(D3DSPR_SAMPLER), kMisc = Reg(D3DSPR_MISCTYPE);
constexpr DWORD Op(unsigned op, unsigned words) { return op | words << D3DSI_INSTLENGTH_SHIFT; }
UINT Length(DWORD token) {
    if ((token & D3DSI_OPCODE_MASK) == D3DSIO_COMMENT) return 1 + ((token & D3DSI_COMMENTSIZE_MASK) >> D3DSI_COMMENTSIZE_SHIFT);
    return 1 + ((token & D3DSI_INSTLENGTH_MASK) >> D3DSI_INSTLENGTH_SHIFT);
}
bool IsRead(DWORD op) { return op == D3DSIO_TEX || op == D3DSIO_TEXLDL || op == D3DSIO_TEXLDD; }

struct Facts {
    unsigned samplers = 0;          // a bit for each in use
    unsigned cubes = 0;             // those that hold a cube of the material, not the two cubes of the characters' light
    unsigned temps = 0;             // registers in use
    UINT body = 0;                  // first instruction after the declarations
    bool baked = false;             // belongs to a surface with baked light
    bool plain = true;              // all as expected, the rule fits
};

// The compiler's table of names in front of the program: f(name, first sampler, samplers).
template<class F> bool Samplers(const DWORD* code, UINT words, F&& f) {
    if (words < 12 || (code[1] & D3DSI_OPCODE_MASK) != D3DSIO_COMMENT || code[2] != MAKEFOURCC('C', 'T', 'A', 'B')) return false;
    const UINT size = Length(code[1]) - 2;
    if (size < 7 || size > words - 3) return false;
    const char* t = (const char*)(code + 3);
    const UINT bytes = size * 4, n = At<UINT>(t, 12), list = At<UINT>(t, 16);
    if (list > bytes || n > (bytes - list) / 20) return false;
    for (UINT i = 0; i < n; ++i) {
        const char* p = t + list + i * 20;
        const UINT name = At<UINT>(p, 0), slot = At<WORD>(p, 6), count = At<WORD>(p, 8);
        if (name >= bytes || !memchr(t + name, 0, bytes - name)) return false;
        if (At<WORD>(p, 4) == 3 && slot < 16 && count <= 16 - slot) f(t + name, slot, count);
    }
    return true;
}

// False: not a program this file understands.
bool Look(const DWORD* code, UINT words, Facts& f) {
    if (words < 4 || code[0] != D3DPS_VERSION(3, 0) || code[words - 1] != D3DSIO_END) return false;
    unsigned material = 0, texcoord[16]{};
    bool lightMap = false, shadow = false, light = false, moving = false;
    if (!Samplers(code, words, [&](const char* name, UINT slot, UINT count) {
        if (!strncmp(name, "TextureCube_", 12)) material |= ((1u << count) - 1) << slot;
        else if (!strcmp(name, "LightMapTextures")) lightMap = true;
        else if (!strcmp(name, "ShadowTexture")) shadow = true;
        else if (!strcmp(name, "LightAttenuationTexture")) light = true;
        else if (!strcmp(name, "SHBasisCubeTextures")) moving = true;
    })) return false;
    for (UINT i = 1; i < words - 1;) {
        const DWORD op = code[i] & D3DSI_OPCODE_MASK, *a = code + i + 1;
        const UINT n = Length(code[i]);
        if (n > words - 1 - i) return false;
        if (op == D3DSIO_DCL) {
            if (n != 3 || f.body) return false;
            const unsigned number = a[1] & D3DSP_REGNUM_MASK;
            if ((a[1] & kType) == kSamp && number < 16) {
                f.samplers |= 1u << number;
                if ((a[0] & D3DSP_TEXTURETYPE_MASK) == D3DSTT_CUBE) f.cubes |= material & 1u << number;
            } else if ((a[1] & kType) == kInput && (a[0] & D3DSP_DCL_USAGE_MASK) == D3DDECLUSAGE_TEXCOORD) {
                texcoord[(a[0] & D3DSP_DCL_USAGEINDEX_MASK) >> D3DSP_DCL_USAGEINDEX_SHIFT] = a[1] >> 16 & 15;
            } else if ((a[1] & kType) == kMisc && number == D3DSMO_POSITION) f.plain = false;     // the game never asks for the place on the screen
        } else if (op == D3DSIO_DEF || op == D3DSIO_DEFI || op == D3DSIO_DEFB) {
            if (f.body) return false;
            if (op == D3DSIO_DEF && (a[0] & D3DSP_REGNUM_MASK) >= kPlace) f.plain = false;
        } else if (op != D3DSIO_COMMENT) {
            if (!f.body) f.body = i;
            for (UINT k = 0; k < n - 1; ++k) {
                const unsigned number = a[k] & D3DSP_REGNUM_MASK;
                if ((a[k] & kType) == kTemp && number >= f.temps) f.temps = number + 1;
                if ((a[k] & kType) == kConst && number >= kPlace) f.plain = false;
            }
            if (IsRead(op) && n < 4) return false;
            if (IsRead(op) && f.cubes >> (a[2] & 15) & 1) {
                constexpr DWORD all = D3DSP_WRITEMASK_ALL, same = D3DSP_NOSWIZZLE;
                if ((code[i] & D3DSHADER_INSTRUCTION_PREDICATED) || (a[0] & kType) != kTemp || (a[0] & all) != all || (a[2] & D3DSP_SWIZZLE_MASK) != same)
                    f.plain = false;
            }
        }
        i += n;
    }
    // Baked light: in textures, or per vertex in the texture coordinates 2 (and 3, 4); in a pass for one light, its baked shadow in a texture or per
    // vertex in 5.w. Checked against the type names in the game's shader cache, see tests/city_shader_test.cpp.
    f.baked = !moving && (lightMap || shadow || (light ? (texcoord[5] & 8) != 0 : (texcoord[2] & 7) == 7 && (texcoord[6] & 7) == 7));
    f.plain = f.plain && f.body && f.temps <= 30;
    return true;
}

// The same program with our picture, without the comments.
void Rewrite(const DWORD* code, UINT words, const Facts& f, std::vector<DWORD>& out) {
    const DWORD t = f.temps, x = D3DSP_NOSWIZZLE;
    out.clear();
    out.push_back(code[0]);
    for (UINT i = 1; i < words - 1;) {
        const UINT n = Length(code[i]);
        const DWORD op = code[i] & D3DSI_OPCODE_MASK;
        if (i == f.body) {
            const DWORD fetch[] = {
                Op(D3DSIO_DCL, 2), 0x80000000u, kMisc | D3DSP_WRITEMASK_0 | D3DSP_WRITEMASK_1 | D3DSMO_POSITION,
                Op(D3DSIO_DCL, 2), 0x80000000u | D3DSTT_2D, kSamp | D3DSP_WRITEMASK_ALL | kSampler,
                // mad t.xy, vPos.xyxx, c60, c60.zwzw
                Op(D3DSIO_MAD, 4), kTemp | D3DSP_WRITEMASK_0 | D3DSP_WRITEMASK_1 | t, kMisc | 0x04u << D3DVS_SWIZZLE_SHIFT | D3DSMO_POSITION,
                    kConst | x | kPlace, kConst | 0xEEu << D3DVS_SWIZZLE_SHIFT | kPlace,
                Op(D3DSIO_TEX, 3), kTemp | D3DSP_WRITEMASK_ALL | t, kTemp | x | t, kSamp | x | kSampler,
                // mov_sat t, t: some materials take the cube to the 10th power for their glints
                Op(D3DSIO_MOV, 2), kTemp | D3DSP_WRITEMASK_ALL | D3DSPDM_SATURATE | t, kTemp | x | t,
            };
            out.insert(out.end(), std::begin(fetch), std::end(fetch));
        }
        if (op != D3DSIO_COMMENT) out.insert(out.end(), code + i, code + i + n);
        if (i >= f.body && IsRead(op) && f.cubes >> (code[i + 3] & 15) & 1) {
            const DWORD cube = kTemp | (code[i + 1] & D3DSP_REGNUM_MASK), rgb = D3DSP_WRITEMASK_0 | D3DSP_WRITEMASK_1 | D3DSP_WRITEMASK_2;
            const DWORD mix[] = {                                               // add u.xyz, t, -cube    mad cube.xyz, t.w, u, cube
                Op(D3DSIO_ADD, 3), kTemp | rgb | (t + 1), kTemp | x | t, cube | x | D3DSPSM_NEG,
                Op(D3DSIO_MAD, 4), cube | rgb, kTemp | 0xFFu << D3DVS_SWIZZLE_SHIFT | t, kTemp | x | (t + 1), cube | x,
            };
            out.insert(out.end(), std::begin(mix), std::end(mix));
        }
        i += n;
    }
    out.push_back(D3DSIO_END);
}

struct Entry { IDirect3DPixelShader9 *game, *ours; bool takesSampler; };
// What was found out about each program, by its address. Open addressing without gaps: this is asked once per program the game binds.
class Table {
    std::vector<Entry> slots;
    unsigned count = 0;
    unsigned Home(const void* p) const { return unsigned(uintptr_t(p) >> 3) * 2654435761u >> 7 & unsigned(slots.size() - 1); }
    unsigned Slot(const void* p) const {
        unsigned i = Home(p), last = unsigned(slots.size() - 1);
        while (slots[i].game && slots[i].game != p) i = i + 1 & last;
        return i;
    }
public:
    Entry* Find(const void* p) { if (slots.empty()) return nullptr; Entry& e = slots[Slot(p)]; return e.game ? &e : nullptr; }
    Entry* Add(const Entry& e) {
        if ((count + 1) * 2 > slots.size()) {
            std::vector<Entry> old(slots.empty() ? 512 : slots.size() * 2);
            old.swap(slots);
            for (auto& o : old) if (o.game) slots[Slot(o.game)] = o;
        }
        ++count;
        return &(slots[Slot(e.game)] = e);
    }
    void Erase(Entry* e) {
        const unsigned last = unsigned(slots.size() - 1);
        unsigned gap = unsigned(e - slots.data());
        --count;
        for (unsigned i = gap;;) {
            slots[gap] = {};
            do {                                                            // the next one that may move into the gap
                i = i + 1 & last;
                if (!slots[i].game) return;
            } while ((i - Home(slots[i].game) & last) < (i - gap & last));
            slots[gap] = slots[i];
            gap = i;
        }
    }
    template<class F> void Each(F&& f) { for (auto& e : slots) if (e.game) f(e); }
    void Clear() { if (!slots.empty()) slots.assign(512, {}); count = 0; }
};

// Everything below belongs to the render thread, like the game's own handling of its programs. While the game loads without one, its place is taken by
// the thread that stopped it, never by two at once.
Table programs;
Counts counts;
IDirect3DDevice9* device;
IDirect3DTexture9* shown;
IDirect3DPixelShader9* replaced;    // the game's program, while ours is bound in its place
bool active, exact, lost;           // exact: a texel for every pixel. lost: the game has put something else on our sampler

using Release_t = ULONG(WINAPI*)(IDirect3DPixelShader9*);
Release_t release;
// The address of a program that is gone can come back for another one.
ULONG WINAPI Released(IDirect3DPixelShader9* p) {
    const ULONG left = release(p);
    if (left) return left;
    if (p == replaced) replaced = nullptr;
    if (Entry* e = programs.Find(p)) {
        IDirect3DPixelShader9* ours = e->ours;
        programs.Erase(e);
        if (ours) release(ours);
    }
    return 0;
}

Entry* Learn(IDirect3DPixelShader9* game) {
    static std::vector<DWORD> code, ours;
    const double start = Now();
    Entry e{ game, nullptr, false };
    if (!release && !HookSlot(*(uintptr_t*)game, 2 * 4, 0, (void*)Released, (void**)&release, "city program release")) return nullptr;
    try {
        UINT bytes = 0;
        Facts f;
        if (SUCCEEDED(game->GetFunction(nullptr, &bytes)) && bytes >= 16 && bytes % 4 == 0 && bytes < 1u << 18) {
            code.resize(bytes / 4);
            if (SUCCEEDED(game->GetFunction(code.data(), &bytes)) && Look(code.data(), bytes / 4, f)) {
                e.takesSampler = f.samplers >> kSampler & 1;
                if (f.cubes && f.baked) {
                    if (e.takesSampler) ++counts.full;
                    else if (!f.plain) ++counts.failed;
                    else {
                        Rewrite(code.data(), bytes / 4, f, ours);
                        if (SUCCEEDED(device->CreatePixelShader(ours.data(), &e.ours))) ++counts.glass;
                        else { e.ours = nullptr; ++counts.failed; }
                    }
                }
            }
        }
        ++counts.looked;
        Entry* kept = programs.Add(e);
        counts.seconds += Now() - start;
        return kept;
    } catch (const std::exception&) {
        if (e.ours) { e.ours->Release(); --counts.glass; }
        static ub::MemoryWarning low; low("city shader");
        return nullptr;
    }
}

void Show() {
    SetSampler(device, kSampler, shown, !exact);
    lost = false;
}
HRESULT WINAPI SetProgram(IDirect3DDevice9* d, IDirect3DPixelShader9* game) {
    replaced = nullptr;
    if (d == device && game) {
        const Entry* e = programs.Find(game);
        if (!e) e = Learn(game);
        if (e && e->ours) {
            if (lost) Show();
            const HRESULT hr = d->SetPixelShader(e->ours);
            if (SUCCEEDED(hr)) { replaced = game; return hr; }
        } else if (e && e->takesSampler) lost = true;
    }
    return d->SetPixelShader(game);
}
// In the place of the method the game fetches in SetBoundShaderState, with the device's table in ECX and the arguments ready.
__declspec(naked) void Dispatch() {
    __asm {
        cmp byte ptr [active], 0
        jne replace
        jmp dword ptr [ecx + 1ACh]
    replace:
        jmp SetProgram
    }
}
// On the render thread, the only one that runs these bytes, and only when the first picture of the city is there.
bool Patch() {
    static int state;
    if (!state) {
        uint8_t method[6] = { 0xBA, 0, 0, 0, 0, 0x90 };                      // mov edx, Dispatch
        const uintptr_t to = uintptr_t(Dispatch);
        memcpy(method + 1, &to, 4);
        state = PatchBytes(0x018BB433, method, "\x8B\x91\xAC\x01\x00\x00", 6, "city glass program") ? 1 : -1;
    }
    return state > 0;
}
} // namespace

bool Begin(IDirect3DDevice9* d, IDirect3DTexture9* picture, const RECT& view) {
    End();
    const float w = float(view.right - view.left), h = float(view.bottom - view.top);
    D3DSURFACE_DESC s;
    if (!d || !picture || !(w > 0 && h > 0) || FAILED(picture->GetLevelDesc(0, &s)) || !Patch()) return false;
    if (device != d) {
        Drop();
        device = d;
    }
    const float place[] = { 1 / w, 1 / h, (.5f - view.left) / w, (.5f - view.top) / h };
    if (FAILED(d->SetPixelShaderConstantF(kPlace, place, 1))) return false;
    shown = picture;
    exact = float(s.Width) == w && float(s.Height) == h;
    Show();
    return active = true;
}
void End() {
    if (!active) return;
    active = false;
    if (replaced) device->SetPixelShader(replaced);
    replaced = nullptr;
    device->SetTexture(kSampler, nullptr);
    shown = nullptr;
}
void Drop() {
    End();
    programs.Each([](Entry& e) { if (e.ours) release(e.ours); });
    programs.Clear();
    device = nullptr;
    counts = {};
}
IDirect3DPixelShader9* Original(IDirect3DPixelShader9* bound) {
    if (bound && counts.glass) programs.Each([&](Entry& e) { if (e.ours == bound) bound = e.game; });
    return bound;
}
const Counts& Seen() { return counts; }
} // namespace ub::city
