// File paths stay wide. Normalize relative components before adding a long-path prefix.
#pragma once
#include "core.h"
#include <cwchar>
#include <cstring>

namespace ub::paths {
constexpr size_t capacity = 1024;
using Path = wchar_t[capacity];

inline bool Full(Path& out, const wchar_t* name, bool extended = false) {
    Path absolute;
    const DWORD size = GetFullPathNameW(name, capacity, absolute, nullptr);
    if (!size || size >= capacity) return false;
    const wchar_t* prefix = L"";
    auto file = absolute;
    if ((extended || size >= MAX_PATH - 80) && wcsncmp(file, L"\\\\?\\", 4)) {
        if (!wcsncmp(file, L"\\\\", 2)) { prefix = L"\\\\?\\UNC\\"; file += 2; }
        else prefix = L"\\\\?\\";
    }
    return _snwprintf_s(out, _TRUNCATE, L"%ls%ls", prefix, file) >= 0;
}

// levels=1 is the module directory, levels=2 is its parent.
inline bool Beside(Path& out, HMODULE module, const wchar_t* leaf, unsigned levels = 1) {
    Path name;
    const DWORD n = GetModuleFileNameW(module, name, capacity);
    if (!n || n >= capacity) return false;
    while (levels--) {
        wchar_t* cut = wcsrchr(name, L'\\');
        if (!cut) return false;
        *cut = 0;
    }
    Path joined;
    return _snwprintf_s(joined, _TRUNCATE, L"%ls\\%ls", name, leaf) >= 0 && Full(out, joined);
}
inline bool Wide(Path& out, const char* text) {
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, out, capacity) ||
           (GetLastError() == ERROR_NO_UNICODE_TRANSLATION &&
            MultiByteToWideChar(CP_ACP, 0, text, -1, out, capacity));
}
// Test tools use the same path rules, with room for a file suffix.
inline void Diagnostic(Path& out, const char* key) {
    char text[capacity * 3];
    CfgStr("Harness", key, "", text, sizeof text);
    Path value;
    if (*text && Wide(value, text) && Full(out, value) && wcslen(out) + 64 < capacity) return;
    if (*text) Log("Harness: invalid or too long path for %s", key);
    out[0] = 0;
}
struct Utf8 {
    char text[capacity * 3]{};
    explicit Utf8(const wchar_t* name) {
        if (!WideCharToMultiByte(CP_UTF8, 0, name, -1, text, sizeof text, nullptr, nullptr)) text[0] = 0;
    }
};
}
