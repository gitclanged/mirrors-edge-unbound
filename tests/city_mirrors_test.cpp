// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
// Loading and showing the prepared city: a made-up file, a renderer that writes everything down, and level parts that come and go.
#include "game_image.h"
#include <atomic>
bool noThread;                                                              // no addresses left for the stack of the reader
std::atomic<int> readError;                                                 // of everything but the tables, 0 none
HANDLE WINAPI Thread(SECURITY_ATTRIBUTES* a, SIZE_T n, LPTHREAD_START_ROUTINE f, void* p, DWORD how, DWORD* id) { return noThread ? nullptr : CreateThread(a, n, f, p, how, id); }
BOOL WINAPI Reads(HANDLE f, void* to, DWORD n, DWORD* got, OVERLAPPED* at) { if (readError && at->Offset) { SetLastError(readError); return FALSE; } return ReadFile(f, to, n, got, at); }
#define CreateThread Thread
#define ReadFile Reads
#include "city_test.h"
#undef CreateThread
#undef ReadFile
#include <array>
#include <map>
#include <new>
#include "../tools/city/output.h"

// Memory that runs out: the n-th request from now on is refused, once
std::atomic<int> refuseIn{ -1 }, asked;
void* operator new(size_t n) { ++asked; if (refuseIn >= 0 && !refuseIn--) throw std::bad_alloc(); if (void* p = malloc(n ? n : 1)) return p; throw std::bad_alloc(); }
void operator delete(void* p) noexcept { free(p); }
void operator delete(void* p, size_t) noexcept { free(p); }

namespace {
struct Fake : IUbCity {
    struct P { UbCityPart part; std::vector<char> data[UbCityStreamCount]; std::vector<char> seen[UbCityStreamCount]; bool finished = false; };
    std::map<uint32_t, P> parts;
    std::vector<UbCityClass> classes;
    std::map<std::array<uint32_t, 3>, std::vector<char>> textures;
    uint32_t next = 1, version = UbCityVersion, renders = 0, removed = 0, cleared = 0, joining = 0;
    HRESULT textureAnswer = D3D_OK;
    bool noMemory = false;
    UbCityView view{};
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    uint32_t STDMETHODCALLTYPE GetVersion() override { return version; }
    HRESULT STDMETHODCALLTYPE Begin(const UbCityClass* c, uint32_t n, const UbCityMaterial*, uint32_t, const UbCityEnvironment*) override { Clear(); --cleared; classes.assign(c, c + n); return D3D_OK; }
    HRESULT STDMETHODCALLTYPE SetTexture(uint32_t k, uint32_t l, uint32_t m, const void* d, uint32_t n) override { CHECK(k < classes.size() && l < classes[k].layers && m < classes[k].mips); textures[{k, l, m}].assign((const char*)d, (const char*)d + n); return textureAnswer; }
    HRESULT STDMETHODCALLTYPE Reserve(const uint32_t*) override { return D3D_OK; }
    HRESULT STDMETHODCALLTYPE AddPart(const UbCityPart* p, uint32_t* id) override {
        auto& q = parts[*id = next++]; q.part = *p;
        for (int k = 0; k < UbCityStreamCount; ++k) q.data[k].resize(size_t(p->counts[k]) * kStride[k]), q.seen[k].resize(p->counts[k]);
        return D3D_OK;
    }
    HRESULT STDMETHODCALLTYPE WritePart(uint32_t id, uint32_t k, uint32_t first, uint32_t n, const void* d) override {
        auto& q = parts.at(id); CHECK(!q.finished && first + n <= q.part.counts[k]);
        memcpy(&q.data[k][size_t(first) * kStride[k]], d, size_t(n) * kStride[k]);
        for (uint32_t i = first; i < first + n; ++i) { CHECK(!q.seen[k][i]); q.seen[k][i] = 1; }
        return D3D_OK;
    }
    HRESULT STDMETHODCALLTYPE FinishPart(uint32_t id) override { auto& q = parts.at(id); for (auto& s : q.seen) for (char c : s) CHECK(c); CHECK(!q.finished); q.finished = true; return D3D_OK; }
    HRESULT STDMETHODCALLTYPE RemovePart(uint32_t id) override { CHECK(parts.erase(id)); ++removed; return D3D_OK; }
    HRESULT STDMETHODCALLTYPE Render(const UbCityView* v, IDirect3DTexture9*) override { ++renders; view = *v; if (noMemory) throw std::bad_alloc(); return Finished() ? D3D_OK : S_FALSE; }
    HRESULT STDMETHODCALLTYPE GetTimes(UbCityTimes* t, BOOL) override { *t = {}; t->parts = Finished(); t->joining = joining; return D3D_OK; }
    void STDMETHODCALLTYPE Clear() override { parts.clear(); textures.clear(); classes.clear(); ++cleared; }
    uint32_t Finished() { uint32_t n = 0; for (auto& p : parts) n += p.second.finished; return n; }
} fake;

HRESULT WINAPI Ask(void*, REFIID id, void** out) { if (id != __uuidof(IUbCity)) return E_NOINTERFACE; *out = fake.version ? &fake : nullptr; return fake.version ? S_OK : E_NOINTERFACE; }
void* deviceTable[1] = { (void*)Ask };
void* deviceObject = deviceTable;
char rhi[0x20], world[0x80], level[0x60], info[0xC60], package[0x40], view[0x790], renderer[0x200], stream[8][0x80], names[12][0x90];
void *actors[1] = { info }, *list[8];
char* nameTable[12];
int scenes[2];
constexpr uint32_t kTextures = 5, kParts = 3, kClasses = 2;
std::vector<char> file;

void Name(int i, const wchar_t* s) { nameTable[i] = names[i]; wcscpy_s((wchar_t*)(names[i] + 0x10), 60, s); }
void Write(const char* map, size_t bytes = ~size_t(0)) { FILE* f = nullptr; fopen_s(&f, (ub::where + "\\" + map + ".pack").c_str(), "wb"); CHECK(f); fwrite(file.data(), 1, std::min(bytes, file.size()), f); fclose(f); }
const FileHead& H() { return *(const FileHead*)file.data(); }
const FilePart* Parts() { return (const FilePart*)(file.data() + sizeof(FileHead) + kClasses * sizeof(UbCityClass) + sizeof(UbCityMaterial) + kTextures * sizeof(FileTexture)); }
const FileTexture* Textures() { return (const FileTexture*)(file.data() + sizeof(FileHead) + kClasses * sizeof(UbCityClass) + sizeof(UbCityMaterial)); }
void Make() {
    const UbCityClass classes[kClasses] = { { 256, 256, 1, 4, UbCityE5B9G9R9 }, { 1024, 512, 1, 1, UbCityE5B9G9R9 } };    // one is larger than a block
    UbCityMaterial material{}; material.textures = 0xffff0001;
    UbCityChunk boxes[kParts]{};
    std::vector<FileTexture> t;
    std::vector<FilePart> p(kParts);
    FileHead h{};
    memcpy(h.tag, kFileTag, 8);
    h.version = kFileVersion; h.classes = kClasses; h.materials = 1; h.textures = kTextures; h.parts = kParts; h.largest = 1024 * 512 * 4;
    h.environment.skyTexture = 1024; h.environment.cubeTexture = UbCityNoTexture;
    const char* n[] = { "town_p", "town_a", "town_b" };
    uint32_t sums = kTextures;
    for (uint32_t i = 0; i < kParts; ++i) {
        strcpy_s(p[i].name, n[i]);
        p[i].top = 7; p[i].chunks = 1; p[i].firstChunk = i; p[i].firstSum = sums; boxes[i].indexCount = i == 1 ? 0 : 3;
        for (int k = 0; k < UbCityStreamCount; ++k) {                       // some streams are empty, the last one too
            p[i].counts[k] = k == UbCityNodes ? 9000 + i : k == UbCityShades ? p[i].counts[UbCityTriangles] : k == UbCitySolidIndices && i == 1 ? 0 : (k == UbCityPlanes || k == UbCityGlassVertices || k == UbCityGlassIndices) && i == 2 ? 0 : 30000 * (i + 1) + k;
            sums += Blocks(k, p[i].counts[k]);
        }
    }
    h.head = uint32_t(sizeof h + sizeof classes + sizeof material + kTextures * sizeof(FileTexture) + kParts * (sizeof(FilePart) + sizeof(UbCityChunk)) + sums * 4);
    uint64_t at = Aligned(h.head, 4096);
    for (uint32_t i = 0; i < kTextures; ++i) { t.push_back({ i == 2, i == 2 ? 0 : i - (i > 2), 0, i == 2 ? 1024 * 512 * 4u : 256 * 256 * 4u, at }); at = Aligned(at + t.back().bytes, 16); }
    for (auto& q : p) for (int k = 0; k < UbCityStreamCount; ++k) q.at[k] = at, at = Aligned(at + uint64_t(q.counts[k]) * kStride[k], 16);
    h.bytes = at;
    file.resize(size_t(at));
    for (char& c : file) c = char(game::Random());
    char* to = file.data();
    auto put = [&](const void* d, size_t b) { memcpy(to, d, b); to += b; };
    put(&h, sizeof h); put(classes, sizeof classes); put(&material, sizeof material); put(t.data(), t.size() * sizeof t[0]); put(p.data(), p.size() * sizeof p[0]); put(boxes, sizeof boxes);
    for (auto& q : p) {                                                     // what points to something points to something that is there
        auto each = [&](uint32_t k, auto one) { for (uint32_t i = 0; i < q.counts[k]; ++i) one(&file[size_t(q.at[k]) + size_t(i) * kStride[k]], i); };
        each(UbCityNodes, [&](char* d, uint32_t i) { auto& e = *(UbCityNode*)d; for (int k = 0; k < 4; ++k) { const bool leaf = k || i + 1 == q.counts[UbCityNodes]; e.lo[0][k] = float(k == 3); e.hi[0][k] = float(k == 2); e.child[k] = leaf ? i | 2 << 26 : i + 1; } });
        each(UbCityShades, [&](char* d, uint32_t i) { ((UbCityShade*)d)->material = i % 2 ? 0xffff0000 : 0x00030000; });
        each(UbCityGlassVertices, [&](char* d, uint32_t i) { auto& e = *(UbCityGlassVertex*)d; e.plane = i % q.counts[UbCityPlanes]; e.mask = UbCityNoMask; });
        each(UbCityGlassIndices, [&](char* d, uint32_t i) { *(uint32_t*)d = i % q.counts[UbCityGlassVertices]; });
        each(UbCitySolidIndices, [&](char* d, uint32_t i) { *(uint32_t*)d = i % q.counts[UbCitySolidVertices]; });
    }
    Seal(file);
}
void Whole(const char* name) {                                                                                  // is this part there, and right to the last byte?
    for (uint32_t i = 0; i < kParts; ++i) if (!strcmp(Parts()[i].name, name)) for (auto& q : fake.parts) if (!memcmp(q.second.part.counts, Parts()[i].counts, sizeof Parts()[i].counts)) {
        CHECK(q.second.finished);
        for (int k = 0; k < UbCityStreamCount; ++k) CHECK(!memcmp(q.second.data[k].data(), file.data() + Parts()[i].at[k], q.second.data[k].size()));
        return;
    }
    printf("part %s is missing\n", name); exit(1);
}


unsigned __fastcall StockLights(void*, void*, unsigned, unsigned) { return 5; }
// one picture as the game draws it; true: the glass got the city
bool Picture(double seconds = .002) {
    ub::clockNow += seconds;
    Tick(0);
    const int before = ub::city::begins, over = ub::city::ends;
    const uint32_t drawn = fake.renders;
    ub::beforeCaptures(renderer);
    CHECK(fake.renders == drawn);                                                                               // not in front of the depth pass: its answers would come late
    Before(renderer, 1);
    { const uint32_t once = fake.renders; Before(renderer, 0); CHECK(fake.renders == once && once <= drawn + 1); }  // the world in two parts, one picture of the city
    const bool shown = ub::cityShown;
    CHECK(shown ? ub::city::begins > before : ub::city::begins == before);
    CHECK(Lights(renderer, nullptr, 1, 1) == 5 && !ub::cityShown && (!shown || ub::city::ends == over + 1));
    return shown;
}
int Until(bool want, int most = 3000) { for (int i = 0; i < most; ++i) { if (Picture() == want) return i; Sleep(1); } return -1; }
void Flags(int i, unsigned f) { At<unsigned>(stream[i], 0x60) = f; }
}

int main() {
    CHECK(HelperCores(0xFF, 0xFFFF) == 0xFF00);                             // spare cores: up to eight of them
    CHECK(HelperCores(0xFF, 0xFFFFFFF) == 0xFF00 && HelperCores(0x3FF, 0xFFF) == 0xC00);
    CHECK(HelperCores(0xFF, 0xFF) == 1 && HelperCores(0xFFFF, 0xFFFF) == 1 && HelperCores(0xF0, 0xF0) == 0x10);   // none: one of the game's own
    // city.exe prints the number already processed before each map. The UI names the current one.
    wchar_t status[96];
    ProgressLine("@ 0 of 34 edge", generation);
    CHECK(wcsstr(ub::Shared().cityProgress.load().Text(status), L"map 1 of 34"));
    ProgressLine("@ 33 of 34 tt_edge", generation);
    ProgressLine("@ 34 of 34 done, 0 failed", generation);
    CHECK(wcsstr(ub::Shared().cityProgress.load().Text(status), L"map 34 of 34"));
    CHECK(wcsstr(Progress{Result(0)}.Text(status), L"ready"));
    CHECK(wcsstr(Progress{Result(2)}.Text(status), L"2 GiB"));
    CHECK(wcsstr(Progress{Result(3)}.Text(status), L"failed"));
    CHECK(wcsstr(Progress{Result(4)}.Text(status), L"Another copy"));
    CHECK(wcsstr(Progress{Progress::Missing}.Text(status), L"missing"));
    ub::Shared().cityProgress = Progress{ Progress::Ready }; // no external tool during this synthetic test
    DWORD old; CHECK(VirtualProtect(g_room, sizeof g_room, PAGE_EXECUTE_READWRITE, &old));
    game::Jump(0x103F540, (void*)StockLights);
    char temp[MAX_PATH]; GetTempPathA(sizeof temp, temp); ub::where = std::string(temp) + "ub_city_test" + std::to_string(GetCurrentProcessId()); CreateDirectoryA(ub::where.c_str(), nullptr);
    Make(); Write("town"); Write("short", file.size() - 1);
    // Publishing a replacement with the same timestamp must not let a late checksum failure erase it.
    {
        namespace fs = std::filesystem;
        auto path = fs::path(ub::where) / "race.pack", good = fs::path(ub::where) / "good.pack";
        file[size_t(Textures()[0].at)] ^= 1; Write("race"); file[size_t(Textures()[0].at)] ^= 1; Write("good");
        fs::last_write_time(good, fs::last_write_time(path));
        File oldFile;
        wcscpy_s(oldFile.path, path.c_str());
        CHECK(!oldFile.Open());
        CHECK(::city::replace(good, path));
        CHECK(oldFile.Replaced());
        Slot& s = oldFile.slots[0];
        s.at = oldFile.t.textures[0].at; s.bytes = oldFile.t.textures[0].bytes;
        s.texture = true; s.count = 1;
        CHECK(oldFile.Fetch(s));
        oldFile.Close();
        CHECK(fs::exists(path) && fs::file_size(path) == file.size());
        CHECK(!NeedsRebuild(path.c_str()));
        fs::remove(path);
        // Another reader denies deletion. Preserve the file but mark only this identity for preparation.
        file[size_t(Textures()[0].at)] ^= 1; Write("race"); file[size_t(Textures()[0].at)] ^= 1;
        CHECK(!oldFile.Open());
        auto reader = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(reader != INVALID_HANDLE_VALUE && oldFile.Fetch(s));
        CloseHandle(reader);
        oldFile.Close();
        CHECK(fs::exists(path) && NeedsRebuild(path.c_str()));
        // A second damaged generation arrives before preparation processes
        // the marker left by the first one.
        file[size_t(Textures()[0].at)] ^= 1; Write("good"); file[size_t(Textures()[0].at)] ^= 1;
        CHECK(::city::replace(good, path));
        CHECK(!oldFile.Open());
        reader = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(reader != INVALID_HANDLE_VALUE && oldFile.Fetch(s));
        CloseHandle(reader);
        oldFile.Close();
        CHECK(NeedsRebuild(path.c_str()));
        Write("good");
        CHECK(::city::replace(good, path) && !NeedsRebuild(path.c_str()));
        CHECK(!fs::exists(path.wstring() + L".retry"));
        auto marker = fs::path(path.wstring() + L".retry");
        const char foreign[] = "unrelated";
        HANDLE other = CreateFileW(marker.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
        DWORD written;
        CHECK(other != INVALID_HANDLE_VALUE && WriteFile(other, foreign, sizeof foreign, &written, nullptr));
        CloseHandle(other);
        CHECK(!oldFile.Open());
        CHECK(!MarkDamaged(path.c_str(),oldFile.handle) && !NeedsRebuild(path.c_str()));
        oldFile.Close();
        CHECK(fs::file_size(marker) == sizeof foreign);
        fs::remove(marker);
        fs::remove(path);
    }
    // a map whose last part is damaged somewhere, one with a wrong number the tool itself has written, one whose tables are damaged
    { const auto good = file; auto& far_ = Parts()[2];
      file[size_t(far_.at[UbCityTriangles]) + 1200000] ^= 4; Write("bent"); file = good;
      *(uint32_t*)&file[size_t(far_.at[UbCitySolidIndices]) + 4000] = far_.counts[UbCitySolidVertices]; Seal(file); Write("wrong"); file = good;
      file[333] ^= 4; Write("torn"); file = good; }
    auto handles = [] { DWORD n = 0; GetProcessHandleCount(GetCurrentProcess(), &n); return n; };

    Global<void*>(0x1FF8AF0) = rhi; At<void*>(rhi, 0x10) = &deviceObject;
    Global<UINT>(0x1FFCC1C) = 2560; Global<UINT>(0x1FFCC20) = 1440;
    Global<char**>(0x204E7D8) = nameTable; Global<int>(0x204E7DC) = 12;
    Name(1, L"Town_p"); Name(2, L"Town_A"); Name(3, L"Town_B"); Name(4, L"Town_Sounds"); Name(5, L"Empty_p"); Name(6, L"Short_p"); Name(7, L"Bent_p"); Name(8, L"Wrong_p"); Name(9, L"Torn_p");
    Global<void*>(0x1FFBCA4) = world; At<void*>(world, 0x40) = &scenes[0]; At<void*>(world, 0x50) = level; At<void*>(world, 0x28) = package; At<int>(package, 0x2C) = 1;
    At<void*>(level, 0x3C) = actors; At<int>(level, 0x40) = 1;
    for (int i = 0; i < 3; ++i) { list[i] = stream[i]; At<int>(stream[i], 0x3C) = i + 2; }
    At<void*>(info, 0xBEC) = list; At<int>(info, 0xBF0) = 3;
    At<void*>(renderer, 0) = &scenes[0]; At<unsigned>(renderer, 0x18) = 0x1100; At<void*>(renderer, 0x44) = view; At<int>(renderer, 0x48) = 1;
    At<int>(view, 0x3C) = 2560; At<int>(view, 0x40) = 1440;
    // looking along +y, 90 degrees across: right is -x
    float* v = &At<float>(view, 0x50); float* p = &At<float>(view, 0x90);
    v[0] = -1; v[6] = 1; v[9] = 1; v[15] = 1; p[0] = 1; p[5] = 16 / 9.f; p[10] = 1; p[11] = 1; p[14] = -10;
    At<float>(view, 0x1D0) = 11; At<float>(view, 0x1D4) = 22; At<float>(view, 0x1D8) = 33;
    installed = true; ub::beforeCaptures = MainView; Ready(); CHECK(wantedOn);   // Early() patches the game, which is not here

    // no thread for the reader: said once, and the next map gets one
    Flags(0, 1); Flags(2, 1);
    noThread = true; for (int i = 0; i < 9; ++i) CHECK(!Picture()); noThread = false; CHECK(ub::Told("for town, its file finds no memory") == 1 && !g.file);
    Global<void*>(0x1FFBCA4) = nullptr; CHECK(!Picture()); Global<void*>(0x1FFBCA4) = world;
    // comes with what is visible, whole, and is not shown before everything is there
    CHECK(Until(true) > 0 && fake.Finished() == 2 && ub::cityReady); Whole("town_p"); Whole("town_a");
    CHECK(fake.textures.size() == kTextures);
    for (uint32_t i = 0; i < kTextures; ++i) { auto& t = fake.textures[{ Textures()[i].kind, Textures()[i].layer, 0 }]; CHECK(t.size() == Textures()[i].bytes && !memcmp(t.data(), file.data() + Textures()[i].at, t.size())); }
    CHECK(fake.view.raysWidth == 1280 && fake.view.raysHeight == 720 && fake.view.eye[1] == 22 && fake.view.right[0] == -1 && fake.view.forward[1] == 1 && fabsf(fake.view.up[2] - 9 / 16.f) < 1e-6f);
    CHECK(ub::city::place.right == 2560 && ub::city::place.bottom == 1440);
    // one more part, while the others stay on the screen
    Flags(1, 0x100); for (int i = 0; i < 3000 && fake.Finished() < 3; ++i) { CHECK(Picture()); Sleep(1); } Whole("town_b");
    // away, and back within two seconds: nothing happens. Away for good: it goes
    Flags(1, 0); for (int i = 0; i < 100; ++i) CHECK(Picture(.01)); Flags(1, 1); CHECK(Picture()); CHECK(!fake.removed);
    Flags(1, 0); for (int i = 0; i < 300; ++i) CHECK(Picture(.01)); CHECK(fake.removed == 1 && fake.Finished() == 2);
    // A part whose level the game has already (it can be on the screen) and the city not yet: the city's glass behind it would show through its
    // doors and metal like a portal (escape, Plaza). No picture until the part is in the city and in the renderer's tree, and that is said once.
    { At<void*>(stream[1], 0x44) = level; Flags(1, 0x101); fake.joining = 1;
      int i = 0; for (; i < 3000 && fake.Finished() < 3; ++i) { CHECK(!Picture()); Sleep(1); } CHECK(i < 3000); Whole("town_b");
      for (int k = 0; k < 9; ++k) CHECK(!Picture());                                                          // finished, the tree not yet
      CHECK(!ub::Told("no city in the glass")); fake.joining = 0; CHECK(Picture() && ub::Told("no city in the glass for") == 1 && ub::Told("waiting for part town_b") == 1);
      // a part that is only about to come does not stop the picture, nor one that is going
      Flags(1, 0); At<void*>(stream[1], 0x44) = nullptr; for (int k = 0; k < 300; ++k) CHECK(Picture(.01)); CHECK(fake.removed == 2 && fake.Finished() == 2); }
    // not in the picture of another world, not in a mirror's, not without light, not in a view without perspective
    At<void*>(renderer, 0) = &scenes[1]; CHECK(!Picture()); At<void*>(renderer, 0) = &scenes[0]; CHECK(Picture());
    ub::enlargedMirrorRenderer = renderer; CHECK(!Picture()); ub::enlargedMirrorRenderer = nullptr; CHECK(Picture());
    At<unsigned>(renderer, 0x18) = 0x100; CHECK(!Picture()); At<unsigned>(renderer, 0x18) = 0x1100; CHECK(Picture());
    p[15] = 1; CHECK(!Picture()); p[15] = 0; CHECK(Picture());
    // the same map again (restart): nothing is loaded twice
    { const uint32_t next = fake.next; At<void*>(world, 0x40) = &scenes[1]; At<void*>(renderer, 0) = &scenes[1]; CHECK(Picture()); CHECK(fake.next == next); }
    // a map without a file, one that is cut off, and back
    At<int>(package, 0x2C) = 5; CHECK(Until(false, 1) == 0); for (int i = 0; i < 50; ++i) { CHECK(!Picture()); Sleep(1); } CHECK(fake.classes.empty() && ub::Told("no prepared city for empty, its file is not there") == 1);
    At<int>(package, 0x2C) = 6; for (int i = 0; i < 50; ++i) { CHECK(!Picture()); Sleep(1); } CHECK(ub::Told("no prepared city for short, its file is cut off") == 1);
    // damage in a part that comes later: until then the city is there, then nothing of it stays, it is said once, and no file is open
    { Sleep(20); const DWORD before = handles(); const uint32_t next = fake.next;
      At<int>(package, 0x2C) = 7; CHECK(Until(true) > 0); Whole("town_a"); CHECK(handles() == before + 1);
      Flags(1, 1); CHECK(Until(false) >= 0); for (int i = 0; i < 50; ++i) { CHECK(!Picture(.1)); Sleep(1); }
      CHECK(fake.parts.empty() && fake.classes.empty() && !g.refused && !g.file && g.parts.empty() && ub::Told("for bent") == 1 && ub::Told("no prepared city for bent, its file is damaged") == 1 && handles() == before);
      CHECK(GetFileAttributesA((ub::where + "\\bent.pack").c_str()) == INVALID_FILE_ATTRIBUTES);        // the tool makes it anew
      Sleep(20); Write("bent"); prepared = true; CHECK(Until(true) > 0 && fake.Finished() == 2); DeleteFileA((ub::where + "\\bent.pack").c_str());    // and is through while the map is still the same: all of it at once
      At<int>(package, 0x2C) = 8; for (int i = 0; i < 400; ++i) { Picture(.02); Sleep(1); } CHECK(!Picture() && ub::Told("for wrong") == 1 && fake.parts.empty());
      { const std::string wrong = ub::where + "\\wrong.pack"; CHECK(GetFileAttributesA(wrong.c_str()) != INVALID_FILE_ATTRIBUTES);          // it stays: made anew it would be the same
        int i = 0; while (i < 100 && !DeleteFileA(wrong.c_str())) { ++i; Sleep(20); } CHECK(i < 100); }                                    // a scanner may hold it for a moment
      const uint32_t parts = fake.next; At<int>(package, 0x2C) = 9; for (int i = 0; i < 50; ++i) { CHECK(!Picture()); Sleep(1); } CHECK(ub::Told("for torn") == 1 && fake.next == parts && parts > next && handles() == before);
      DeleteFileA((ub::where + "\\torn.pack").c_str()); Flags(1, 0); }
    At<int>(package, 0x2C) = 1; CHECK(Until(true) > 0); Whole("town_p");
    // the tool is through: a file that is another one now is read again, also one that is in use, and one that has come is found
    { const std::string town = ub::where + "\\town.pack", other = ub::where + "\\old.pack", empty = ub::where + "\\empty.pack";
      uint32_t c = fake.cleared; prepared = true; CHECK(Picture() && !prepared && fake.cleared == c);
      Sleep(20); CHECK(MoveFileA(town.c_str(), other.c_str()) && CopyFileA(other.c_str(), town.c_str(), TRUE)); { HANDLE h = CreateFileA(town.c_str(), FILE_WRITE_ATTRIBUTES, 7, nullptr, OPEN_EXISTING, 0, nullptr); FILETIME t; GetSystemTimeAsFileTime(&t); CHECK(SetFileTime(h, nullptr, nullptr, &t)); CloseHandle(h); }
      CHECK(Picture()); prepared = true; CHECK(!Picture() && fake.cleared == c + 1); CHECK(Until(true) > 0 && fake.Finished() == 2 && ub::cityReady); Whole("town_p"); Whole("town_a"); CHECK(DeleteFileA(other.c_str()));
      At<int>(package, 0x2C) = 5; CHECK(Until(false, 1) == 0); for (int i = 0; i < 50; ++i) { CHECK(!Picture()); Sleep(1); } CHECK(CopyFileA(town.c_str(), empty.c_str(), TRUE)); for (int i = 0; i < 50; ++i) { CHECK(!Picture()); Sleep(1); }
      prepared = true; CHECK(Until(true) > 0); Whole("town_a"); At<int>(package, 0x2C) = 1; CHECK(Until(true) > 0); Sleep(20); CHECK(DeleteFileA(empty.c_str())); }
    // the map changes while pieces are on their way
    for (int k = 0; k < 40; ++k) { At<int>(package, 0x2C) = 5; Picture(); At<int>(package, 0x2C) = 1; for (int i = 0; i < k; ++i) Picture(); }
    CHECK(Until(true) >= 0); Whole("town_p"); Whole("town_a");
    // no world (loading): nothing is shown
    Global<void*>(0x1FFBCA4) = nullptr; CHECK(!Picture()); Global<void*>(0x1FFBCA4) = world; CHECK(Until(true) >= 0);
    // off and on
    Apply("1"); { const uint32_t c = fake.cleared; CHECK(!Picture() && !ub::cityReady && fake.cleared == c + 1 && fake.parts.empty()); const uint32_t r = fake.renders; for (int i = 0; i < 9; ++i) CHECK(!Picture()); CHECK(fake.renders == r && fake.cleared == c + 1); }
    Apply("3"); CHECK(Until(true) > 0);
    // memory runs out at any moment: nothing leaves the module, the map has no city then, and the next one has
    { int n = 0, without = 0;
      for (bool last = false; !last; ++n) {
          At<int>(package, 0x2C) = 5; for (int i = 0; i < 3; ++i) { Picture(); Sleep(1); }
          refuseIn = n; At<int>(package, 0x2C) = 1;
          int i = 0; for (; i < 3000 && !g.readyAt && (g.file || g.serial != wishSerial || i < 5); ++i) { Picture(); Sleep(1); }
          last = refuseIn >= 0; refuseIn = -1; without += !g.file;
          CHECK(i < 3000 && (g.readyAt || (fake.parts.empty() && fake.classes.empty() && g.parts.empty())));
      }
      printf("%d requests for memory refused one by one, %d times without a city\n", n - 1, without); CHECK(n > 20 && without > 5 && without < n);
      At<int>(package, 0x2C) = 5; Picture(); At<int>(package, 0x2C) = 1; CHECK(Until(true) > 0); Whole("town_p"); Whole("town_a"); }
    // it runs out in the renderer while a picture is drawn: the same
    { const int told = ub::Told("for town, its file finds no memory"); fake.noMemory = true; for (int i = 0; i < 9; ++i) CHECK(!Picture()); fake.noMemory = false;
      CHECK(ub::Told("for town, its file finds no memory") == told + 1 && !g.file && !g.refused && fake.parts.empty() && fake.classes.empty()); At<int>(package, 0x2C) = 5; Picture(); At<int>(package, 0x2C) = 1; CHECK(Until(true) > 0); }
    // a read that fails: the disk is damaged there and the file goes, or the PC is only short of something and it stays
    for (int e : { 1450, 605 }) {                                             // 1450: no system resources, 605: a file that Windows keeps packed cannot be unpacked
        At<int>(package, 0x2C) = 5; for (int i = 0; i < 5; ++i) { Picture(); Sleep(1); } readError = e; At<int>(package, 0x2C) = 1; for (int i = 0; i < 3000 && (i < 5 || g.file); ++i) { CHECK(!Picture()); Sleep(1); } readError = 0; CHECK(!g.file && fake.parts.empty());
        const bool there = GetFileAttributesA((ub::where + "\\town.pack").c_str()) != INVALID_FILE_ATTRIBUTES; CHECK(there == (e != 605)); if (!there) { Sleep(20); Write("town"); } }
    At<int>(package, 0x2C) = 5; Picture(); At<int>(package, 0x2C) = 1; CHECK(Until(true) > 0); Whole("town_a");
    // Give the background reader time to deliver a texture. Always draw
    // the first picture, even if the previous map was also refused.
    const auto waitForRefusal = [] {
        for (int i = 0; i < 3000; ++i) {
            CHECK(!Picture());
            if (g.refused) return;
            Sleep(1);
        }
        CHECK(g.refused);
    };
    // the renderer says no: off, the glass stays as with 2
    At<int>(package, 0x2C) = 5; Picture(); At<int>(package, 0x2C) = 1; fake.textureAnswer = E_FAIL; waitForRefusal(); CHECK(g.refused && !ub::cityReady && fake.parts.empty() && ub::Shared().cityProgress.load().phase == Progress::Refused);
    // Stream changes, a transient empty world and a restart of the same map must not keep asking.
    const auto refusals = [] { return ub::Told("a texture was refused"); };
    CHECK(refusals() == 1);
    for (unsigned i = 0; i < 30; ++i) { Flags(0, i % 2); CHECK(!Picture()); Sleep(1); }
    Global<void*>(0x1FFBCA4) = nullptr; CHECK(!Picture()); Global<void*>(0x1FFBCA4) = world;
    CHECK(!Picture() && g.refused && refusals() == 1);
    Write("other"); Name(10, L"Other_p"); At<int>(package, 0x2C) = 10;
    waitForRefusal();
    CHECK(g.refused && refusals() == 2);
    fake.textureAnswer = D3D_OK; At<int>(package, 0x2C) = 1;
    CHECK(Until(true) > 0 && !g.refused && refusals() == 2); Whole("town_p");
    CHECK(DeleteFileA((ub::where + "\\other.pack").c_str()));
    fake.textureAnswer = E_FAIL; At<int>(package, 0x2C) = 5; Picture(); At<int>(package, 0x2C) = 1;
    waitForRefusal();
    CHECK(g.refused && refusals() == 3);
    // off and on again asks once more
    fake.textureAnswer = D3D_OK; Apply("1"); CHECK(!Picture() && !g.refused); Apply("3"); CHECK(Until(true) > 0); Whole("town_p");
    // another renderer
    g.refused = false; g.device = nullptr; fake.version = 0;
    const auto beforeRefusal = generation.load();
    for (int i = 0; i < 9; ++i) CHECK(!Picture());
    CHECK(g.refused && !preparing && !ub::cityReady && generation == beforeRefusal + 1 && ub::Shared().cityProgress.load().phase == Progress::Refused);
    fake.version = UbCityVersion;
    Apply("3"); CHECK(Until(true) > 0 && !g.refused); Whole("town_p");
    Apply("1"); CHECK(!Picture());
    DeleteFileA((ub::where + "\\town.pack").c_str()); DeleteFileA((ub::where + "\\short.pack").c_str()); RemoveDirectoryA(ub::where.c_str());
    printf("ok, %u textures and parts handed over\n", fake.next - 1);
}
