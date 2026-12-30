// Optional companion for mods that initialize when loaded. DirectInput
// calls still go to the system DLL. Never load another DLL under loader lock.
#include "../core/paths.h"
#include <cwchar>

namespace {
bool Leaf(const wchar_t* name) {
    size_t n = wcslen(name);
    if (n <= 4 || n > 255 || *name == L'.' || *name <= L' ' ||
        _wcsicmp(name + n - 4, L".dll") || !_wcsicmp(name, L"dinput8.dll") ||
        !_wcsicmp(name, L"d3d9.dll")) return false;
    for (auto p = name; *p; ++p)
        if (*p < L' ' || wcschr(L"\\/:*?\"<>|;", *p)) return false;
    return true;
}
bool Identity(const wchar_t* file, BY_HANDLE_FILE_INFORMATION& info) {
    HANDLE f = CreateFileW(file, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    bool ok = GetFileInformationByHandle(f, &info) &&
              !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY));
    CloseHandle(f);
    return ok;
}
bool Companion(const wchar_t* self, const wchar_t* file) {
    BY_HANDLE_FILE_INFORMATION a{}, b{};
    return Identity(self, a) && Identity(file, b) &&
           (a.dwVolumeSerialNumber != b.dwVolumeSerialNumber ||
            a.nFileIndexHigh != b.nFileIndexHigh || a.nFileIndexLow != b.nFileIndexLow);
}
void Ready() {
    char value[ub::paths::capacity * 3];
    ub::CfgStr("Core", "LoadAlso", "", value, sizeof value);
    if (!*value) return;
    ub::paths::Path self, path, name;
    DWORD n = GetModuleFileNameW(ub::Self(), self, _countof(self));
    if (!n || n >= _countof(self) || !ub::paths::Full(self, self) ||
        !ub::paths::Wide(name, value) || !Leaf(name) || !ub::paths::Beside(path, ub::Self(), name)) {
        ub::Log("SKIP LoadAlso: expected one DLL filename beside Unbound");
        return;
    }
    if (!Companion(self, path) || GetModuleHandleW(name)) {
        ub::Log("SKIP LoadAlso: missing, linked, self or already loaded (%s)", value);
        return;
    }
    if (!LoadLibraryExW(path, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32))
        ub::Log("SKIP LoadAlso: %s, Windows error %lu", value, GetLastError());
    else ub::Log("LoadAlso: loaded %s", value);
}
}
UB_MODULE(loadAlso, "LoadAlso", nullptr, Ready, nullptr, nullptr);
