// The real city.exe in a folder with files of the player. The game folder is made up and the disk is said to be full, so it ends before it reads a map.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define CreateMutexW(a, b, name) CreateMutexW(a, b, nullptr)                // another city.exe may be at work on this PC
#define wmain Tool
#include "../tools/city/main.cpp"
#undef wmain
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static void Put(const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; }
static std::string Get(const fs::path& p) { std::ifstream f(p, std::ios::binary); return { std::istreambuf_iterator<char>(f), {} }; }

int main() {
    const fs::path dir = fs::temp_directory_path() / ("ub_city_tool" + std::to_string(GetCurrentProcessId())), deep = fs::path(L"\\\\?\\" + dir.wstring()) / std::wstring(140, L'x') / std::wstring(140, L'y'),
                   game = deep / L"\u6f22" / "CookedPC", out = deep / L"\u0416" / "maps";
    fs::create_directories(game);
    fs::create_directories(out);
    for (auto map : { "tutorial_p.me1", "edge_p.me1", "mall_p.me1" }) Put(game / map, "no real map");
    _putenv_s("UNBOUND_Harness_CityFreeMiB", "1");
    auto run = [&](const wchar_t* map) {
        std::wstring args[] = { L"city", game.wstring(), out.wstring(), L"all", map, L"current" };
        wchar_t* argv[std::size(args)];
        for (size_t i = 0; i < std::size(args); ++i) argv[i] = args[i].data();
        return Tool(int(std::size(args)), argv);
    };
    // a finished file as the tool writes it: the head and the first source
    std::string pack(sizeof(ub::city::FileHead) + sizeof(Source), 0);
    auto& h = *reinterpret_cast<ub::city::FileHead*>(pack.data());
    memcpy(h.tag, ub::city::kFileTag, 8);
    h.version = ub::city::kFileVersion;
    h.head = sizeof h, h.bytes = pack.size(), h.sources = 1;
    memcpy(&pack[sizeof h], "tool", 5);
    std::string old = pack.substr(0, 40);
    old[8] = 1;
    const std::pair<const char*, std::string> stay[] = {
        { "tutorial.pack", "my own archive" }, { "notes.txt", "mine" }, { "mall.pack.1-0.new", "mine" }, { "mall.pack.2-0.new", old }, { "boat.pack", pack } };
    for (auto& [name, data] : stay) Put(out / name, data);
    Put(out / "boat.pack.77-0.new", pack.substr(0, 40));
    Put(out / "mall.pack", old);
    CHECK(run(L"tutorial_p") == 3);                                          // not ours: said and counted as failed
    CHECK(run(L"edge_p") == 2 && run(L"mall_p") == 2);                        // not there yet, and ours from an older version: only the space is missing
    for (auto& [name, data] : stay) CHECK(Get(out / name) == data);
    CHECK(!fs::exists(out / "boat.pack.77-0.new"));                         // of a run that was ended
    fs::remove_all(fs::path(L"\\\\?\\" + dir.wstring()));
    puts("city.exe leaves files of the player alone");
}
