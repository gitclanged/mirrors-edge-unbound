// CPU-side render work. The draw callbacks, their order and the device state they set are unchanged.
#include "../core/core.h"
#include <intrin.h>

namespace {
struct Bits {
    uint32_t* heap;
    int count, capacity;
    uint32_t local[4];
    const uint32_t* Words() const { return heap ? heap : local; }
};
struct Iterator {
    uint32_t bit, word;
    const Bits* array;
    uint32_t mask, index, base;
};
static_assert(sizeof(Iterator) == 24);

// 403600 has thousands of callers. Keep even ECX (iterator), EDX (candidates)
// and EAX (leading zeros, or count at end) as stock leaves them. No XMM use.
// Usually the next bit is in this word. Only compute the bound on a miss.
__declspec(naked) unsigned __fastcall Next(Iterator*) {
    __asm {
        mov eax, [ecx+8]
        mov edx, [eax]
        add eax, 12
        test edx, edx
        cmovz edx, eax
        mov eax, [ecx+4]
        push esi
        mov esi, edx
        mov edx, [edx+eax*4]
        and edx, [ecx+12]
        jz advance
    found:
        mov eax, edx
        neg eax
        and eax, edx
        mov [ecx], eax
        bsf eax, edx
        mov esi, [ecx+20]
        add esi, eax
        mov [ecx+16], esi
        xor eax, 31
        pop esi
        ret
    advance:
        push edi
        mov edi, [ecx+8]
        mov edi, [edi+4]
        // For zero count the original still reads word zero, then ends.
        dec edi
        sar edi, 5
    skip:
        inc eax
        add dword ptr [ecx+20], 32
        cmp eax, edi
        jg exhausted
        mov dword ptr [ecx+12], -1
        mov edx, [esi+eax*4]
        test edx, edx
        jz skip
        mov [ecx+4], eax
        pop edi
        jmp found
    exhausted:
        mov [ecx+4], eax
        mov eax, [ecx+8]
        mov eax, [eax+4]
        mov [ecx+16], eax
        pop edi
        pop esi
        ret
    }
}

struct List { void** groups; int count; };
using Draw = void(__fastcall*)(List*, void*, void*, void*, void*, int*);
Draw drawBase = (Draw)0xCE15B0, drawDepth = (Draw)0xCDA380;

// Two sparse arrays, same walk. Keep a word in registers between draws.
// A draw can run arbitrary engine code. Refresh storage, limits and live
// bits afterwards, excluding exactly the slots already visited in this word.
template<unsigned Offset, unsigned Stride>
int Walk(List* list, void* view, const Bits* visible, Draw draw) {
    int any = 0;
    for (int g = 0; g < list->count; ++g) {
        void* group = list->groups[g];
        auto& live = ub::At<Bits>(group, Offset + 24);
        int bound = 0;
        for (int word = 0; word * 32 < live.count; ++word) {
            uint32_t pending = live.Words()[word], visited = 0;
            while (pending) {
                unsigned long bit;
                _BitScanForward(&bit, pending);
                const int index = word * 32 + int(bit);
                if (index >= live.count) break;
                visited |= 1u << bit;
                pending &= pending - 1;
                auto* item = ub::At<uint8_t*>(group, Offset) + Stride * index;
                const int id = ub::At<int>(item, 0);
                if (visible->Words()[id / 32] & (1u << (id & 31))) {
                    draw(list, nullptr, view, item, group, &bound);
                    any = 1;
                    if (word * 32 >= live.count) break;
                    pending = live.Words()[word] & ~visited;
                }
            }
        }
    }
    return any;
}
int __fastcall BasePass(List* list, void*, void* view, const Bits* visible) {
    return Walk<0x30, 160>(list, view, visible, drawBase);
}
int __fastcall DepthPass(List* list, void*, void* view, const Bits* visible) {
    return Walk<0x18, 16>(list, view, visible, drawDepth);
}
// The other lists of the same template that a frame walks every time: the base pass has five for every depth group, one per kind of baked light, and
// the depth pass has three, two of them through CE0B60. 107F430 fills the velocity buffer of the engine's own motion blur, which all presets of the game
// leave off (MotionBlur=false). The members before the list differ, so does the size of an entry.
// Left as they are: the hit test of the editor (1082930, never runs in the game) and three lists per kind of dynamic light (F27BA0 and on).
Draw drawMore[6] = { (Draw)0xCE1400, (Draw)0xCE1490, (Draw)0xCE1520, (Draw)0xCE1640, (Draw)0x107E170, (Draw)0xCDA410 };
ub::Counter walks;                                                       // render thread counts, the log reads
template<int N, unsigned Offset, unsigned Stride>
int __fastcall MorePass(List* list, void*, void* view, const Bits* visible) {
    walks += 1;
    return Walk<Offset, Stride>(list, view, visible, drawMore[N]);
}

// Both sparse light loops in 101EB10 start by dereferencing the light
// object to decide between 103DCF0 and 103DD70(checkBounds=1). Both
// reject disjoint spheres before calling anything. Test the compact
// record first so distant lights need neither the pointer chase nor call.
struct Light { uint32_t info[4]; float sphere[4]; uint32_t flags[4]; };
struct LightWalk {
    uint32_t info[4];
    float center[4], extentYZ[2], radius;
    uint32_t rest[3];
    const Light** lights;
    Iterator it;
};
static_assert(sizeof(Light) == 48 && offsetof(LightWalk, it) == 0x3C);
inline bool Disjoint(__m128 center, __m128 radius, const Light& light) {
    const __m128 sphere = _mm_loadu_ps(light.sphere);
    const __m128 d = _mm_sub_ps(sphere, center);
    const __m128 sq = _mm_mul_ps(d, d);
    // Preserve stock (z*z + y*y) + x*x and ordered <, including NaNs.
    const __m128 zy = _mm_add_ss(_mm_shuffle_ps(sq, sq, 0xAA), _mm_shuffle_ps(sq, sq, 0x55));
    const __m128 r = _mm_add_ss(_mm_shuffle_ps(sphere, sphere, 0xFF), radius);
    return (_mm_movemask_ps(_mm_cmplt_ss(_mm_mul_ss(r, r), _mm_add_ss(zy, sq))) & 1) != 0;
}
void __fastcall NextLight(Iterator* it) {
    auto* walk = reinterpret_cast<const LightWalk*>((const char*)it - offsetof(LightWalk, it));
    const int count = it->array->count;
    const auto* words = it->array->Words();
    const __m128 center = _mm_loadu_ps(walk->center), radius = _mm_load_ss(&walk->radius);
    for (;;) {
        uint32_t left = words[it->word] & it->mask;
        while (left) {
            unsigned long bit;
            _BitScanForward(&bit, left);
            it->index = it->base + bit;
            it->bit = 1u << bit;
            if (it->index >= unsigned(count) || !Disjoint(center, radius, (*walk->lights)[it->index])) return;
            it->mask &= ~it->bit;
            left &= left - 1;
        }
        ++it->word;
        it->base += 32;
        if (it->base >= unsigned(count)) { it->index = count; return; }
        it->mask = ~0u;
    }
}

// Occlusion history. No retained state across objects or frames.
__forceinline uint32_t HistoryHash(uint32_t a) {
    // BCC940 with the second input fixed at zero.
    uint32_t b = (0x9E3779B9u - a) ^ (a << 8);
    uint32_t c = (0u - b - a) ^ (b >> 13);
    a = (a - b - c) ^ (c >> 12);
    b = (b - a - c) ^ (a << 16);
    c = (c - b - a) ^ (b >> 5);
    a = (a - b - c) ^ (c >> 3);
    b = (b - a - c) ^ (a << 10);
    return (c - b - a) ^ (b >> 15);
}
struct History { uint32_t key, data[4]; int next, bucket; };
template<class T> struct Map {
    T* items;
    uint32_t storage[12];
    int* heads;
    uint32_t size;
};
int* __fastcall FindHistory(const Map<History>* map, void*, int* out, uint32_t key) {
    int i = map->heads ? map->heads[HistoryHash(key) & (map->size - 1)] : -1;
    while (i != -1 && map->items[i].key != key) i = map->items[i].next;
    *out = i;
    return out;
}

// 108EC30, triangle index remapping. Stock calls _allmul twice per key
// and DA71B0 for each cyclic ordering. Preserve signed extension and
// addition (even for indices wider than 16 bits), including carries.
struct Face { uint32_t low, high; int offset, next, bucket; };
static_assert(offsetof(Map<Face>, heads) == 0x34 && sizeof(Face) == 20 && sizeof(History) == 28);
int FindFace(const Map<Face>& map, int a, int b, int c) {
    uint64_t key = (uint64_t(a) << 32) + (uint64_t(b) << 16) + uint64_t(c);
    uint32_t low = uint32_t(key), high = uint32_t(key >> 32);
    int i = map.heads[(low + 23 * high) & (map.size - 1)];
    for (; i != -1; i = map.items[i].next) {
        const Face& f = map.items[i];
        if (f.low == low && f.high == high) return i;
    }
    return -1;
}
void __fastcall Remap(void* model, void* lod, uint32_t* indices, uint8_t* found) {
    void* mesh = ub::At<void*>(model, 0x24);
    void* data = ub::At<void*>(model, 0x40);
    const auto& map = ub::At<Map<Face>>(mesh, 0x208);
    if (!map.heads) return;
    const int split = ub::At<int>(mesh, 0x160);
    const int* parent = ub::At<int*>(data, 0x8C);
    const int* src = ub::At<int*>(data, 0x7C);
    const int count = ub::At<int>(data, 0x80);
    auto root = [&](int i) { while (i >= split) i = parent[i]; return i; };
    auto vertex = [&](int i) {
        return i < split ? ub::At<uint32_t*>(mesh, 0x15C)[i] : ub::At<uint32_t>(lod, 0x84) + unsigned(i - split);
    };
    for (int i = 0; i < count; i += 3) {
        const int x = src[i], y = src[i + 1], z = src[i + 2];
        const int a = root(x), b = root(y), c = root(z);
        int hit = FindFace(map, a, b, c);
        if (hit == -1) hit = FindFace(map, c, a, b);
        if (hit == -1) hit = FindFace(map, b, c, a);
        if (hit == -1) continue;
        const int at = map.items[hit].offset;
        found[at] = 1;
        indices[at] = vertex(z);
        indices[at + 1] = vertex(y);
        indices[at + 2] = vertex(x);
    }
}
// Enter at the loop head after a nonempty test. The continuation needs
// EDI = model, EBX = LOD and the two populated buffers. No live FP values.
uintptr_t faceExit = 0x1091035;
__declspec(naked) void FaceLoop() {
    __asm {
        mov ecx, [esp+14h]
        mov edx, ebx
        push [esp+0B8h]
        push [esp+54h]
        mov edi, ecx
        call Remap
        jmp dword ptr [faceExit]
    }
}

// Non-reflected engine CRC. Each table row advances a byte's contribution
// by one more zero byte, so eight independent lookups replace eight serial ones.
struct CrcTables {
    uint32_t row[8][256]{};
    constexpr CrcTables() {
        for (unsigned i = 0; i < 256; ++i) {
            uint32_t x = i << 24;
            for (int j = 0; j < 8; ++j) {
                for (int bit = 0; bit < 8; ++bit) x = (x << 1) ^ (x >> 31 ? 0x04C11DB7u : 0);
                row[j][i] = x;
            }
        }
    }
};
constexpr CrcTables crc{};
uint32_t __cdecl Checksum(const uint8_t* p, int len, uint32_t seed) {
    uint32_t x = ~seed;
    const auto& t = crc.row;
    for (; len >= 8; len -= 8, p += 8) {
        uint32_t a;
        memcpy(&a, p, sizeof(a));
        a ^= _byteswap_ulong(x);
        x = t[7][a & 255] ^ t[6][(a >> 8) & 255] ^ t[5][(a >> 16) & 255] ^ t[4][a >> 24]
          ^ t[3][p[4]] ^ t[2][p[5]] ^ t[1][p[6]] ^ t[0][p[7]];
    }
    for (; len > 0; --len) x = (x << 8) ^ t[0][(x >> 24) ^ *p++];
    return ~x;
}

bool Matches(uintptr_t start, unsigned length, uint32_t expected) {
    uint32_t h = 2166136261u;
    for (unsigned i = 0; i < length; ++i) h = (h ^ ub::Global<uint8_t>(start + i)) * 16777619u;
    if (h == expected) return true;
    ub::Log("SKIP FastDraw: unexpected code at %08X", unsigned(start));
    return false;
}
bool Install() {
    int cpu[4];
    __cpuid(cpu, 1);
    if (!(cpu[3] & (1 << 26))) return false; // /arch:SSE2, no SSE4 or AVX required
    void* original;
    if (!Matches(0x403600, 0xBC, 0x9F0A1866)) return false;
    bool ok = ub::HookFn(0x403600, (void*)Next, &original, "\x55\x8B\xEC\x83\xEC\x08", 6, "next set bit");
    if (Matches(0xCE4E70, 0x132, 0xDC2B6E6E))
        ok &= ub::HookFn(0xCE4E70, (void*)BasePass, &original, "\x83\xEC\x2C\x55\x56\x57\x8B\xF9", 8, "base draw list");
    if (Matches(0xCE0A20, 0x131, 0xB493FD4B))
        ok &= ub::HookFn(0xCE0A20, (void*)DepthPass, &original, "\x83\xEC\x2C\x55\x56\x57\x8B\xF9", 8, "depth draw list");
    if (ub::CfgBool("FastDraw", "AllDrawLists", true)) {
        int n = 0;
        n += Matches(0xCE4AB0, 0x131, 0x8124869E) && ub::HookFn(0xCE4AB0, (void*)MorePass<0, 0x28, 16>, &original, "\x83\xEC\x2C\x55\x56\x57\x8B\xF9", 8, "draw list 1");
        n += Matches(0xCE4BF0, 0x132, 0xF92F5C78) && ub::HookFn(0xCE4BF0, (void*)MorePass<1, 0x28, 160>, &original, "\x83\xEC\x2C\x55\x56\x57\x8B\xF9", 8, "draw list 2");
        n += Matches(0xCE4D30, 0x132, 0x8380F675) && ub::HookFn(0xCE4D30, (void*)MorePass<2, 0x28, 160>, &original, "\x83\xEC\x2C\x55\x56\x57\x8B\xF9", 8, "draw list 3");
        n += Matches(0xCE4FB0, 0x132, 0x690F03F6) && ub::HookFn(0xCE4FB0, (void*)MorePass<3, 0x28, 160>, &original, "\x83\xEC\x2C\x55\x56\x57\x8B\xF9", 8, "draw list 4");
        n += Matches(0x107F430, 0x131, 0xC2CEA02B) && ub::HookFn(0x107F430, (void*)MorePass<4, 0x1C, 16>, &original, "\x83\xEC\x2C\x55\x56\x57\x8B\xF9", 8, "draw list 5");
        n += Matches(0xCE0B60, 0x131, 0x98EB2550) && ub::HookFn(0xCE0B60, (void*)MorePass<5, 0x1C, 16>, &original, "\x83\xEC\x2C\x55\x56\x57\x8B\xF9", 8, "draw list 6");
        ub::Log("FastDraw: %d of 6 more draw lists", n);
    }
    if (Matches(0x1039860, 0x65, 0xF3DCBE98) && Matches(0xBCC940, 0x73, 0x40058900))
        ok &= ub::HookFn(0x1039860, (void*)FindHistory, &original, "\x53\x56\x8B\xF1\x57\x8B\x7E\x34", 8, "occlusion history");
    // Only these four callers have LightWalk at ESP+18h and the iterator
    // at ESP+54h. Check both the stack layout and the rejection paths.
    if (Matches(0x101EB10, 0x3CF, 0x2C4D698B) && Matches(0x103DCF0, 0x7F, 0xC1FD05A8)
        && Matches(0x103DD70, 0x17B, 0x4A3A1D08)) {
        ok &= ub::PatchCall(0x101ECA5, 0x403600, (void*)NextLight, "first environment light");
        ok &= ub::PatchCall(0x101ED9E, 0x403600, (void*)NextLight, "next environment light");
        ok &= ub::PatchCall(0x101EDFC, 0x403600, (void*)NextLight, "first scene light");
        ok &= ub::PatchCall(0x101EEB4, 0x403600, (void*)NextLight, "next scene light");
    }
    // Also check the entire interior block and its exit before bypassing it.
    if (Matches(0x1090D40, 0x2F5, 0xFF50A02E) && Matches(0xDA71B0, 0x68, 0x872A149B)
        && !memcmp((void*)0x1091035, "\x8B\x47\x24\x83\xB8\x48\x02\x00\x00\x00", 10)) {
        ok &= ub::HookFn(0x1090D40, (void*)FaceLoop, &original, "\x8B\x4C\x24\x14\x8B\x51\x40\x8B\x7C\x24\x18", 11, "triangle remap");
    } else ub::Log("SKIP triangle remap: unexpected loop or exit");
    return ok;
}
void Ready() {
    // 1112DB0 constructs the engine table during startup. Keep stock until then.
    if (!Matches(0x10DC4D0, 0x39, 0x0FEE0CA3)) return;
    if (memcmp((void*)0x204A3D0, crc.row[0], sizeof(crc.row[0]))) {
        ub::Log("SKIP engine CRC: unexpected table");
        return;
    }
    void* original;
    ub::HookFn(0x10DC4D0, (void*)Checksum, &original, "\x8B\x54\x24\x08\x8B\x44\x24\x0C", 8, "engine CRC");
}
} // namespace
static void PostTick(float) {
    static double said; static unsigned last, ticks; ++ticks; const double now = ub::Now(); if (now - said < (last ? 60 : 5)) return; said = now;
    if (const unsigned n = walks.Since(last)) ub::Log("FastDraw: %.1f walks of the other draw lists per picture", double(n) / ticks);
    ticks = 0;
}
UB_MODULE(fastDraw, "FastDraw", Install, Ready, nullptr, PostTick);
