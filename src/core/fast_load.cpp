// Startup work on the threads that already own it. See docs/dev/LOADING.md.
#include "core.h"
#include <atomic>
#include <cstring>
#include <intrin.h>
#include <wbemidl.h>
#pragma comment(lib, "oleaut32.lib")

namespace fast_load {
using u32 = uint32_t;
using i64 = long long;
using Counter = std::atomic<i64>;
constexpr auto relaxed = std::memory_order_relaxed;

bool Match(uintptr_t at, unsigned n, u32 expected) {
    u32 hash = 2166136261u;
    for (unsigned i = 0; i < n; ++i) hash = (hash ^ ub::Global<uint8_t>(at + i)) * 16777619u;
    if (hash == expected) return true;
    ub::Log("SKIP FastLoad: unexpected code at %08X", unsigned(at));
    return false;
}

i64 Clock() {
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    return q.QuadPart;
}
double Ms(i64 ticks) {
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    return double(ticks) * 1000 / double(frequency.QuadPart);
}

// WindowsClient asks WMI for *all properties* of every PnP entity for each
// pad, then only reads DeviceID. Keep the same provider, result enumeration,
// product matching (including malformed IDs) and per-device hotplug visibility.
Counter probes, matches, projected, probeTicks;
HRESULT WINAPI DeviceIds(IWbemServices* services, BSTR name, long flags,
                         IWbemContext* context, IEnumWbemClassObject** result) {
    ub::slow::Scope in(ub::Shared().watch.game, "WMI device query");
    if (!flags && !context && name && !wcscmp(name, L"Win32_PNPEntity")) {
        BSTR language = SysAllocString(L"WQL");
        BSTR query = SysAllocString(L"SELECT DeviceID FROM Win32_PNPEntity");
        IEnumWbemClassObject* rows = nullptr;
        HRESULT hr = language && query
            ? services->ExecQuery(language, query, 0, nullptr, &rows) : E_OUTOFMEMORY;
        SysFreeString(query);
        SysFreeString(language);
        if (SUCCEEDED(hr) && rows) {
            *result = rows;
            projected.fetch_add(1, relaxed);
            return hr;
        }
        if (rows) rows->Release();
    }
    return services->CreateInstanceEnum(name, flags, context, result);
}
int __cdecl Probe(const GUID* product) {
    const i64 start = Clock();
    int found = ((decltype(&Probe))0x416CD0)(product);
    probeTicks.fetch_add(Clock() - start, relaxed);
    probes.fetch_add(1, relaxed);
    if (found) matches.fetch_add(1, relaxed);
    return found;
}
bool InstallPads(bool project, bool measure) {
    if ((!project && !measure) || !Match(0x416CD0, 0x312, 0x3EEAC412)
        || !Match(0x4184AB, 0x10, 0xE59C7FB6)) return false;
    if (measure) ub::PatchCall(0x4184AF, 0x416CD0, (void*)Probe, "time controller detection");
    if (!project) return false;
    // Replace mov eax,[ecx+48h] / call eax. COM stdcall, five DWORDs
    // already pushed including this, HRESULT tested at 416DD4.
    uint8_t call[5] = {0xE8};
    uintptr_t rel = (uintptr_t)DeviceIds - 0x416DD4;
    memcpy(call + 1, &rel, 4);
    return ub::PatchBytes(0x416DCF, call, "\x8B\x41\x48\xFF\xD0", 5, "controller DeviceID query");
}

// Target four variable-length shader bytecode keys. Leave the shared
// entry point to FastDraw and its short keys.
// Byte-swap the *table* once so the running state consumes little endian
// words directly. This is the engine polynomial, not hardware CRC32C.
struct Tables {
    u32 row[8][256]{};
    constexpr Tables() {
        for (u32 i = 0; i < 256; ++i) {
            u32 x = i << 24;
            for (int lane = 0; lane < 8; ++lane) {
                for (int bit = 0; bit < 8; ++bit)
                    x = (x << 1) ^ (x >> 31 ? 0x04C11DB7u : 0);
                row[lane][i] = (x >> 24) | ((x >> 8) & 0xff00u) | ((x << 8) & 0xff0000u) | (x << 24);
            }
        }
    }
};
constexpr Tables tables;

u32 Checksum(const uint8_t* p, int n, u32 seed) {
    u32 x = _byteswap_ulong(~seed);
    const auto& t = tables.row;
    for (; n >= 8; n -= 8, p += 8) {
        u32 a, b;
        memcpy(&a, p, 4);
        memcpy(&b, p + 4, 4);
        a ^= x;
        x = t[7][a & 255] ^ t[6][(a >> 8) & 255] ^ t[5][(a >> 16) & 255] ^ t[4][a >> 24]
          ^ t[3][b & 255] ^ t[2][(b >> 8) & 255] ^ t[1][(b >> 16) & 255] ^ t[0][b >> 24];
    }
    for (; n > 0; --n) x = (x >> 8) ^ t[0][uint8_t(x ^ *p++)];
    return ~_byteswap_ulong(x);
}
bool TableReady(const u32* engine) {
    for (int i = 0; i < 256; ++i)
        if (_byteswap_ulong(engine[i]) != tables.row[0][i]) return false;
    return true;
}
std::atomic<bool> checked, finished;
bool fastCrc, measureLoads;
Counter crcCalls, crcBytes, crcTicks, crcFallback;
u32 __cdecl ShaderCrc(const uint8_t* p, int n, u32 seed) {
    auto original = (decltype(&ShaderCrc))0x10DC4D0;
    if (finished.load(relaxed)) return original(p, n, seed);
    if (fastCrc && !checked.load(relaxed)) {
        if (!TableReady((const u32*)0x204A3D0)) {
            crcFallback.fetch_add(1, relaxed);
            return original(p, n, seed);
        }
        checked.store(true, relaxed);
    }
    if (!measureLoads) return Checksum(p, n, seed);
    i64 start = Clock();
    u32 result = fastCrc ? Checksum(p, n, seed) : original(p, n, seed);
    crcTicks.fetch_add(Clock() - start, relaxed);
    crcCalls.fetch_add(1, relaxed);
    if (n > 0) crcBytes.fetch_add(n, relaxed);
    return result;
}
int InstallCrc() {
    if (!Match(0x10DC4D0, 0x39, 0x0FEE0CA3) || !Match(0x1112DB0, 0x49, 0xC47FD826)) return 0;
    int count = 0;
    count += ub::PatchCall(0xB1CA4E, 0x10DC4D0, (void*)ShaderCrc, "shader key");
    count += ub::PatchCall(0xB1D1A8, 0x10DC4D0, (void*)ShaderCrc, "shader search");
    count += ub::PatchCall(0xB1D467, 0x10DC4D0, (void*)ShaderCrc, "shader insert");
    count += ub::PatchCall(0xB23FDC, 0x10DC4D0, (void*)ShaderCrc, "shader rehash");
    return count;
}

// Only the synchronous FArchiveFileReaderWindows, opened GENERIC_READ,
// FILE_SHARE_READ. Extend the trailing byte array in its own allocation.
// No handle cache, shared cursor, replacement Serialize or alternate lifetime.
constexpr int block = 1024;
constexpr int capacity = 31 * block; // still fits the engine's 32 KiB size class
constexpr unsigned dataOffset = 0x9c;
static_assert(dataOffset + capacity <= 32768);
using Malloc = void*(__fastcall*)(void*, void*, u32, u32);
using Fill = int(__fastcall*)(void*, void*, int, int);
using Seek = void(__fastcall*)(void*, void*, int);
std::atomic<void*> readers[64];
Counter fills, bytes, readTicks, fallback, extended, smallFills;
bool readAhead;

// Claim a slot BEFORE requesting extra space. Readers never wait for a
// slot. Discard the registration before the allocator can reuse the address.
void* MakeReader(void* heap, bool grow) {
    auto alloc = (Malloc)ub::VT(heap, 4);
    if (grow && !finished.load(relaxed)) {
        for (auto& slot : readers) {
            void* empty = nullptr;
            if (!slot.compare_exchange_strong(empty, (void*)&slot)) continue;
            void* r = alloc(heap, nullptr, dataOffset + capacity, 8);
            slot.store(r);
            if (r) {
                extended.fetch_add(1, relaxed);
                return r;
            }
            break;
        }
    }
    return alloc(heap, nullptr, dataOffset + block, 8);
}
void* __fastcall Allocate(void* heap, HANDLE file) {
    // Only disk files that can use a full buffer, with a signed 32-bit size.
    bool grow = false;
    if (!finished.load(relaxed) && GetFileType(file) == FILE_TYPE_DISK) {
        DWORD high = 0;
        DWORD low = GetFileSize(file, &high);
        grow = !high && low >= capacity && low <= INT_MAX;
    }
    return MakeReader(heap, grow);
}
bool Registered(void* r, bool release) {
    for (auto& slot : readers) {
        if (slot.load() != r) continue;
        if (release) slot.store(nullptr);
        return true;
    }
    return false;
}
void __fastcall Destroy(void* r, void* edx) {
    Registered(r, true);
    ((decltype(&Destroy))0x1128490)(r, edx);
}

// Preserve the first fill after open or seek. Only coalesce after the
// caller actually consumed its previous buffer, up to the recorded EOF.
int Refill(void* r, void* edx, int pos, int limit, Fill stock, Seek seek) {
    const int size = ub::At<int>(r, 0x8c);
    int& base = ub::At<int>(r, 0x94);
    int& count = ub::At<int>(r, 0x98);
    if (finished.load(relaxed) || pos < 0 || pos >= size || pos != ub::At<int>(r, 0x90)
        || count <= 0 || base < 0 || base >= pos || pos - base != count
        || limit < capacity || size - pos <= block || ub::At<int>(r, 0x2c) || !Registered(r, false))
        return stock(r, edx, pos, limit);

    const DWORD wanted = DWORD(size - pos < capacity ? size - pos : capacity);
    DWORD got = 0;
    BOOL ok = ReadFile(ub::At<HANDLE>(r, 0x74), (uint8_t*)r + dataOffset, wanted, &got, nullptr);
    if (ok && got == wanted) {
        base = pos;
        count = int(got);
        fills.fetch_add(1, relaxed);
        bytes.fetch_add(got, relaxed);
        return 1;
    }
    // A speculative read can cross a locked range. Retry only what the
    // engine asked for at the old cursor. Its own error path logs failure.
    fallback.fetch_add(1, relaxed);
    seek(r, nullptr, pos);
    if (ub::At<int>(r, 0x2c)) return 1;
    return stock(r, edx, pos, limit);
}
int __fastcall Precache(void* r, void* edx, int pos, int limit) {
    auto stock = (Fill)0x1127610;
    if (finished.load(relaxed)) return stock(r, edx, pos, limit);
    if (!measureLoads) return Refill(r, edx, pos, limit, stock, (Seek)0x11276F0);
    i64 start = Clock();
    int result = readAhead ? Refill(r, edx, pos, limit, stock, (Seek)0x11276F0)
                           : stock(r, edx, pos, limit);
    readTicks.fetch_add(Clock() - start, relaxed);
    if (ub::At<int>(r, 0x98) <= block) smallFills.fetch_add(1, relaxed);
    return result;
}
bool InstallReader(bool grow) {
    // Verify the entire factory, constructor, seek, fill, consumer and
    // destruction path before enabling anything. Allocate goes in LAST.
    if (!Match(0x1129750, 0x150, 0x98293149) || !Match(0x11283E0, 0xA2, 0x69513495)
        || !Match(0x11276F0, 0x69, 0xD7F10E30) || !Match(0x1127610, 0xD2, 0xA2A16E04)
        || !Match(0x1127760, 0x161, 0x4920EF40) || !Match(0x1129E70, 0x32, 0x1F308D2C)
        || !Match(0x1128490, 0x93, 0x1E4E9E3D)) return false;
    if (!ub::PatchCall(0x11277B2, 0x1127610, (void*)Precache, "file reader refill") || !grow
        || !ub::PatchCall(0x1129E73, 0x1128490, (void*)Destroy, "file reader lifetime")) return false;
    // ECX = allocator. Move ESI (file) to EDX, replace pushes and call eax.
    uint8_t call[9] = {0x8B, 0xD6, 0xE8, 0, 0, 0, 0, 0x90, 0x90};
    uintptr_t rel = (uintptr_t)Allocate - 0x112983B;
    memcpy(call + 3, &rel, 4);
    return ub::PatchBytes(0x1129834, call, "\x6A\x08\x68\x9C\x04\x00\x00\xFF\xD0", 9, "file reader storage");
}

// Only the game thread writes the milestones. The first world can be set
// well before UTdGameEngine::Tick (where Module::engineReady runs).
i64 firstWorld, ready;
bool reported;
void __fastcall World(void* world, void* edx) {
    if (!firstWorld && world) firstWorld = Clock();
    ((decltype(&World))0x11029D0)(world, edx);
}
bool Install() {
    measureLoads = ub::CfgBool("FastLoad", "LogTimes", true);
    bool pads = InstallPads(ub::CfgBool("FastLoad", "ControllerQuery", true), measureLoads);
    fastCrc = ub::CfgBool("FastLoad", "ShaderCRC", true);
    int sites = (fastCrc || measureLoads) ? InstallCrc() : 0;
    bool grow = ub::CfgBool("FastLoad", "ReadAhead", true);
    readAhead = (grow || measureLoads) && InstallReader(grow);
    if (measureLoads && Match(0xEC9782, 0x12, 0x1AB48DF2) && Match(0x11029D0, 0xE, 0xFAC40EA8))
        ub::PatchCall(0xEC9789, 0x11029D0, (void*)World, "first map world");
    ub::Log("FastLoad: ControllerQuery=%d ShaderCRC=%d (%d/4 sites) ReadAhead=%d LogTimes=%d",
            pads, fastCrc && sites, sites, readAhead, measureLoads);
    return true;
}
void Ready() {
    ready = Clock();
    finished.store(true);
}
void Tick(float) {
    if (!measureLoads || reported) return;
    void* world = ub::Global<void*>(0x1FFBCA4);
    if (!world) return;
    if (!firstWorld) firstWorld = Clock();
    void* level = ub::At<void*>(world, 0x50);
    if (!level || ub::At<int>(level, 0x40) <= 0) return;
    void** actors = ub::At<void**>(level, 0x3c);
    if (!actors || !actors[0] || !(ub::At<float>(actors[0], 0xc34) > 1.f)) return;
    reported = true;
    i64 now = Clock();
    FILETIME start, end, kernel, user, stamp;
    double age = -1;
    if (GetProcessTimes(GetCurrentProcess(), &start, &end, &kernel, &user)) {
        GetSystemTimeAsFileTime(&stamp);
        auto units = [](FILETIME t) { return (i64(t.dwHighDateTime) << 32) + t.dwLowDateTime; };
        age = double(units(stamp) - units(start)) / 10000;
    }
    auto ageAt = [&](i64 when) { return age < 0 ? -1. : age - Ms(now - when); };
    int live = 0;
    for (auto& slot : readers) if (slot.load()) ++live;
    ub::Log("FastLoad ms since process start: ready=%.1f firstWorld=%.1f running=%.1f | "
            "pads %lld (%lld projected, %lld matched) %.2f ms | shader CRC %lld calls %lld B %.2f ms (%lld fallback) | "
            "reader %lld small + %lld large refills %lld B in large reads %.2f ms (%lld retries, %lld extended, %d live)",
            ageAt(ready), ageAt(firstWorld), age, probes.load(), projected.load(), matches.load(), Ms(probeTicks.load()),
            crcCalls.load(), crcBytes.load(), Ms(crcTicks.load()), crcFallback.load(), smallFills.load(), fills.load(),
            bytes.load(), Ms(readTicks.load()), fallback.load(), extended.load(), live);
}
} // namespace fast_load
UB_MODULE(fastLoad, "FastLoad", fast_load::Install, fast_load::Ready, nullptr, fast_load::Tick);
