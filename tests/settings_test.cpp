// link: /BASE:0x10000 /FIXED /SECTION:.game,RW
// Drive the real loader with a synthetic module name and a private INI. No game or hooks.
#include "../src/core/core.h"
#include <filesystem>
#include <fstream>
#include <string>
#include <cstdio>
namespace fs = std::filesystem;
// Count real file reads and inject one busy open or a torn in-place write.
// The loader log and test fixture writer do not use these wrappers.
static int busy, opens, reads, shortWrites;
static DWORD busyError = ERROR_SHARING_VIOLATION;
// Check the deadline independently of scheduling load, including a coarse
// Windows timer. All other cases use the real clock and real sleeps.
static double timerTick, elapsed;
static double NowForTest() { return timerTick ? elapsed : ub::Now(); }
static void SleepForTest(DWORD ms) {
    if (timerTick) elapsed += timerTick;
    else Sleep(ms);
}
static fs::path concurrentIni;
static int conflicts, tempWrites;
static HANDLE editing = INVALID_HANDLE_VALUE;
static HANDLE WINAPI OpenFileForTest(LPCWSTR p, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa,
                                     DWORD mode, DWORD flags, HANDLE parent) {
    if (mode == OPEN_EXISTING && access == GENERIC_READ) {
        ++opens;
        if (busy) { --busy; SetLastError(busyError); return INVALID_HANDLE_VALUE; }
    }
    HANDLE f = CreateFileW(p, access, share, sa, mode, flags, parent);
    editing = mode == OPEN_EXISTING && (access & GENERIC_WRITE) ? f : INVALID_HANDLE_VALUE;
    return f;
}
static BOOL WINAPI ReadForTest(HANDLE f, void* data, DWORD size, DWORD* n, OVERLAPPED* at) {
    ++reads;
    return ReadFile(f, data, size, n, at);
}
static BOOL WINAPI WriteForTest(HANDLE f, const void* data, DWORD size, DWORD* n, OVERLAPPED* at) {
    if (f != editing && !concurrentIni.empty()) {
        ++tempWrites;
        if (tempWrites <= conflicts) {
            // Same size as the previous version. Compare bytes, not metadata.
            std::ofstream(concurrentIni, std::ios::binary) << "[Graphics]\r\nExtra=12\r\nOther=" << tempWrites << "\r\n";
        }
    }
    if (shortWrites && f == editing) { --shortWrites; size /= 2; }
    return WriteFile(f, data, size, n, at);
}
// Simulate an editor saving another value of the same length between
// closing our new file and the first metadata query by path.
static bool externalSave;
static BOOL WINAPI QueryForTest(LPCWSTR p, GET_FILEEX_INFO_LEVELS level, void* out) {
    if (externalSave) {
        externalSave = false;
        std::ofstream(fs::path(p),std::ios::binary) << "[Graphics]\r\nExtra=76\r\n";
        fs::last_write_time(p, fs::last_write_time(p) + std::chrono::seconds(2));
    }
    return GetFileAttributesExW(p,level,out);
}
// The test occupies the game's addresses. Only the PE headers and the
// ten bytes checked by RightExe are needed. No game code runs here.
#pragma bss_seg(".game")
static char room[0xC00000];
#pragma bss_seg()
static HMODULE Image(LPCSTR) { return reinterpret_cast<HMODULE>(0x400000); }
static std::wstring module;
static DWORD WINAPI NameW(HMODULE, wchar_t* out, DWORD n) {
    if (module.size() >= n) return n;
    return DWORD(swprintf(out, n, L"%ls", module.c_str()));
}
static DWORD WINAPI NameA(HMODULE, char* out, DWORD n) {
    if (module.size() >= n) { memset(out,'x',n-1); out[n-1]=0; return n; }
    return WideCharToMultiByte(CP_ACP,0,module.c_str(),-1,out,n,nullptr,nullptr)-1;
}
#define GetModuleFileNameA NameA
#define GetModuleFileNameW NameW
#define GetFileAttributesExW QueryForTest
#define CreateFileW OpenFileForTest
#define ReadFile ReadForTest
#define WriteFile WriteForTest
#define Now NowForTest
#define Sleep SleepForTest
#include "../src/core/settings.h"
#undef Sleep
#undef Now
#undef WriteFile
#undef ReadFile
#undef CreateFileW
#undef GetFileAttributesExW
#define GetModuleHandleA Image
#include "../src/core/core.cpp"
#undef GetModuleHandleA
#undef GetModuleFileNameA
#undef GetModuleFileNameW
namespace ub::preset {
bool Included(const char*) { return true; }
bool Holds(bool, const char*) { return true; }
const char* Target(const char*, bool) { return "1"; }
}
MH_STATUS WINAPI MH_Initialize() { return MH_ERROR_ALREADY_INITIALIZED; }
MH_STATUS WINAPI MH_CreateHook(LPVOID, LPVOID, LPVOID*) { return MH_OK; }
MH_STATUS WINAPI MH_EnableHook(LPVOID) { return MH_OK; }
const char* WINAPI MH_StatusToString(MH_STATUS) { return ""; }

static int fails, invalid;
#define CHECK(x) do { if (!(x)) { printf("FAIL %d %s\n", __LINE__, #x); ++fails; } } while (0)
static std::string Bytes(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), {}};
}
static std::string Utf8(const std::wstring& w) { return (const char*)fs::path(w).u8string().c_str(); }
static void CheckHost(const fs::path& dir) {
    fs::create_directories(dir);
    const auto base = reinterpret_cast<char*>(Image(nullptr));
    if (uintptr_t(room) >= uintptr_t(base) || uintptr_t(room + sizeof room) <= 0xB5B83A) {
        puts("The synthetic image must cover the test addresses.");
        exit(1);
    }
    auto& dos = *reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    dos.e_magic = IMAGE_DOS_SIGNATURE;
    dos.e_lfanew = 0x120;
    auto& nt = *reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos.e_lfanew);
    nt.Signature = IMAGE_NT_SIGNATURE;
    nt.FileHeader.TimeDateStamp = 0x4965FFF1;
    auto& pe = nt.OptionalHeader;
    pe.Magic = IMAGE_NT_OPTIONAL_HDR32_MAGIC;
    pe.AddressOfEntryPoint = 0x1F1F2ED;
    pe.SizeOfCode = 0x168A000;
    pe.SizeOfImage = 0x1F73000;
    memcpy(reinterpret_cast<void*>(0xB5B830), "\x83\xEC\x48\x53\x55\x56\x57\x8B\xF9\xE8", 10);
    CHECK(ub::RightExe());
    nt.FileHeader.Characteristics ^= IMAGE_FILE_LARGE_ADDRESS_AWARE;
    pe.CheckSum ^= 1;
    CHECK(ub::RightExe());
    for (auto field : {&nt.FileHeader.TimeDateStamp, &pe.AddressOfEntryPoint, &pe.SizeOfCode, &pe.SizeOfImage}) {
        ++*field;
        CHECK(!ub::RightExe());
        --*field;
    }
    // A wrong build bearing the game's name gets a diagnostic, without reading its INI.
    *reinterpret_cast<BYTE*>(0xB5B830) ^= 1;
    CHECK(!ub::RightExe());
    opens = 0;
    module = (dir / "OtherMirrorsEdge.exe").wstring();
    ub::Start(nullptr);
    CHECK(!opens && !fs::exists(dir / "unbound.log") && !ub::Shared().threadStarted);
    module = (dir / "mIrRoRsEdGe.ExE").wstring();
    ub::Start(nullptr);
    CHECK(!opens && Bytes(dir / "unbound.log").find("not the supported MirrorsEdge.exe") != std::string::npos);
    CHECK(ub::g_log == INVALID_HANDLE_VALUE);
    *reinterpret_cast<BYTE*>(0xB5B830) ^= 1;
}
static void Editing(const fs::path& dir) {
    const auto path = dir / "unbound.ini";
    auto put = [&](const std::string& bytes) { std::ofstream(path, std::ios::binary) << bytes; };
    auto read = [] { return ub::CfgInt("Graphics","Extra",-1); };
    const std::string ini = "[Graphics]\r\nExtra=12\r\n";
    put(ini);
    busy = 1; opens = 0;
    ub::settings.Open();
    CHECK(opens == 2 && read() == 12);
    busyError = ERROR_LOCK_VIOLATION;
    busy = 1; opens = 0;
    ub::settings.Open();
    CHECK(opens == 2 && read() == 12);
    busyError = ERROR_RETRY;
    busy = 1; opens = 0;
    ub::settings.Open();
    CHECK(opens == 1);
    busyError = ERROR_SHARING_VIOLATION;
    for (double tick : {.001, .015625}) {
        timerTick = tick;
        elapsed = 0;
        busy = 1000; opens = 0;
        ub::settings.Open();
        CHECK(opens > 1 && elapsed <= .032);
    }
    timerTick = 0;
    busy = 1000; opens = 0;
    double start = ub::Now();
    ub::settings.Open();
    const double duration = ub::Now() - start;
    printf("busy open %d attempts, %.1f ms\n", opens, duration * 1e3);
    CHECK(opens > 1 && opens < 1000 && duration < .080);
    busy = 0;
    ub::settings.Open();
    reads = 0;
    ub::ReloadSettings();
    CHECK(!reads);
    const auto stamp = fs::last_write_time(path);
    put("[Graphics]\r\nExtra=34\r\n");
    fs::last_write_time(path,stamp + std::chrono::seconds(2));
    ub::ReloadSettings();
    CHECK(read() == 34 && reads == 1);
    ub::ReloadSettings();
    CHECK(reads == 1);
    const auto when = fs::last_write_time(path);
    put("[Graphics]\r\nExtra=1234\r\n");
    fs::last_write_time(path,when);
    busy = 2; opens = 0;
    ub::ReloadSettings();
    CHECK(opens == 1 && read() == 34 && reads == 1);
    busy = 0;
    ub::ReloadSettings();
    CHECK(read() == 1234 && reads == 2);
    put("\xEF\xBB\xBF\xFF");
    ub::ReloadSettings();
    CHECK(read() == 1234);
    fs::remove(path);
    ub::ReloadSettings();
    CHECK(read() == 1234);

    // A longer value must not make a readable file unusable at next startup.
    std::string full = ini + ";";
    full.resize(4 * 1024 * 1024, 'x');
    put(full);
    CHECK(!ub::WriteSetting("Graphics","Extra","165") && GetLastError() == ERROR_FILE_TOO_LARGE);
    CHECK(Bytes(path) == full);

    concurrentIni = path;
    for (conflicts = 1; conflicts <= 3; ++conflicts) {
        put(ini + "Other=0\r\n");
        ub::settings.Open();
        tempWrites = 0;
        const bool saved = ub::WriteSetting("Graphics","Extra","34");
        const auto error = GetLastError();
        CHECK(tempWrites == (conflicts < 3 ? conflicts + 1 : 3));
        if (conflicts < 3) {
            CHECK(saved && read() == 34 && ub::CfgInt("Graphics","Other",-1) == conflicts);
            CHECK(Bytes(path) == "[Graphics]\r\nExtra=34\r\nOther=" + std::to_string(conflicts) + "\r\n");
        } else {
            CHECK(!saved && error == ERROR_RETRY && read() == 12);
            CHECK(Bytes(path) == ini + "Other=3\r\n");
        }
    }
    // A missing INI can also appear during its first save.
    fs::remove(path);
    tempWrites = 0;
    conflicts = 1;
    CHECK(ub::WriteSetting("Graphics","Extra","34"));
    CHECK(tempWrites == 2 && Bytes(path) == "[Graphics]\r\nExtra=34\r\nOther=1\r\n");
    concurrentIni.clear();
    put(ini);
    externalSave = true;
    CHECK(ub::WriteSetting("Graphics","Extra","34") && read() == 34);
    ub::ReloadSettings();
    CHECK(!externalSave && read() == 76);
    CHECK(ub::WriteSetting("Graphics","Extra","55"));
    reads = 0;
    ub::ReloadSettings();
    CHECK(read() == 55 && !reads);

    std::string original = "\xEF\xBB\xBF" + ini + "; comment\r\n";
    put(original);
    auto editor = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(editor != INVALID_HANDLE_VALUE);
    ub::settings.Open();
    CHECK(read() == 12 && ub::SettingsWritable());
    shortWrites = 1;
    CHECK(!ub::WriteSetting("Graphics","Extra",std::string(128,'3').c_str()));
    CHECK(!shortWrites && Bytes(path) == original && read() == 12);
    shortWrites = 0;
    CHECK(ub::WriteSetting("Graphics","Extra","7") && read() == 7);
    CHECK(Bytes(path) == "\xEF\xBB\xBF[Graphics]\r\nExtra=7\r\n; comment\r\n");
    CloseHandle(editor);
    const auto before = Bytes(path);
    HANDLE reader = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(reader != INVALID_HANDLE_VALUE);
    CHECK(!ub::SettingsWritable() && !ub::WriteSetting("Graphics","Extra","33"));
    CloseHandle(reader);
    CHECK(Bytes(path) == before && read() == 7);

    put("[Render]\nDxvkPath='C:\\Games\\Mirror's Edge\\d3d9.dll' ; comment\n"
        "Quoted=\"one; two\" ; note\nInner=\"one \"two\" three\"\nLong=abcdefghij\n"
        "[Menu]\nPreset=\"ultra\" ; saved\n[Graphics]\nGlassReflections='2' ; " + std::string(200,'x') +
        "\nSceneryDistance=0 ; " + std::string(600,'y') + "\n");
    ub::settings.Open();
    char value[128];
    ub::CfgStr("Render","DxvkPath","",value,sizeof value);
    CHECK(!strcmp(value,"C:\\Games\\Mirror's Edge\\d3d9.dll"));
    ub::CfgStr("Render","Inner","",value,sizeof value);
    CHECK(!strcmp(value,"one \"two\" three"));
    CHECK(!ub::ReadSetting("Render","Long","safe",value,8) && !strcmp(value,"safe"));
    ub::CfgStr("Render","Long","safe",value,8);
    CHECK(!strcmp(value,"safe"));
    ub::preset::Read(nullptr,"Render","Quoted",value);
    CHECK(!strcmp(value,"one; two"));
    ub::preset::Read(nullptr,"Graphics","GlassReflections",value);
    CHECK(!strcmp(value,"2"));
    ub::Module graphics{"GraphicsEffects"};
    ub::g_modules = &graphics;
    ub::preset::Upgrade upgrade;
    CHECK(upgrade.Plan(nullptr) && upgrade.Lookup("Graphics","GlassReflections") && upgrade.Write(nullptr));
    const auto backup = "GlassReflections='2' ; " + std::string(200,'x');
    const auto upgraded = Bytes(path);
    CHECK(upgraded.find(backup) != std::string::npos && ub::CfgInt("Graphics","GlassReflections",0) == 1);
    CHECK(upgraded.find("SceneryDistance=0, GlassReflections=") != std::string::npos);
    ub::g_modules = nullptr;
}
static void Probe(const fs::path& dir, std::string ini, const std::string& value) {
    fs::create_directories(dir);
    auto settings = dir / "unbound.ini";
    std::ofstream(settings, std::ios::binary) << ini;
    module = (dir / "dinput8.dll").wstring();
    if (module.starts_with(L"\\\\?\\")) module.erase(0,4);
    ub::Start(nullptr);
    char path[4096]{};
    ub::CfgStr("Render","DxvkPath","",path,sizeof path);
    CHECK(value == path);
    ub::paths::Path file;
    CHECK(ub::paths::Beside(file, nullptr, L"unbound\\d3d9.dll") && wcsstr(file, dir.c_str()));
    CHECK(ub::paths::Beside(file, nullptr, L"PhysXCore.dll") && wcsstr(file, dir.c_str()));
    CHECK(ub::paths::Beside(file, nullptr, L"TdGame\\CookedPC\\Characters\\", 2) && !wcsstr(file,L"..\\"));
#ifndef UB_RELEASE
    CHECK(SetEnvironmentVariableW(L"UNBOUND_Harness_TestFile", settings.c_str()));
    ub::paths::Diagnostic(file, "TestFile");
    CHECK(fs::equivalent(file, settings));
    CHECK(SetEnvironmentVariableW(L"UNBOUND_Harness_TestFile", nullptr));
#endif
    CHECK(ub::CfgFloat("Graphics","Power",1) == .35f);
    CHECK(ub::CfgFloat("Graphics","Wrong",7) == 7);
    CHECK(ub::CfgFloat("Graphics","Wrong",7) == 7);
    CHECK(ub::CfgFloat("Graphics","Nan",7) == 7);
    CHECK(ub::CfgInt("Graphics","Count",7) == 7);
    CHECK(ub::CfgInt("Graphics","Missing",8) == 8);
    const auto backup = dir/"settings.bak";
    CHECK(ub::CopySettings(backup.c_str()) && !ub::CopySettings(backup.c_str()));
    CHECK(Bytes(backup) == ini);
    fs::remove(backup);
    CHECK(ub::SettingsWritable() && ub::WriteSetting("Graphics","Power","0.75"));
    CHECK(ub::WriteSetting("Menu","Preset","ultra"));
    CHECK(ub::WriteSetting("Graphics","Extra","123"));
    CHECK(ub::WriteSetting("Graphics","GlassReflections","2"));
    ub::Module graphics{"GraphicsEffects"};
    ub::g_modules = &graphics;
    ub::preset::Upgrade upgrade;
    CHECK(upgrade.Plan(nullptr) && upgrade.Write(nullptr));
    ub::g_modules = nullptr;
    ub::settings.Open();
    CHECK(ub::CfgInt("Graphics","GlassReflections",0) == 1);
    CHECK(ub::CfgInt("Menu","PresetVersion",0) == ub::preset::version);
    CHECK(ub::ReadSetting("Menu","BeforePreset1","",path,sizeof path,true) && strstr(path,"GlassReflections=2"));
    CHECK(ub::CfgFloat("Graphics","Power",1) == .75f && ub::CfgInt("Graphics","Extra",0) == 123);
    ub::CfgStr("Render","DxvkPath","",path,sizeof path);
    CHECK(value == path);
    CHECK(SetFileAttributesW(settings.c_str(),FILE_ATTRIBUTE_READONLY));
    CHECK(!ub::SettingsWritable() && !ub::WriteSetting("Graphics","Power","0.25"));
    CHECK(SetFileAttributesW(settings.c_str(),FILE_ATTRIBUTE_NORMAL));
    CHECK(ub::CfgFloat("Graphics","Power",1) == .75f);
    static bool edit = true;
    if (edit) { edit = false; Editing(dir); }
    if (ub::g_log != INVALID_HANDLE_VALUE) CloseHandle(ub::g_log);
    ub::g_log = INVALID_HANDLE_VALUE;
    DeleteCriticalSection(&ub::g_logLock);
    const auto log = Bytes(dir/"unbound.log");
    static bool first = true;
    CHECK(log.starts_with("Unbound ") && (log.find("Wrong") != log.npos) == first && log.find("Wrong") == log.rfind("Wrong"));
    first = false;
    CHECK(log.find("Missing") == log.npos);
}
int main() {
    _set_invalid_parameter_handler([](const wchar_t*,const wchar_t*,const wchar_t*,unsigned,uintptr_t){ ++invalid; });
    auto root = fs::temp_directory_path() / (L"settings-" + std::to_wstring(GetCurrentProcessId()));
    CheckHost(root);
    const auto base = root / L"\u6f22\u0416";
    auto deep = fs::path(L"\\\\?\\" + base.wstring());
    for (int i = 0; i < 4; ++i) deep /= std::wstring(75,L'x');
    const std::wstring name = L"D:\\\u0416\\\u6f22\\d3d9.dll";
    const std::wstring a = L"[Render]\r\nDxvkPath=\"", b = L"\"\r\n[Graphics]\r\nPower=0,35 ; strength\r\nWrong=1.2x\r\nNan=NaN\r\nCount=42oops\r\n";
    const auto text = a + name + b;
    Probe(root, Utf8(text), Utf8(name));
    Probe(root / std::wstring(156,L'a'), Utf8(text), Utf8(name));
    Probe(base, "\xEF\xBB\xBF" + Utf8(text), Utf8(name));
    Probe(deep, Utf8(text), Utf8(name));
    std::string wide((char*)text.data(),text.size()*2);
    Probe(deep, "\xFF\xFE" + wide, Utf8(name));
    Probe(deep, wide, Utf8(name));
    for (size_t i=0; i<wide.size(); i+=2) std::swap(wide[i],wide[i+1]);
    Probe(deep, "\xFE\xFF" + wide, Utf8(name));
    if (GetACP() == 1252) Probe(base, Utf8(a) + "C:\\caf\xe9" + Utf8(b), "C:\\caf\xc3\xa9");
    CHECK(invalid == 0);
    fs::remove_all(fs::path(L"\\\\?\\" + root.wstring()));
    printf("%d failures, %d invalid parameters, module lengths through %u characters\n", fails, invalid, unsigned(deep.wstring().size()));
    return fails != 0;
}
