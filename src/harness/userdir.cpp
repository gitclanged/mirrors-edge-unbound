// Test instances only: UNBOUND_USERDIR moves the game's Documents folder, so tests never touch real saves or settings.
#include "../core/core.h"
#include <shlobj.h>
static HRESULT(WINAPI* oFolder)(HWND, int, HANDLE, DWORD, LPWSTR);
static wchar_t g_user[MAX_PATH];
static HRESULT WINAPI Folder(HWND h, int id, HANDLE t, DWORD f, LPWSTR out) {
    if ((id & 0xFF) == CSIDL_PERSONAL) {
        if (!g_user[0]) return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
        memcpy(out, g_user, (wcslen(g_user) + 1) * sizeof(wchar_t)); return S_OK;
    }
    return oFolder(h, id, t, f, out);
}
static bool Early() {
    DWORD n = GetEnvironmentVariableW(L"UNBOUND_USERDIR", g_user, MAX_PATH);
    if (!n) return true;
    if (n >= MAX_PATH) { g_user[0] = 0; ub::Log("test profile path exceeds SHGetFolderPathW limit"); }
    return ub::HookImport("SHELL32.dll", "SHGetFolderPathW", (void*)Folder, (void**)&oFolder);
}
UB_MODULE(userdir, "UserDir", Early, nullptr, nullptr, nullptr);
