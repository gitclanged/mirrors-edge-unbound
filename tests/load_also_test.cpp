#include "../src/core/core.h"
#include <cassert>
#include <cstdarg>
#include <filesystem>
#include <fstream>
#include <string>
#include <cstdio>

namespace fs = std::filesystem;
static fs::path requested;
static DWORD flags;
static HMODULE WINAPI Record(LPCWSTR file, HANDLE, DWORD how) {
    requested = file;
    flags = how;
    return (HMODULE)1;
}
#define LoadLibraryExW Record
#include "../src/input/load_also.cpp"
#undef LoadLibraryExW
static std::string configured, message;
namespace ub {
HMODULE Self() { return nullptr; }
void Log(const char* fmt, ...) {
    char text[1200]{};
    va_list args;
    va_start(args, fmt);
    vsnprintf_s(text, sizeof text, _TRUNCATE, fmt, args);
    va_end(args);
    message = text;
}
void CfgStr(const char* section, const char* key, const char*, char* out, size_t cap) {
    assert(!strcmp(section, "Core") && !strcmp(key, "LoadAlso"));
    strcpy_s(out, cap, configured.c_str());
}
}
int main() {
    for (auto name : {L"", L".dll", L"abc.", L".\\a.dll", L"..\\a.dll", L"../a.dll", L"D:mod.dll",
                      L"\\\\server\\a.dll", L"a.dll:b.dll", L"DiNpUt8.DLL", L"D3D9.dll", L"foo.exe", L"?.dll"})
        assert(!Leaf(name));
    assert(Leaf(L"other input.DLL") && Leaf(L"\u00e9\u96EA.dll"));
    wchar_t path[1024];
    assert(GetModuleFileNameW(nullptr, path, _countof(path)));
    auto self = fs::path(path);
    auto name = L"test-\u96EA-" + std::to_wstring(GetCurrentProcessId()) + L".dll";
    auto candidate = self.parent_path() / name;
    assert(!fs::exists(candidate));
    configured = ub::paths::Utf8(name.c_str()).text;
    Ready(); assert(requested.empty());
    std::error_code ec;
    fs::create_hard_link(self, candidate, ec);
    if (!ec) {
        Ready(); assert(requested.empty());
        fs::remove(candidate);
    }
    assert(std::ofstream(candidate).put('x'));
    Ready();
    assert(requested == candidate && flags == (LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32));
    assert(message == "LoadAlso: loaded " + configured);
    fs::remove(candidate);
    puts("LoadAlso: leaf names, self, missing and Unicode sibling paths passed");
}
