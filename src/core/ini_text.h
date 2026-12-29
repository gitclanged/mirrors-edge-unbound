// The installer and runtime interpret unbound.ini identically. Without a signature,
// prefer strict UTF-8 and use the Windows code page only for legacy byte sequences.
#pragma once
#include <windows.h>
#include <string>
#include <string_view>
#include <utility>

namespace ub::ini {
using View = std::string_view;
inline constexpr size_t maxFileBytes = 4 * 1024 * 1024;
inline View Trim(View v) {
    const auto start = v.find_first_not_of(" \t\r");
    if (start == v.npos) return {};
    return v.substr(start, v.find_last_not_of(" \t\r") + 1 - start);
}
// A quote only encloses a value if its mate ends the value. A literal
// apostrophe in a path is ordinary text. Comments begin outside the pair.
inline View Value(View raw) {
    auto v = Trim(raw);
    if (!v.empty() && (v.front() == '"' || v.front() == '\'')) {
        for (size_t pos = v.find(v.front(), 1); pos != v.npos; pos = v.find(v.front(), pos + 1)) {
            const auto next = v.find_first_not_of(" \t\r", pos + 1);
            if (next == v.npos || v[next] == ';') return v.substr(1, pos - 1);
        }
    }
    return Trim(v.substr(0, v.find(';')));
}
inline bool Utf8(std::wstring_view wide, std::string& out) {
    if (wide.empty()) { out.clear(); return true; }
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), int(wide.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return false;
    out.resize(n);
    return WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), int(wide.size()), out.data(), n, nullptr, nullptr) == n;
}
struct Text {
    std::string content;
    bool wide = false, bom = false;

    bool Decode(View bytes) {
        const bool le = bytes.starts_with("\xFF\xFE"), be = bytes.starts_with("\xFE\xFF");
        bom = bytes.starts_with("\xEF\xBB\xBF");
        wide = le || be || (bytes.size() >= 2 && (!bytes[0] || !bytes[1]));
        if (wide) {
            const bool swap = be || !bytes[0];
            if (le || be) bytes.remove_prefix(2);
            if (bytes.size() % 2) return false;
            std::wstring w(bytes.size() / 2, 0);
            if (!bytes.empty()) memcpy(w.data(), bytes.data(), bytes.size());
            if (swap) for (auto& c : w) c = wchar_t((c << 8) | (c >> 8));
            return Utf8(w, content);
        }
        if (bom) bytes.remove_prefix(3);
        if (bytes.empty() || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), int(bytes.size()), nullptr, 0)) {
            content.assign(bytes); return true;
        }
        if (bom) return false;
        const int n = MultiByteToWideChar(CP_ACP, MB_ERR_INVALID_CHARS, bytes.data(), int(bytes.size()), nullptr, 0);
        if (n <= 0) return false;
        std::wstring w(n, 0);
        return MultiByteToWideChar(CP_ACP, MB_ERR_INVALID_CHARS, bytes.data(), int(bytes.size()), w.data(), n) == n && Utf8(w, content);
    }
    bool Encode(std::string& out) const {
        if (!wide) {
            out = bom ? "\xEF\xBB\xBF" : "";
            out += content; return true;
        }
        const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, content.data(), int(content.size()), nullptr, 0);
        if (!n && !content.empty()) return false;
        std::wstring w(n, 0);
        if (n && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, content.data(), int(content.size()), w.data(), n) != n) return false;
        out = "\xFF\xFE";
        out.append(reinterpret_cast<const char*>(w.data()), w.size() * sizeof(wchar_t));
        return true;
    }
};
}
