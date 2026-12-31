// The game's side of city.exe: how it is started, watched, stopped and reported. A copy of this program stands in for it, beside another copy that is the
// game, below a folder with letters of several code pages.
// link: shell32.lib
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static bool noThread;                                                       // the next CreateThread fails
static bool heldPipe, lostPipe, refuseCancel;
static BOOL WINAPI Peek(HANDLE pipe, LPVOID buf, DWORD size, LPDWORD read, LPDWORD available, LPDWORD left) {
    if (lostPipe) return FALSE;
    if (PeekNamedPipe(pipe, buf, size, read, available, left)) return TRUE;
    if (!heldPipe) return FALSE;
    *available = 0;
    return TRUE;
}
static HANDLE WINAPI Start(LPSECURITY_ATTRIBUTES a, SIZE_T s, LPTHREAD_START_ROUTINE f, LPVOID p, DWORD c, LPDWORD id) { return noThread ? noThread = false, nullptr : CreateThread(a, s, f, p, c, id); }
#define CreateThread Start
#define PeekNamedPipe Peek
#define TerminateJobObject(...) (!refuseCancel && TerminateJobObject(__VA_ARGS__))
#include "city_test.h"
#undef TerminateJobObject
#undef PeekNamedPipe
#undef CreateThread
#include <filesystem>
#include <fstream>
#include <process.h>
namespace fs = std::filesystem;

namespace {
std::string Utf8(const fs::path& p) { return (const char*)p.u8string().c_str(); }

// ---- as city.exe. [UNBOUND_FAKE] is its exit code, or "wait" to go on until it is ended
int Tool(int argc, wchar_t** argv) {
    if (argc < 5 || wcscmp(argv[3], L"all")) return printf("usage\n"), 1;
    const fs::path out = argv[2];
    std::ofstream args(out / "args.txt", std::ios::binary);
    args << Utf8(argv[1]) << "|" << Utf8(fs::current_path()) << "|" << Utf8(argv[4]) << "|" << (argc > 5 ? "current" : "");
    args.close();
    const std::string fake = getenv("UNBOUND_FAKE");
    for (int i = 0; i < 34; ++i) printf("@ %d of 34 map%d\n", i, i);
    fflush(stdout);
    if (fake == "wait") {
        HANDLE alive = CreateFileW((out / "alive").c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        CHECK(alive != INVALID_HANDLE_VALUE);
        Sleep(60000);
    }
    if (fake == "much") for (int i = 0; i < 2000; ++i) printf("a line that nobody reads, %d of many, and it is not a short one\n", i);
    const int code = atoi(fake.c_str());
    if (code) printf("the reason is %d", code), printf(".\n");
    printf("@ 34 of 34 done, 0 failed\n");
    return code;
}

// ---- as the game
fs::path bin;                                                               // of this program
void Fake(const char* what) { _putenv_s("UNBOUND_FAKE", what); }
bool Until(auto what) { for (int i = 0; i < 10000; ++i) { if (what()) return true; Sleep(1); } return false; }
bool Done() { return Until([] { TaskLock lock; return !workerRunning; }); }
void Enter(const char* map) { Name n{}; strcpy_s(n.s, map); Prepare(n); }
Progress::Phase Go(const char* map) { Enter(map); CHECK(Done()); return ub::Shared().cityProgress.load().phase; }
std::string Args() {
    std::string s;
    std::getline(std::ifstream(fs::path(folder) / "args.txt", std::ios::binary), s);
    fs::remove(fs::path(folder) / "args.txt");
    return s;
}
// CityFolder with this text leads there
void Leads(const std::string& text, const fs::path& to) {
    ub::where = text;
    folder[0] = 0;
    Cancel(Progress::Idle);
    Ready();
    CHECK(folder == to.wstring() && !ub::Shared().citySaved);                                // 3 is not in unbound.ini, so the start alone prepares nothing
    ub::Shared().citySaved = true;
    CHECK(Go("edge") == Progress::Ready);
    const std::string got = Args(), want = Utf8(bin.parent_path() / "TdGame" / "CookedPC") + "|" + Utf8(to) + "|edge_p|";
    if (got != want) printf("%s: started with\n%s, not with\n%s\n", text.c_str(), got.c_str(), want.c_str()), exit(1);
}
// Add the same RCDATA record as the helper to the throwaway test copy.
void Stamp(const fs::path& path, ToolVersion v) {
    HANDLE edit = BeginUpdateResourceW(path.c_str(),FALSE);
    CHECK(edit && UpdateResourceW(edit,MAKEINTRESOURCEW(10),MAKEINTRESOURCEW(UB_CITY_RESOURCE),0,&v,sizeof v));
    CHECK(EndUpdateResourceW(edit,FALSE));
}

int Game(bool dies) {
    bin = fs::path(_wpgmptr).parent_path();
    ub::self = GetModuleHandleW(nullptr);
    installed = true;
    const fs::path maps = bin / L"maps \x416\xFC";
    if (dies) {                                                             // without a word, while city.exe is at work
        ub::where = Utf8(maps);
        Ready();
        ub::Shared().citySaved = true;
        Enter("edge");
        CHECK(Until([&] { return fs::exists(maps / "alive"); }));
        TerminateProcess(GetCurrentProcess(), 9);
    }
    Fake("0");
    heldPipe = true; // no EOF after the helper exits
    Leads(Utf8(maps), maps);
    heldPipe = false;
    CHECK(!prepared);                                                       // every map was up to date: no reason to look at the file in use
    const auto deep = maps / std::wstring(85,L'a') / std::wstring(85,L'b') / std::wstring(85,L'c');
    ub::where = Utf8(deep);
    folder[0] = 0; Ready();
    CHECK(folder[0] && wcsstr(folder, deep.c_str()));
    Leads(Utf8(maps) + "\\", maps);
    Leads(Utf8(maps) + "/deep//er\\\\", maps / "deep" / "er");
    fs::current_path(fs::temp_directory_path());
    Leads("own maps", bin / "own maps");                                    // beside the DLL, wherever the game was started
    if (wchar_t w[2]{}; GetACP() != CP_UTF8 && MultiByteToWideChar(CP_ACP, MB_ERR_INVALID_CHARS, "\xFC", 1, w, 2) == 1) {
        SetCurrentDirectoryW(bin.c_str());
        Leads("f\xFCr", bin / (std::wstring(L"f") + w[0] + L"r"));
    }
    for (const std::string& bad : { std::string("C:\\"), std::string("C:"), std::string("C:maps"), "C:\\" + std::string(400, 'x') }) {
        const int before = ub::Told("is not possible");
        ub::where = bad;
        folder[0] = 0;
        Cancel(Progress::Idle);
        Ready();
        CHECK(!folder[0] && ub::Told("is not possible") == before + 1 && Go("edge") == Progress::Failed);
    }
    Leads(Utf8(maps), maps);

    // what it says and how it ends
    const std::pair<const char*, Progress::Phase> ways[] = { { "1", Progress::Failed }, { "2", Progress::Disk }, { "3", Progress::Failed }, { "4", Progress::Busy }, { "much", Progress::Ready } };
    for (auto [code, phase] : ways) {
        Cancel(Progress::Idle);
        Fake(code);
        CHECK(Go("edge") == phase && !Args().empty() && prepared.exchange(false));
        if (*code != 'm') CHECK(ub::Told((std::string("city.exe returned ") + code + ": the reason is " + code).c_str()) == 1 && ub::Told("prepare.log"));
        // nothing new on the same map; after a full disk or another copy the next map asks again
        Fake("0");
        CHECK(Go("edge") == phase && Args().empty());
        const bool again = phase == Progress::Disk || phase == Progress::Busy;
        CHECK(Go("boat") == (again ? Progress::Ready : phase) && Args().empty() != again);
    }
    Cancel(Progress::Idle);
    noThread = true;
    CHECK(Go("edge") == Progress::Failed && Args().empty());

    // a preview prepares this map only, saving it all
    ub::Shared().citySaved = false;
    Apply("3");
    CHECK(Go("edge") == Progress::Current && Args().ends_with("|edge_p|current"));
    ub::Shared().citySaved = true;
    Apply("3");
    CHECK(Go("edge") == Progress::Ready && Args().ends_with("|edge_p|"));

    // switched off while it works: it ends at once, and starts again when it is switched on
    Cancel(Progress::Idle);
    Fake("wait");
    lostPipe = true; // the child is still running when its pipe disappears
    Apply("3");
    CHECK(Go("edge") == Progress::Failed && ub::Told("no exit code"));
    lostPipe = false;
    CHECK(Until([&] { return !fs::exists(maps / "alive"); }));
    Cancel(Progress::Idle);
    for (int i = 0; i < 3; ++i) {
        Apply("3");
        Enter("edge");
        CHECK(Until([&] { return fs::exists(maps / "alive") && ub::Shared().cityProgress.load().current == 34; }));
        refuseCancel = i == 2;
        Apply(i ? "2" : "1");
        CHECK(!wantedOn && Done() && Until([&] { return !fs::exists(maps / "alive"); }) && ub::Shared().cityProgress.load().phase == Progress::Idle);
    }
    CHECK(ub::Told("cannot terminate city.exe job") == 1 && !ub::Told("could not confirm"));
    // A mismatched helper cannot start or signal a map replacement.
    Fake("0");
    Args(); // discard the arguments of the last cancelled job
    prepared = false;
    ToolVersion v;
    --v.revision;
    Stamp(bin / "city.exe",v);
    CHECK(!MatchesTool((bin / "city.exe").c_str()));
    Apply("3");
    CHECK(Go("edge") == Progress::Failed && Args().empty() && !prepared);
    Cancel(Progress::Idle);
    CHECK(Go("edge") == Progress::Failed && Args().empty() && !prepared);
    CHECK(ub::Told("city.exe does not match this DLL") == 1);
    v = {};
    ++v.pack;
    Stamp(bin / "city.exe",v);
    CHECK(!MatchesTool((bin / "city.exe").c_str()));
    Cancel(Progress::Idle);
    fs::remove(bin / "city.exe");
    Apply("3");
    CHECK(Go("edge") == Progress::Missing);
    return 0;
}
int Run(const fs::path& exe, const wchar_t* arg) { return int(_wspawnl(_P_WAIT, exe.c_str(), L"game", arg, nullptr)); }
}

int wmain(int argc, wchar_t** argv) {
    const fs::path self = _wpgmptr;
    if (self.filename() == "city.exe") return Tool(argc, argv);
    if (argc > 1) return Game(*argv[1] == L'e');
    const fs::path dir = fs::temp_directory_path() / ("ub_city_process" + std::to_string(GetCurrentProcessId())), there = dir / L"Jeu d'\xE9t\xE9 \x416 & 100% (x)" / "Binaries";
    fs::create_directories(there);
    fs::copy_file(self, there / "game.exe");
    fs::copy_file(self, there / "city.exe");
    CHECK(!MatchesTool((there / "city.exe").c_str()));
    Stamp(there / "city.exe",{});
    CHECK(MatchesTool((there / "city.exe").c_str()));
    if (auto build = _wgetenv(L"UNBOUND_BUILD")) {
        auto real = fs::absolute(fs::path(build) / "city.exe");
        CHECK(MatchesTool(real.c_str()));
    }
    Fake("wait");
    CHECK(Run(there / "game.exe", L"ends") == 9);
    CHECK(Until([&] { return !fs::exists(there / L"maps \x416\xFC" / "alive"); }));      // city.exe has ended with it
    const int result = Run(there / "game.exe", L"tests");
    std::error_code busy;
    for (int i = 0; i < 50 && (fs::remove_all(dir, busy), fs::exists(dir)); ++i) Sleep(100);
    if (!result) puts("city.exe is started, watched and stopped as it should");
    return result;
}
