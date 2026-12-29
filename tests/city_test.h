// What the tests of the prepared city share: the mod's services for city_mirrors.cpp, and new sums for a file that was changed on purpose.
#pragma once
#ifndef CHECK
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#endif
#include "../src/render/city_mirrors.cpp"
#include <cstdarg>
#include <cstdio>
#include <string>
#include <mutex>

namespace ub {
HMODULE self = reinterpret_cast<HMODULE>(1);              // no tool is started beside a test, except in city_process_test.cpp
HMODULE Self() { return self; }
double clockNow = 100;
double Now() { return clockNow; }
BasePassHooks base;
bool RegisterBasePass(const BasePassHooks& h) { base = h; return true; }
void RegisterEffect(const EffectHooks&) {}
bool RenderTarget::Ensure(IDirect3DDevice9* d, UINT a, UINT b, D3DFORMAT f) { owner = d; w = a; h = b; fmt = f; tex = (IDirect3DTexture9*)this; return true; }
void RenderTarget::Release() { *this = {}; }
// A preparation worker can log while the render thread records a refusal.
std::mutex logLock;
char logged[1 << 16];                                                       // no memory is asked for: this is called when there is none
void Log(const char* f, ...) {
    std::lock_guard guard(logLock);
    const size_t n = strlen(logged);
    if (n >= sizeof logged - 1) return;
    va_list a;
    va_start(a, f);
    vsnprintf(logged + n, sizeof logged - n - 1, f, a);
    va_end(a);
    strcat_s(logged, "\n");
}
int Told(const char* what) {
    std::lock_guard guard(logLock);
    int n = 0;
    for (const char* p = logged; (p = strstr(p, what)) != nullptr; ++p) ++n;
    return n;
}
std::string where = ".";
void CfgStr(const char*, const char* key, const char* def, char* out, size_t cap) { strcpy_s(out, cap, !strcmp(key, "CityFolder") ? where.c_str() : def); }
int CfgInt(const char*, const char* key, int def) { return !strcmp(key, "GlassReflections") ? 3 : def; }
namespace city {
int begins, ends; RECT place; IDirect3DTexture9* picture; Counts noGlass;
bool Begin(IDirect3DDevice9*, IDirect3DTexture9* p, const RECT& r) { ++begins; picture = p; place = r; return true; }
void End() { ++ends; }
void Drop() {}
const Counts& Seen() { return noGlass; }
}
}

// The sums as the tool would have written them. Changes nothing where the tables lead outside of the file.
inline void Seal(std::vector<char>& file) {
    using namespace ub::city;
    auto& h = *(FileHead*)file.data();
    const uint64_t size = file.size(), parts = sizeof h + uint64_t(h.classes) * sizeof(UbCityClass) + uint64_t(h.materials) * sizeof(UbCityMaterial) + uint64_t(h.textures) * sizeof(FileTexture);
    if (h.head > size || h.head < sizeof h) return;
    auto put = [&](uint64_t sum, uint64_t at, uint64_t bytes) { if (sum + 4 <= h.head && at <= size && bytes <= size - at) *(uint32_t*)&file[size_t(sum)] = Sum(&file[size_t(at)], size_t(bytes)); };
    if (parts + uint64_t(h.parts) * sizeof(FilePart) <= h.head) {
        auto t = (const FileTexture*)&file[size_t(parts) - size_t(h.textures) * sizeof(FileTexture)];
        auto p = (const FilePart*)&file[size_t(parts)];
        uint64_t sum = parts + uint64_t(h.parts) * sizeof *p;
        for (uint32_t i = 0; i < h.parts; ++i) sum += uint64_t(p[i].chunks) * sizeof(UbCityChunk);
        for (uint32_t i = 0; i < h.textures; ++i, sum += 4) put(sum, t[i].at, t[i].bytes);
        for (uint32_t i = 0; i < h.parts; ++i) for (uint32_t k = 0; k < UbCityStreamCount; ++k)
            for (uint32_t from = 0; from < p[i].counts[k] && sum < h.head; sum += 4) {
                const uint32_t n = std::min(PerBlock(k), p[i].counts[k] - from);
                put(sum, p[i].at[k] + uint64_t(from) * kStride[k], uint64_t(n) * kStride[k]);
                from += n;
            }
    }
    if (h.sources <= size / kSource) h.sourceSum = Sum(&file[file.size() - size_t(h.sources) * kSource], size_t(h.sources) * kSource);
    h.sum = HeadSum(file.data(), h.head);
}
