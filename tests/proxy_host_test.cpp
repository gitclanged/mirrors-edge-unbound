// link: version.lib
// Run after build.bat. This process is an unrelated x86 host of the real proxy.
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "../src/core/version.h"

namespace fs = std::filesystem;
static int failures;
#define CHECK(x) do { if (!(x)) { printf("FAIL %d %s\n", __LINE__, #x); ++failures; } } while (0)

static bool Version(const fs::path& exe) {
    DWORD unused;
    DWORD bytes = GetFileVersionInfoSizeW(exe.c_str(), &unused);
    std::vector<BYTE> data(bytes);
    void* block;
    UINT size;
    if (!bytes || !GetFileVersionInfoW(exe.c_str(), 0, bytes, data.data()) ||
        !VerQueryValueW(data.data(), L"\\", &block, &size) || size < sizeof(VS_FIXEDFILEINFO)) return false;
    const auto& v = *static_cast<VS_FIXEDFILEINFO*>(block);
    char number[64];
    sprintf_s(number, "%u.%u.%u", unsigned(HIWORD(v.dwFileVersionMS)), unsigned(LOWORD(v.dwFileVersionMS)),
              unsigned(HIWORD(v.dwFileVersionLS)));
    return v.dwFileType == VFT_APP && v.dwProductVersionMS == v.dwFileVersionMS &&
           v.dwProductVersionLS == v.dwFileVersionLS && LOWORD(v.dwFileVersionLS) == 0 && !strcmp(number, UB_VERSION);
}

static void Probe(const fs::path& build, const fs::path& dir, bool existing) {
    fs::create_directories(dir);
    auto proxy = dir / "dinput8.dll", log = dir / "unbound.log";
    fs::copy_file(build / "dinput8.dll", proxy);
    if (existing) std::ofstream(log) << "keep this log";
    HMODULE dll = LoadLibraryW(proxy.c_str());
    CHECK(dll);
    if (dll) {
        using CanUnload = HRESULT (WINAPI*)();
        auto call = reinterpret_cast<CanUnload>(GetProcAddress(dll, "DllCanUnloadNow"));
        CHECK(call && SUCCEEDED(call()));
        CHECK(FreeLibrary(dll));
    }
    if (existing) {
        std::string text;
        std::getline(std::ifstream(log), text);
        CHECK(text == "keep this log" && fs::file_size(log) == text.size());
    } else CHECK(!fs::exists(log));
    for (const auto& entry : fs::directory_iterator(dir))
        CHECK(entry.path() == proxy || (existing && entry.path() == log));
}

int main(int argc, char** argv) {
    const fs::path build = argc > 1 ? argv[1] : "build";
    const auto root = fs::temp_directory_path() / ("proxy-host-" + std::to_string(GetCurrentProcessId()));
    if (!fs::create_directory(root)) return 1;
    CHECK(Version(build / "city.exe"));
    Probe(build, root / "empty", false);
    Probe(build, root / "existing", true);
    std::error_code ec;
    fs::remove_all(root, ec);
    CHECK(!ec);
    printf("city version and unrelated host, %d failures\n", failures);
    return failures != 0;
}
