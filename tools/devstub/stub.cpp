// Development only: a dinput8.dll that loads the mod build a test asks for, so the game folder never holds a test build.
// Steam starts the game itself, so environment variables from the test runner do not reach it. The runner writes
// unbound_dev.env (UTF-16, NAME=value lines) beside this DLL instead. It counts for 90 seconds, then it is ignored:
// a normal start of the game finds no fresh file and gets unbound_main.dll beside this DLL, the installed build under another name
// (it finds its settings and renderer by its folder). Without that file this DLL is a plain pass-through.
#include <windows.h>
#include <shlobj.h>
#include <cstring>
static wchar_t userDir[MAX_PATH];
static decltype(&SHGetFolderPathW) originalFolder;
static HRESULT WINAPI Folder(HWND h, int id, HANDLE token, DWORD flags, LPWSTR out) {
    if ((id & 0xff) != CSIDL_PERSONAL) return originalFolder(h, id, token, flags, out);
    if (!out) return E_INVALIDARG;
    wcscpy_s(out, MAX_PATH, userDir);
    return S_OK;
}

// The stub owns the redirect, including for DLLs compiled without UserDir.
// Never chain through an unknown hook, or let a requested test continue
// with the normal Documents path when the import is missing or different.
static bool Redirect() {
    auto shell = GetModuleHandleW(L"shell32.dll");
    auto target = shell ? GetProcAddress(shell, "SHGetFolderPathW") : nullptr;
    if (!target) return false;
    auto base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    auto nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    auto dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return false;
    auto imports = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
    for (auto d = imports; d->Name; ++d) {
        if (_stricmp(reinterpret_cast<const char*>(base + d->Name), "shell32.dll") || !d->OriginalFirstThunk) continue;
        auto names = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->OriginalFirstThunk);
        auto slots = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++slots) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            auto entry = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            if (strcmp(reinterpret_cast<const char*>(entry->Name), "SHGetFolderPathW")) continue;
            auto& slot = slots->u1.Function;
            if (slot != reinterpret_cast<uintptr_t>(target)) return false;
            DWORD old;
            if (!VirtualProtect(&slot, sizeof slot, PAGE_READWRITE, &old)) return false;
            originalFolder = reinterpret_cast<decltype(originalFolder)>(target);
            slot = reinterpret_cast<uintptr_t>(Folder);
            return VirtualProtect(&slot, sizeof slot, old, &old) != FALSE;
        }
    }
    return false;
}

static bool ReadEnv(HMODULE self) {
    static wchar_t text[16384]; wchar_t f[MAX_PATH]; DWORD n = 0; FILETIME w, now;
    GetModuleFileNameW(self, f, MAX_PATH);
    if (wchar_t* s = wcsrchr(f, L'\\')) wcscpy_s(s + 1, MAX_PATH - (s + 1 - f), L"unbound_dev.env");
    HANDLE h = CreateFileW(f, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
    if (!GetFileTime(h, nullptr, nullptr, &w)) { CloseHandle(h); return false; }
    GetSystemTimeAsFileTime(&now);
    ULONGLONG age = (((ULONGLONG)now.dwHighDateTime << 32) | now.dwLowDateTime) - (((ULONGLONG)w.dwHighDateTime << 32) | w.dwLowDateTime);
    if (age >= 90ull * 10000000) { CloseHandle(h); return true; }
    DWORD size = GetFileSize(h, nullptr);
    bool valid = size && !(size & 1) && size < sizeof text && ReadFile(h, text, size, &n, nullptr) && n == size;
    CloseHandle(h);
    if (!valid) return false;
    wchar_t* ctx = nullptr;
    for (wchar_t* l = wcstok_s(text + (text[0] == 0xFEFF), L"\r\n", &ctx); l; l = wcstok_s(nullptr, L"\r\n", &ctx))
        if (wchar_t* e = wcschr(l, L'=')) {
            *e = 0;
            if (!_wcsicmp(l, L"UNBOUND_USERDIR")) {
                if (!e[1] || wcslen(e + 1) >= MAX_PATH || *userDir) return false;
                wcscpy_s(userDir, e + 1);
            } else if (!SetEnvironmentVariableW(l, e + 1)) return false;
        }
    if (!*userDir) return true;
    DWORD attr = GetFileAttributesW(userDir);
    SetEnvironmentVariableW(L"UNBOUND_USERDIR", nullptr); // test builds must not redirect a second time
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) && Redirect();
}
static FARPROC p[6];
static void Load(const wchar_t* path) {
    static const char* n[6] = { "DirectInput8Create","DllCanUnloadNow","DllGetClassObject","DllRegisterServer","DllUnregisterServer","GetdfDIJoystick" };
    if (HMODULE m = LoadLibraryW(path)) for (int i = 0; i < 6; ++i) p[i] = GetProcAddress(m, n[i]);
}
extern "C" {
__declspec(naked) void P0() { __asm jmp dword ptr [p + 0] }
__declspec(naked) void P1() { __asm jmp dword ptr [p + 4] }
__declspec(naked) void P2() { __asm jmp dword ptr [p + 8] }
__declspec(naked) void P3() { __asm jmp dword ptr [p + 12] }
__declspec(naked) void P4() { __asm jmp dword ptr [p + 16] }
__declspec(naked) void P5() { __asm jmp dword ptr [p + 20] }
}
BOOL APIENTRY DllMain(HMODULE m, DWORD why, LPVOID) {
    if (why != DLL_PROCESS_ATTACH) return TRUE;
    if (!ReadEnv(m)) {
        OutputDebugStringW(L"Unbound devstub: invalid test file or Documents redirect failed. Stopping before loading the mod.");
        return FALSE;
    }
    wchar_t d[MAX_PATH], sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH); wcscat_s(sys, L"\\dinput8.dll");
    DWORD length = GetEnvironmentVariableW(L"UNBOUND_DLL", d, MAX_PATH);
    if (length) {
        if (length >= MAX_PATH || GetFileAttributesW(d) == INVALID_FILE_ATTRIBUTES) return FALSE;
        Load(d);
        if (!p[0]) return FALSE;
    } else {
        GetModuleFileNameW(m, d, MAX_PATH);
        if (wchar_t* s = wcsrchr(d, L'\\')) wcscpy_s(s + 1, MAX_PATH - (s + 1 - d), L"unbound_main.dll");
        if (GetFileAttributesW(d) != INVALID_FILE_ATTRIBUTES) Load(d);
    }
    if (!p[0]) Load(sys);
    return TRUE;
}
