#include "core.h"
#include "version.h"
#include "settings.h"
#include <cerrno>
#include "order.h"
#include "services.h"
#include "step_hooks.h"
#include "logqueue.h"
#include "../ui/preset_upgrade.h"
#include "../../third_party/minhook/include/MinHook.h"
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ub {
static HMODULE g_self;
static ini::File settings;
#ifdef UB_MENU_TEST
static char g_ini[MAX_PATH]; // existing profile API tests supply a private file
#else
static constexpr const char* g_ini = nullptr;
#endif
static Module* g_candidates;  // static constructors, before we know where the INI lives
static Module* g_modules;     // only selected modules are visible through Registered
static parts::Services services;
bool Offer(const char* name, void* fn) { return services.Offer(name, fn); }
void* Want(const char* name) { return services.Want(name); }
static preset::Upgrade g_upgrade;
static std::atomic<bool> g_upgrading;
static CRITICAL_SECTION g_logLock;
static HANDLE g_log = INVALID_HANDLE_VALUE;
static uint64_t g_logSize;
static LogQueue g_logQueue;
static bool g_logQueued;                    // changes once, under the lock
static ULONGLONG g_logUrgent;               // until then every line waits for the disk

SharedState g_shared{};
HMODULE Self() { return g_self; }
bool SettingsWritable() { return settings.Writable(); }
void ReloadSettings() { settings.Reload(); }
bool ReadSetting(const char* s, const char* k, const char* def, char* out, size_t cap, bool raw) {
    return settings.Read(s, k, def, out, cap, raw);
}
bool WriteSetting(const char* s, const char* k, const char* value) { return settings.Write(s, k, value); }
bool CopySettings(const wchar_t* destination) {
    paths::Path file;
    return paths::Full(file, destination) && CopyFileW(settings.name, file, TRUE);
}

double Now() {
    static double inv = 0;
    LARGE_INTEGER q;
    if (inv == 0) { QueryPerformanceFrequency(&q); inv = 1.0 / (double)q.QuadPart; }
    QueryPerformanceCounter(&q);
    return (double)q.QuadPart * inv;
}

double DecayPerStockTick(double k, double dt) { return k <= 0 ? 0 : std::pow(k, dt / kStockDt); }

void Log(const char* fmt, ...) {
    char b[1200];
    SYSTEMTIME t; GetLocalTime(&t);
    int n = _snprintf_s(b, sizeof b, _TRUNCATE, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a; va_start(a, fmt);
    int m = _vsnprintf_s(b + n, sizeof b - n - 2, _TRUNCATE, fmt, a);
    bool error = !strncmp(b + n, "ERROR", 5);
    va_end(a);
    n = m < 0 ? (int)strlen(b) : n + m;
    b[n++] = '\r'; b[n++] = '\n';
    EnterCriticalSection(&g_logLock);
    DWORD w;
    if (g_logQueued) {
        g_logQueue.Put(b, (uint32_t)n);
        ULONGLONG now = GetTickCount64(); if (error) g_logUrgent = now + 1000;
        if (now < g_logUrgent) g_logQueue.Wait(50);
    }
    else if (g_log != INVALID_HANDLE_VALUE && WriteFile(g_log, b, (DWORD)n, &w, nullptr)) g_logSize += w;
    LeaveCriticalSection(&g_logLock);
}

// From here on a thread of its own writes the log. It is woken by every line, so a killed game loses only what it logged in its last moment.
// A line that starts with ERROR and those of the second after it are written when Log returns (it waits up to 50 ms).
// Everything before this call (the start of the game) is written at once.
static DWORD WINAPI LogWriter(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (;;) { WaitForSingleObject(g_logQueue.wake, INFINITE); g_logQueue.Drain(); }
}
static void LogInBackground() {
    if (g_logQueued || g_log == INVALID_HANDLE_VALUE) return;
    EnterCriticalSection(&g_logLock);
    g_logQueue.file = g_log; g_logQueue.start = g_logSize; g_logQueue.wake = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    HANDLE t = g_logQueue.wake ? CreateThread(nullptr, 0, LogWriter, nullptr, 0, nullptr) : nullptr;
    if (t) { CloseHandle(t); g_logQueued = true; }
    LeaveCriticalSection(&g_logLock);
}
// Runs when the process ends normally. Windows has stopped every other thread by then.
static struct LogEnd { ~LogEnd() { if (g_logQueued) { g_logQueue.Drain(); g_logQueued = false; } } } g_logEnd;

void CfgStr(const char* s, const char* k, const char* def, char* out, size_t cap) {
#ifdef UB_RELEASE
    // Diagnostics in player modules (including CounterLog) have no user settings.
    if (!_stricmp(s, "Harness")) { strncpy_s(out, cap, def, _TRUNCATE); return; }
#else
    char e[128];
    _snprintf_s(e, sizeof e, _TRUNCATE, "UNBOUND_%s_%s", s, k);
    if (!_stricmp(k, "LoadAlso") || !_stricmp(k, "DxvkPath") || !_stricmp(k, "CityFolder") || !_stricmp(k, "CounterLog") ||
        (!_stricmp(s, "Harness") && cap >= paths::capacity)) {
        paths::Path key, value;
        if (paths::Wide(key, e)) {
            DWORD size = GetEnvironmentVariableW(key, value, paths::capacity);
            if (size && size < paths::capacity && WideCharToMultiByte(CP_UTF8, 0, value, -1, out, int(cap), nullptr, nullptr)) return;
            if (size) { Log("settings: path override too long for %s", k); *out = 0; return; }
        }
    }
    DWORD n = GetEnvironmentVariableA(e, out, (DWORD)cap);
    if (n > 0 && n < cap) return;
#endif
    if (g_upgrading) if (auto value = g_upgrade.Lookup(s, k)) {
        strncpy_s(out, cap, value, _TRUNCATE);
        return;
    }
#ifdef UB_MENU_TEST
    GetPrivateProfileStringA(s, k, def, out, (DWORD)cap, g_ini);
    if (char* c = strchr(out, ';')) *c = 0;
    for (size_t i = strlen(out); i && (out[i - 1] == ' ' || out[i - 1] == '\t'); ) out[--i] = 0;
#else
    ReadSetting(s, k, def, out, cap);
#endif
}
static void InvalidNumber(const char* s, const char* k) {
    static std::atomic<unsigned> warned[128]{};
    unsigned h = 5381;
    for (auto p = s; *p; ++p) h = h * 33 + *p;
    for (auto p = k; *p; ++p) h = h * 33 + *p;
    for (auto& slot : warned) {
        unsigned empty = 0;
        if (slot.compare_exchange_strong(empty, h)) {
            Log("settings: %s.%s is not a number, using default", s, k);
            return;
        }
        if (empty == h) return;
    }
}
float CfgFloat(const char* s, const char* k, float def) {
    char b[128]; CfgStr(s, k, "\x01", b, sizeof b);
    if (b[0] == 1 && !b[1]) return def;
    if (char* comma = strchr(b, ',')) *comma = '.';
    errno = 0;
    char* e; const float v = strtof(b, &e);
    if (e != b && !*e && errno != ERANGE && std::isfinite(v)) return v;
    InvalidNumber(s, k);
    return def;
}
int CfgInt(const char* s, const char* k, int def) {
    char b[128]; CfgStr(s, k, "\x01", b, sizeof b);
    if (b[0] == 1 && !b[1]) return def;
    errno = 0;
    char* e; long v = strtol(b, &e, 0);
    if (e != b && !*e && errno != ERANGE) return (int)v;
    InvalidNumber(s, k);
    return def;
}
bool CfgBool(const char* s, const char* k, bool def) { return CfgInt(s, k, def ? 1 : 0) != 0; }

bool Same(uintptr_t at, const void* expect, size_t n, const char* what) {
    if (!expect || !n) return true;
    if (memcmp((void*)at, expect, n) == 0) return true;
    const uint8_t* p = (const uint8_t*)at;
    Log("SKIP %s: unexpected bytes at %08X (%02X %02X %02X %02X %02X)", what, (unsigned)at, p[0], p[1], p[2], p[3], p[4]);
    return false;
}

bool HookFn(uintptr_t target, void* detour, void** original, const char* expect, size_t n, const char* what) {
    if (!Same(target, expect, n, what)) return false;
    MH_STATUS s = MH_CreateHook((void*)target, detour, original);
    if (s == MH_OK) s = MH_EnableHook((void*)target);
    if (s != MH_OK) { Log("SKIP %s: hook failed, %s", what, MH_StatusToString(s)); return false; }
    if (steps::Recording()) steps::Remember(target, expect, n >= 5 ? 5 : 0, true);
    return true;
}

static bool Write(uintptr_t at, const void* bytes, size_t n) {
    DWORD old;
    if (!VirtualProtect((void*)at, n, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy((void*)at, bytes, n);
    VirtualProtect((void*)at, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void*)at, n);
    return true;
}
bool PatchBytes(uintptr_t at, const void* bytes, const void* expect, size_t n, const char* what) {
    if (!Same(at, expect, n, what) || !Write(at, bytes, n)) return false;
    if (steps::Recording()) steps::Remember(at, expect, n, false);
    return true;
}
bool PatchCall(uintptr_t site, uintptr_t expectTarget, void* detour, const char* what) {
    uint8_t op = *(uint8_t*)site;
    uintptr_t now = site + 5 + *(int32_t*)(site + 1);
    if ((op != 0xE8 && op != 0xE9) || (expectTarget && now != expectTarget)) {
        Log("SKIP %s: call site %08X has opcode %02X target %08X", what, (unsigned)site, op, (unsigned)now);
        return false;
    }
    int32_t rel = (int32_t)((uintptr_t)detour - (site + 5));
    uint8_t old[5];
    memcpy(old, (void*)site, sizeof old);
    if (!Write(site + 1, &rel, 4)) return false;
    if (steps::Recording()) steps::Remember(site, old, sizeof old, false);
    return true;
}
bool HookSlot(uintptr_t vt, unsigned off, uintptr_t expect, void* detour, void** original, const char* what) {
    uintptr_t* p = (uintptr_t*)(vt + off);
    if (expect && *p != expect) { Log("SKIP %s: slot %08X holds %08X", what, (unsigned)(vt + off), (unsigned)*p); return false; }
    if (original) *original = (void*)*p;
    return Write((uintptr_t)p, &detour, 4);
}
bool HookImport(const char* dll, const char* func, void* detour, void** original, HMODULE of) {
    char* base = (char*)(of ? of : GetModuleHandleA(nullptr));
    auto nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    auto d = (IMAGE_IMPORT_DESCRIPTOR*)(base + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    for (; d->Name; ++d) {
        if (_stricmp(base + d->Name, dll) != 0) continue;
        auto n = (IMAGE_THUNK_DATA*)(base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        auto f = (IMAGE_THUNK_DATA*)(base + d->FirstThunk);
        for (; n->u1.AddressOfData; ++n, ++f) {
            bool hit = IMAGE_SNAP_BY_ORDINAL(n->u1.Ordinal)
                ? (uintptr_t)func < 0x10000 && IMAGE_ORDINAL(n->u1.Ordinal) == (uintptr_t)func
                : (uintptr_t)func >= 0x10000 && strcmp((char*)((IMAGE_IMPORT_BY_NAME*)(base + n->u1.AddressOfData))->Name, func) == 0;
            if (!hit) continue;
            if (original) *original = (void*)f->u1.Function;
            return Write((uintptr_t)&f->u1.Function, &detour, 4);
        }
    }
    return false;
}

ModuleReg::ModuleReg(Module* m) {
    // PlayPictures can join during Play's Early in a development build.
    Module*& list = services.phase == parts::Services::Before ? g_candidates : g_modules;
    m->next = list;
    list = m;
}
Module* Registered(const char* name) {
    for (Module* m = g_modules; m; m = m->next) if (!strcmp(m->name, name)) return m;
    return nullptr;
}
Module* steps::Find(const char* name) {
    Module* m = Registered(name);
    return m && m->on ? m : nullptr;
}

// The only build supported: 1.0.1.0 without SecuROM.
static bool RightExe() {
    char* base = (char*)GetModuleHandleA(nullptr);
    if (uintptr_t(base) != 0x400000) return false;
    const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < LONG(sizeof *dos) ||
        dos->e_lfanew > 4096 - LONG(sizeof(IMAGE_NT_HEADERS))) return false;
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    const auto& pe = nt->OptionalHeader;
    // A large-address-aware copy can change Characteristics and CheckSum.
    // It still has to pass the code checks here and at every patch site.
    if (nt->Signature != IMAGE_NT_SIGNATURE || pe.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC ||
        nt->FileHeader.TimeDateStamp != 0x4965FFF1 || pe.AddressOfEntryPoint != 0x01F1F2ED ||
        pe.SizeOfCode != 0x0168A000 || pe.SizeOfImage != 0x01F73000) return false;
    static const uint8_t worldTick[] = { 0x83,0xEC,0x48,0x53,0x55,0x56,0x57,0x8B,0xF9,0xE8 };
    return memcmp((void*)0xB5B830, worldTick, sizeof worldTick) == 0;
}

static bool GameName() {
    paths::Path host;
    const DWORD n = GetModuleFileNameW(nullptr, host, _countof(host));
    if (!n || n >= _countof(host)) return false;
    auto slash = wcsrchr(host, L'\\');
    return !_wcsicmp(slash ? slash + 1 : host, L"MirrorsEdge.exe");
}

// ---- engine tick: UTdGameEngine::Tick(float), reached through its vtable
static void(__fastcall* g_engineTick)(void*, void*, float);
static bool g_ready;
static void __fastcall EngineTick(void* self, void* edx, float dt) {
    if (!g_ready) {
        g_ready = true;
        services.phase = parts::Services::Ready;
        if (g_upgrading) {
            // Without success everybody goes on with the new values, as the modules did that have started with them.
            if (g_upgrade.Write(g_ini)) { Log("Menu: upgraded preset to version %d", preset::version); g_upgrading = false; }
            else Log("Menu: could not upgrade preset, error %lu", GetLastError());
        }
        for (Module* m = g_modules; m; m = m->next) if (m->on && m->engineReady) {
            steps::Installing(m->name);
            m->engineReady();
        }
        steps::Installing(nullptr);
        if (steps::Find("Smooth") && CfgBool("Smooth", "LogInBackground", true)) LogInBackground();
        Log("engine ready");
    }
    const double begin = Now();
    auto& step = Shared().watch.game;
    for (Module* m = g_modules; m; m = m->next) if (m->on && m->preTick) {
        slow::Scope in(step, m->name);
        m->preTick(dt);
    }
    {
        slow::Scope in(step, "engine tick");
        g_engineTick(self, edx, dt);
    }
    for (Module* m = g_modules; m; m = m->next) if (m->on && m->postTick) {
        slow::Scope in(step, m->name);
        m->postTick(dt);
    }
    Shared().frameCosts.engine = float((Now() - begin) * 1000);
}

void Start(HMODULE self) {
    const bool supported = RightExe();
    if (!supported && !GameName()) return;
    paths::Path lp;
    if (!paths::Beside(settings.name, self, L"unbound.ini") ||
        !paths::Beside(lp, self, L"unbound.log")) {
        OutputDebugStringW(L"Unbound: module path unavailable or too long. No changes made.");
        return;
    }
    InitializeCriticalSection(&g_logLock);
    g_log = CreateFileW(lp, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    static constexpr char header[] = "Unbound " UB_VERSION "\r\n";
    DWORD written;
    if (g_log != INVALID_HANDLE_VALUE && WriteFile(g_log, header, sizeof header - 1, &written, nullptr))
        g_logSize = written;
    if (!supported) {
        Log("This is not the supported MirrorsEdge.exe (1.0.1.0). Nothing was changed.");
        if (g_log != INVALID_HANDLE_VALUE) CloseHandle(g_log);
        g_log = INVALID_HANDLE_VALUE;
        DeleteCriticalSection(&g_logLock);
        return;
    }
    g_self = self;
    settings.Open();
    if (MH_Initialize() != MH_OK) { Log("hook library failed to start"); return; }
    static const char tick[] = "\x56\x8B\xF1\x8B\x0D\xA4\xBC\xFF\x01";
    if (!HookFn(0x11C8150, (void*)EngineTick, (void**)&g_engineTick, tick, 9, "UTdGameEngine::Tick")) return;
    g_shared.threadStarted = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    const unsigned selected = parts::Selected(g_candidates);
    g_modules = parts::Sort(g_candidates, selected);
    g_candidates = nullptr;
    parts::Summary(selected);
    g_upgrading = g_upgrade.Plan(g_ini);
    services.phase = parts::Services::Early;
    for (Module* m = g_modules; m; m = m->next) {
        const char* parent = parts::Parent(m->name);
        if (parent && !CfgBool("Modules", parent, true)) continue;
        if (!CfgBool("Modules", m->name, true)) { Log("module %s: off in settings", m->name); continue; }
        steps::Installing(m->name);
        m->on = m->early ? m->early() : true;
        if (!parent || !m->on) Log("module %s: %s", m->name, m->on ? "on" : "NOT INSTALLED");
    }
    steps::Installing(nullptr);
    services.phase = parts::Services::Sealed;
}
} // namespace ub
