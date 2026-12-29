#pragma once
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

namespace test_files {
namespace fs = std::filesystem;

inline fs::path Lab() {
    if (auto root = _wgetenv(L"UNBOUND_LAB")) return root;
    auto local = _wgetenv(L"LOCALAPPDATA");
    return fs::path(local ? local : _wgetenv(L"USERPROFILE")) / L"Unbound" / L"lab";
}

inline fs::path InstalledGame() {
    if (auto path = _wgetenv(L"UNBOUND_GAME")) {
        fs::path p(path);
        if (!p.has_filename()) p = p.parent_path();
        if (p == L"-") return {};
        if (!_wcsicmp(p.filename().c_str(), L"MirrorsEdge.exe")) return p;
        if (_wcsicmp(p.filename().c_str(), L"Binaries")) p /= L"Binaries";
        return p / L"MirrorsEdge.exe";
    }
    // Let the tools handle Steam discovery. Run from the repository root.
    FILE* pipe = _wpopen(_wgetenv(L"UNBOUND_PYTHON")
        ? L"\"\"%UNBOUND_PYTHON%\" tools\\unbound_paths.py --wide\""
        : L"python tools\\unbound_paths.py --wide", L"rb");
    if (!pipe) std::exit(1);
    std::wstring path;
    wchar_t buf[256];
    while (size_t n = fread(buf, sizeof(wchar_t), 256, pipe)) path.append(buf, n);
    if (_pclose(pipe)) {
        fputs("Could not run tools/unbound_paths.py. Check UNBOUND_PYTHON and the working directory.\n", stderr);
        std::exit(1);
    }
    return path;
}

inline FILE* OpenGame() {
    const auto reference = _wgetenv(L"UNBOUND_EXE");
    auto path = reference ? fs::path(reference) : InstalledGame();
    if (!path.empty()) {
        if (FILE* f = _wfopen(path.c_str(), L"rb")) return f;
        if (errno != ENOENT) {
            perror("Cannot open game file");
            std::exit(1);
        }
    }
    puts("skipped, no game file");
    std::exit(77);
}
} // namespace test_files
