// Restricted to private, fingerprinted x86 routines and synthetic file data.
// Set UNBOUND_TEST_WMI=1 for a read-only local provider comparison.
#include "../src/core/fast_load.cpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include "game_file.h"
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <string>
#include <vector>
#pragma comment(lib, "ole32.lib")

namespace {
using namespace fast_load;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d %s\n", __LINE__, #c); exit(1); } } while (0)
u32 Random() {
    static u32 x = 0x8c930a11;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return x;
}

// In this PE, .text file offsets equal RVAs. Redirect imported calls and
// diagnostics before changing the private page to executable read-only.
struct Page {
    FILE* exe;
    uint8_t* p;
    Page() {
        exe = test_files::OpenGame();
        p = (uint8_t*)VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        CHECK(p && exe);
    }
    void Load(unsigned off, unsigned address, unsigned size, u32 hash) {
        CHECK(off + size <= 4096 && !fseek(exe, address - 0x400000, SEEK_SET));
        CHECK(fread(p + off, 1, size, exe) == size);
        CHECK(Match((uintptr_t)(p + off), size, hash));
    }
    void Call(unsigned off, void* fn) {
        CHECK(p[off] == 0xe8);
        u32 rel = uintptr_t(fn) - uintptr_t(p + off + 5);
        memcpy(p + off + 1, &rel, 4);
    }
    void Import(unsigned off, const void* slot) {
        CHECK(p[off] == 0xff && p[off+1] == 0x15);
        memcpy(p + off + 2, &slot, 4);
    }
    void Seal() {
        DWORD old;
        CHECK(VirtualProtect(p, 4096, PAGE_EXECUTE_READ, &old));
        CHECK(FlushInstructionCache(GetCurrentProcess(), p, 4096));
    }
    ~Page() { fclose(exe); VirtualFree(p, 0, MEM_RELEASE); }
};
volatile u32 sink;
void TestCrc() {
    Page page;
    page.Load(0, 0x10dc4d0, 0x39, 0x0fee0ca3);
    page.Load(64, 0x1112db0, 0x49, 0xc47fd826);
    u32 table[256], *ptr = table;
    memcpy(page.p + 64 + 8, &ptr, 4);
    memcpy(page.p + 0x28, &ptr, 4);
    page.Seal();
    ((void(__fastcall*)(void*)) (page.p + 64))(nullptr);
    CHECK(TableReady(table));
    table[255] ^= 1; CHECK(!TableReady(table)); table[255] ^= 1;
    auto original = (decltype(&ShaderCrc))page.p;
    uint8_t data[16400];
    for (auto& b : data) b = uint8_t(Random());
    for (int i = -2; i < 16384; ++i) {
        u32 seed = Random();
        auto* s = data + (Random() & 15);
        int len = i < 256 ? i : int(Random() % 4097);
        CHECK(original(s, len, seed) == Checksum(s, len, seed));
    }
    fastCrc = true;
    measureLoads = true;
    checked.store(true);
    auto time = [&](decltype(original) fn) {
        i64 begin = Clock();
        u32 crc = 0;
        for (int i = 0; i < 2048; ++i) crc = fn(data + (i & 15), 4096, crc);
        sink = crc;
        return Ms(Clock() - begin);
    };
    double a[3], b[3];
    for (int i = 0; i < 3; ++i) {
        a[i] = time(original);
        u32 expected = sink;
        b[i] = time(ShaderCrc);
        CHECK(sink == expected);
    }
    std::sort(a, a + 3); std::sort(b, b + 3);
    printf("CRC, median 8 MiB in 4 KiB keys: %.3f -> %.3f ms\n", a[1], b[1]);
}

Fill fill;
Seek position;
int __fastcall RefillTest(void* r, void* edx, int pos, int limit) {
    return Refill(r, edx, pos, limit, fill, position);
}
int __cdecl ErrorText(int) { return 0; }
void __cdecl Diagnostic(void*, ...) {}
auto readFile = &ReadFile;
auto seekFile = &SetFilePointer;

using Serialize = void(__fastcall*)(void*, void*, void*, int);
void Prepare(Page& page, bool grow) {
    page.Load(0, 0x1127610, 0xd2, 0xa2a16e04);
    page.Load(0xe0, 0x11276f0, 0x69, 0xd7f10e30);
    page.Load(0x150, 0x1127760, 0x161, 0x4920ef40);
    for (unsigned at : {0x1127698u, 0x1127865u}) page.Import(at - 0x1127610, &readFile);
    page.Import(0x1127701 - 0x1127610, &seekFile);
    for (unsigned at : {0x11276b3u, 0x1127715u, 0x112788du}) page.Call(at - 0x1127610, (void*)ErrorText);
    for (unsigned at : {0x11276d1u, 0x1127736u, 0x1127807u, 0x11278a6u}) page.Call(at - 0x1127610, (void*)Diagnostic);
    page.Call(0x112782f - 0x1127610, (void*)memcpy);
    if (grow) page.Call(0x11277b2 - 0x1127610, (void*)RefillTest);
    page.Seal();
}
u32 allocSize;
void* __fastcall Alloc(void*, void*, u32 size, u32 align) {
    CHECK(align == 8);
    allocSize = size;
    return calloc(1, size);
}
void* Reader() {
    uintptr_t slots[] = {0, uintptr_t(Alloc)};
    auto* vt = slots;
    auto* r = MakeReader(&vt, true);
    CHECK(r);
    return r;
}
void TestCapacity() {
    void* active[64];
    for (auto& r : active) { r = Reader(); CHECK(allocSize == capacity + dataOffset); }
    void* extra = Reader();
    CHECK(allocSize == block + dataOffset && !Registered(extra, false));
    free(extra);
    for (auto r : active) { CHECK(Registered(r, true)); free(r); }
    finished.store(true);
    extra = Reader();
    CHECK(allocSize == block + dataOffset && !Registered(extra, false));
    free(extra);
    finished.store(false);
}
struct Archive {
    void* r;
    Serialize serialize;
    Archive(Page& page, bool grow, const char* path, int size) {
        serialize = (Serialize)(page.p + 0x150);
        auto h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        CHECK(h != INVALID_HANDLE_VALUE);
        uintptr_t slots[] = {0, uintptr_t(Alloc)};
        auto* vt = slots;
        r = grow ? Allocate(&vt, h) : calloc(1, dataOffset + block);
        CHECK(r && Registered(r, false) == grow);
        ub::At<HANDLE>(r, 0x74) = h;
        ub::At<int>(r, 0x8c) = size;
    }
    void Read(void* dst, int n) { serialize(r, nullptr, dst, n); }
    void Move(int pos) { position(r, nullptr, pos); CHECK(ub::At<int>(r, 0x98) == 0); }
    int Pos() const { return ub::At<int>(r, 0x90); }
    int Error() const { return ub::At<int>(r, 0x2c); }
    ~Archive() {
        Registered(r, true);
        CloseHandle(ub::At<HANDLE>(r, 0x74));
        free(r);
    }
};
void TestReader() {
    Page original, patched;
    Prepare(original, false);
    Prepare(patched, true);
    fill = (Fill)original.p;
    position = (Seek)(original.p + 0xe0);
    constexpr int size = 8 * 1024 * 1024 + 71;
    std::vector<uint8_t> data(size), copy(size);
    for (auto& b : data) b = uint8_t(Random());
    char path[MAX_PATH];
    CHECK(GetTempFileNameA(".", "fla", 0, path));
    auto file = fopen(path, "wb");
    CHECK(file && fwrite(data.data(), 1, size, file) == size && !fclose(file));
    {
        Archive a(original, false, path, size), b(patched, true, path, size);
        CHECK(CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                          FILE_ATTRIBUTE_NORMAL, nullptr) == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION);
        uint8_t x[10000], y[10000];
        for (int i = 0; i < 12000; ++i) {
            if (i % 17 == 0) {
                int pos = Random() % size;
                a.Move(pos); b.Move(pos);
            }
            int pos = a.Pos();
            int n = std::min(size - pos, int(Random() % (i % 7 ? 257 : 10001)));
            a.Read(x, n); b.Read(y, n);
            CHECK(a.Pos() == pos + n && a.Pos() == b.Pos() && !a.Error() && !b.Error());
            CHECK(!memcmp(x, y, n) && !memcmp(x, data.data() + pos, n));
        }
        a.Move(size - 3); b.Move(size - 3);
        a.Read(x, 6); b.Read(y, 6);
        CHECK(a.Error() && b.Error() && a.Pos() == b.Pos() && !memcmp(x, y, 3));
    }
    {
        // Simulate a short speculative read. The retry of the requested
        // 1 KiB still succeeds, then a short stock fill reports an error.
        Archive b(patched, true, path, size + capacity);
        i64 before = fallback.load();
        b.Move(size - 71 - 2 * block);
        for (int i = 0; i < 32; ++i) b.Read(copy.data() + 64 * i, 64);
        CHECK(!b.Error() && fallback.load() == before + 1);
        CHECK(!memcmp(copy.data(), data.data() + size - 71 - 2 * block, 2 * block));
        b.Read(copy.data(), 1);
        CHECK(b.Error());
    }
    {
        Archive a(original, false, path, size), b(patched, true, path, size);
        auto time = [&](Archive& src, i64& reads) {
            src.Move(0);
            IO_COUNTERS start{}, end{};
            CHECK(GetProcessIoCounters(GetCurrentProcess(), &start));
            i64 begin = Clock();
            for (int i = 0; i < size; i += 64) src.Read(copy.data() + i, std::min(size - i, 64));
            double ms = Ms(Clock() - begin);
            CHECK(GetProcessIoCounters(GetCurrentProcess(), &end));
            reads = i64(end.ReadOperationCount - start.ReadOperationCount);
            CHECK(!src.Error() && src.Pos() == size && copy == data);
            return ms;
        };
        double x[3], y[3];
        i64 oldReads, newReads;
        for (int i = 0; i < 3; ++i) { x[i] = time(a, oldReads); y[i] = time(b, newReads); }
        std::sort(x, x + 3); std::sort(y, y + 3);
        CHECK(newReads * 20 < oldReads);
        printf("archive, median 8 MiB + 71 B in 64 B requests: %.3f -> %.3f ms, %lld -> %lld reads\n",
               x[1], y[1], oldReads, newReads);
    }
    CHECK(DeleteFileA(path));
}

void TestSites() {
    Page sites;
    sites.Load(0, 0x416cd0, 0x312, 0x3eeac412);
    sites.Load(0, 0x4184ab, 0x10, 0xe59c7fb6);
    sites.Load(0, 0x1129750, 0x150, 0x98293149);
    sites.Load(0, 0x11283e0, 0xa2, 0x69513495);
    sites.Load(0, 0x1128490, 0x93, 0x1e4e9e3d);
    sites.Load(0, 0x1129e70, 0x32, 0x1f308d2c);
    sites.Load(0, 0xec9782, 0x12, 0x1ab48df2);
    sites.Load(0, 0x11029d0, 0xe, 0xfac40ea8);
}

void TestWmi() {
    CHECK(SUCCEEDED(CoInitialize(nullptr)));
    IWbemLocator* locator = nullptr;
    CHECK(SUCCEEDED(CoCreateInstance(__uuidof(WbemLocator), nullptr, CLSCTX_INPROC_SERVER,
                                    __uuidof(IWbemLocator), (void**)&locator)));
    BSTR space = SysAllocString(L"\\\\.\\root\\cimv2");
    BSTR name = SysAllocString(L"Win32_PNPEntity");
    IWbemServices* services = nullptr;
    CHECK(SUCCEEDED(locator->ConnectServer(space, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &services)));
    CHECK(SUCCEEDED(CoSetProxyBlanket(services, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                                     RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE)));
    auto run = [&](bool fast, double& ms) {
        std::vector<std::wstring> ids;
        IEnumWbemClassObject* rows = nullptr;
        i64 start = Clock();
        HRESULT hr = fast ? DeviceIds(services, name, 0, nullptr, &rows)
                          : services->CreateInstanceEnum(name, 0, nullptr, &rows);
        CHECK(SUCCEEDED(hr) && rows);
        for (;;) {
            ULONG n = 0;
            IWbemClassObject* batch[20];
            CHECK(SUCCEEDED(rows->Next(10000, 20, batch, &n)));
            if (!n) break;
            for (ULONG i = 0; i < n; ++i) {
                VARIANT v{};
                CHECK(SUCCEEDED(batch[i]->Get(L"DeviceID", 0, &v, nullptr, nullptr)));
                if (v.vt == VT_BSTR && v.bstrVal) ids.emplace_back(v.bstrVal);
                VariantClear(&v);
                batch[i]->Release();
            }
        }
        rows->Release();
        ms = Ms(Clock() - start);
        std::sort(ids.begin(), ids.end());
        return ids;
    };
    for (int i = 0; i < 3; ++i) {
        double a, b;
        auto before = run(false, a);
        auto after = run(true, b);
        CHECK(before == after && projected.load() == i + 1);
        printf("WMI, %u equal DeviceIDs: %.3f -> %.3f ms\n", unsigned(before.size()), a, b);
    }
    services->Release(); locator->Release();
    SysFreeString(name); SysFreeString(space);
    CoUninitialize();
}

// Reconnect only the imports and constants of the engine's existing
// controller classifier. Never open or acquire any of the listed devices.
void BindClassifier(Page& page, bool fast) {
    constexpr unsigned base = 0x416cd0;
    page.Load(0, base, 0x312, 0x3eeac412);
    page.Call(0x416cee - base, (void*)memset);
    static auto init = &CoInitialize;
    static auto create = &CoCreateInstance;
    static auto security = &CoSetProxyBlanket;
    static auto uninit = &CoUninitialize;
    page.Import(0x416d07 - base, &init);
    page.Import(0x416d26 - base, &create);
    page.Import(0x416dba - base, &security);
    page.Import(0x416fd1 - base, &uninit);
    auto bind = [&](unsigned at, const void* address) { memcpy(page.p + (at - base), &address, 4); };
    static auto alloc = &SysAllocString;
    static auto release = &SysFreeString;
    static auto parse = &swscanf_s;
    static auto find = (const wchar_t*(__cdecl*)(const wchar_t*, const wchar_t*))wcsstr;
    bind(0x416d40, &alloc); bind(0x416f50, &release);
    bind(0x416e0b, &parse); bind(0x416e11, &find);
    bind(0x416d13, &__uuidof(IWbemLocator)); bind(0x416d1d, &__uuidof(WbemLocator));
    bind(0x416d46, L"\\\\.\\root\\cimv2"); bind(0x416d5c, L"Win32_PNPEntity");
    bind(0x416d71, L"DeviceID"); bind(0x416e70, L"IG_");
    bind(0x416e83, L"VID_"); bind(0x416e9f, L"VID_%4X");
    bind(0x416eb7, L"PID_"); bind(0x416ecb, L"PID_%4X");
    if (fast) {
        page.p[0x416dcf - base] = 0xe8;
        page.Call(0x416dcf - base, (void*)DeviceIds);
    }
    page.Seal();
}
BOOL CALLBACK ListController(const DIDEVICEINSTANCEW* device, void* out) {
    ((std::vector<GUID>*)out)->push_back(device->guidProduct);
    return DIENUM_CONTINUE;
}
void TestControllers() {
    HMODULE module = LoadLibraryExW(L"dinput8.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    CHECK(module);
    auto create = (decltype(&DirectInput8Create))GetProcAddress(module, "DirectInput8Create");
    const GUID iid = {0xbf798031, 0x483a, 0x4da2, {0xaa, 0x99, 0x5d, 0x64, 0xed, 0x36, 0x97, 0x00}};
    IDirectInput8W* input = nullptr;
    CHECK(create && SUCCEEDED(create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, iid, (void**)&input, nullptr)));
    std::vector<GUID> products;
    CHECK(SUCCEEDED(input->EnumDevices(DI8DEVCLASS_GAMECTRL, ListController, &products, DIEDFL_ATTACHEDONLY)));
    input->Release();
    FreeLibrary(module);
    Page original, patched;
    BindClassifier(original, false); BindClassifier(patched, true);
    auto run = [&](Page& page, double& ms) {
        std::vector<int> results;
        i64 begin = Clock();
        for (const GUID& id : products) results.push_back(((decltype(&Probe))page.p)(&id));
        ms = Ms(Clock() - begin);
        return results;
    };
    double a, b;
    auto control = run(original, a);
    i64 queries = projected.load();
    CHECK(run(patched, b) == control && projected.load() - queries == i64(products.size()));
    printf("x86 controller classifier, %u attached, %u match: %.3f -> %.3f ms\n",
           unsigned(products.size()), unsigned(std::count(control.begin(), control.end(), 1)), a, b);
}
}
int main() {
    TestSites();
    TestCrc();
    TestCapacity();
    TestReader();
    if (getenv("UNBOUND_TEST_WMI")) { TestWmi(); TestControllers(); }
    return 0;
}
