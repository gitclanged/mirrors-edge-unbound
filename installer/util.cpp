#include "util.h"

#include <bcrypt.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstdio>
#include <cwctype>

namespace ub_inst {

std::string WideToUtf8(std::wstring_view w) {
    if (w.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(std::string_view s) {
    if (s.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

std::wstring ToLowerW(std::wstring_view s) {
    std::wstring out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
    return out;
}

std::string ToLowerA(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    });
    return out;
}

std::wstring StripExtendedPrefix(std::wstring path) {
    if (path.rfind(L"\\\\?\\UNC\\", 0) == 0) {
        return L"\\\\" + path.substr(8);
    }
    if (path.rfind(L"\\\\?\\", 0) == 0) {
        return path.substr(4);
    }
    return path;
}

std::wstring NormalizeSlashes(std::wstring path) {
    for (wchar_t& c : path) {
        if (c == L'/') c = L'\\';
    }
    // Preserve leading \\ or \\?\ prefix while collapsing duplicate backslashes in the rest.
    size_t prefixLen = 0;
    if (path.rfind(L"\\\\?\\UNC\\", 0) == 0) {
        prefixLen = 8;
    } else if (path.rfind(L"\\\\?\\", 0) == 0) {
        prefixLen = 4;
    } else if (path.rfind(L"\\\\", 0) == 0) {
        prefixLen = 2;
    }
    std::wstring res = path.substr(0, prefixLen);
    bool prevSlash = false;
    for (size_t i = prefixLen; i < path.size(); ++i) {
        wchar_t c = path[i];
        if (c == L'\\') {
            if (!prevSlash) res.push_back(c);
            prevSlash = true;
        } else {
            res.push_back(c);
            prevSlash = false;
        }
    }
    // Trim trailing backslash unless it is a drive root like C:\ or \\?\C:\ .
    while (res.size() > prefixLen + 1 && res.back() == L'\\') {
        if (res.size() == prefixLen + 3 && res[prefixLen + 1] == L':') break;
        res.pop_back();
    }
    return res;
}

static std::wstring CollapseDotSegments(const std::wstring& cleanAbs) {
    // Expects already-normalized slashes and no \\?\ prefix.
    std::wstring root;
    size_t start = 0;
    if (cleanAbs.size() >= 2 && cleanAbs[1] == L':') {
        root = cleanAbs.substr(0, 2);
        start = 2;
        if (start < cleanAbs.size() && cleanAbs[start] == L'\\') {
            root.push_back(L'\\');
            ++start;
        }
    } else if (cleanAbs.rfind(L"\\\\", 0) == 0) {
        // UNC: \\server\share
        size_t s1 = cleanAbs.find(L'\\', 2);
        if (s1 != std::wstring::npos) {
            size_t s2 = cleanAbs.find(L'\\', s1 + 1);
            if (s2 != std::wstring::npos) {
                root = cleanAbs.substr(0, s2 + 1);
                start = s2 + 1;
            } else {
                return cleanAbs;
            }
        } else {
            return cleanAbs;
        }
    } else {
        return cleanAbs;
    }

    std::vector<std::wstring> parts;
    size_t i = start;
    while (i <= cleanAbs.size()) {
        size_t next = cleanAbs.find(L'\\', i);
        std::wstring seg = (next == std::wstring::npos) ? cleanAbs.substr(i) : cleanAbs.substr(i, next - i);
        if (seg == L"..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!seg.empty() && seg != L".") {
            parts.push_back(std::move(seg));
        }
        if (next == std::wstring::npos) break;
        i = next + 1;
    }

    std::wstring out = root;
    for (size_t k = 0; k < parts.size(); ++k) {
        if (k > 0 || (!out.empty() && out.back() != L'\\')) out.push_back(L'\\');
        out += parts[k];
    }
    return out;
}

std::wstring ToExtendedPath(const std::wstring& path) {
    if (path.empty()) return {};
    if (path.rfind(L"\\\\?\\", 0) == 0) {
        return NormalizeSlashes(path);
    }

    std::wstring norm = NormalizeSlashes(path);
    // Resolve relative paths using GetFullPathNameW (works for relative paths within normal cwd).
    bool isDriveAbs = (norm.size() >= 3 && iswalpha(norm[0]) && norm[1] == L':' && norm[2] == L'\\');
    bool isUnc = (norm.rfind(L"\\\\", 0) == 0);
    if (!isDriveAbs && !isUnc) {
        DWORD need = GetFullPathNameW(norm.c_str(), 0, nullptr, nullptr);
        if (need > 0) {
            std::wstring full(need, L'\0');
            DWORD written = GetFullPathNameW(norm.c_str(), need, full.data(), nullptr);
            if (written > 0 && written < need) {
                full.resize(written);
                norm = NormalizeSlashes(full);
            }
        }
    }

    norm = CollapseDotSegments(norm);
    if (norm.rfind(L"\\\\", 0) == 0) {
        return L"\\\\?\\UNC\\" + norm.substr(2);
    }
    if (norm.size() >= 2 && norm[1] == L':') {
        return L"\\\\?\\" + norm;
    }
    return norm;
}

std::wstring JoinPath(const std::wstring& a, const std::wstring& b) {
    if (a.empty()) return NormalizeSlashes(b);
    if (b.empty()) return NormalizeSlashes(a);
    std::wstring left = NormalizeSlashes(a);
    std::wstring right = NormalizeSlashes(b);
    while (!right.empty() && right.front() == L'\\') right.erase(right.begin());
    if (!left.empty() && left.back() == L'\\') return left + right;
    return left + L"\\" + right;
}

std::wstring ParentPath(const std::wstring& path) {
    std::wstring norm = NormalizeSlashes(StripExtendedPrefix(path));
    size_t pos = norm.find_last_of(L'\\');
    if (pos == std::wstring::npos) return {};
    if (pos == 2 && norm[1] == L':') return norm.substr(0, 3);
    return norm.substr(0, pos);
}

std::wstring BaseName(const std::wstring& path) {
    std::wstring norm = NormalizeSlashes(StripExtendedPrefix(path));
    size_t pos = norm.find_last_of(L'\\');
    if (pos == std::wstring::npos) return norm;
    return norm.substr(pos + 1);
}

std::string RelPathToJson(const std::wstring& rel) {
    std::string u = WideToUtf8(rel);
    for (char& c : u) {
        if (c == '\\') c = '/';
    }
    while (!u.empty() && u.front() == '/') u.erase(u.begin());
    return u;
}

std::wstring JsonToRelPath(const std::string& rel) {
    std::wstring w = Utf8ToWide(rel);
    for (wchar_t& c : w) {
        if (c == L'/') c = L'\\';
    }
    while (!w.empty() && w.front() == L'\\') w.erase(w.begin());
    return w;
}

bool PathEqualsInsensitive(const std::wstring& a, const std::wstring& b) {
    std::wstring na = ToLowerW(StripExtendedPrefix(ToExtendedPath(a)));
    std::wstring nb = ToLowerW(StripExtendedPrefix(ToExtendedPath(b)));
    return na == nb;
}

bool FileExists(const std::wstring& path) {
    std::wstring ext = ToExtendedPath(path);
    DWORD attr = GetFileAttributesW(ext.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool DirExists(const std::wstring& path) {
    std::wstring ext = ToExtendedPath(path);
    DWORD attr = GetFileAttributesW(ext.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool GetFileSize64(const std::wstring& path, uint64_t& outSize) {
    std::wstring ext = ToExtendedPath(path);
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(ext.c_str(), GetFileExInfoStandard, &data)) return false;
    if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return false;
    outSize = (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
    return true;
}

bool CreateDirRecursive(const std::wstring& dir, DWORD* outErr) {
    if (DirExists(dir)) return true;
    std::wstring clean = NormalizeSlashes(StripExtendedPrefix(ToExtendedPath(dir)));
    if (clean.empty()) {
        if (outErr) *outErr = ERROR_INVALID_NAME;
        return false;
    }

    // Build prefix segments and create each directory.
    size_t pos = 0;
    if (clean.size() >= 3 && clean[1] == L':') {
        pos = 3;
    } else if (clean.rfind(L"\\\\", 0) == 0) {
        size_t s1 = clean.find(L'\\', 2);
        if (s1 == std::wstring::npos) {
            if (outErr) *outErr = ERROR_INVALID_NAME;
            return false;
        }
        size_t s2 = clean.find(L'\\', s1 + 1);
        pos = (s2 == std::wstring::npos) ? clean.size() : s2 + 1;
    }

    while (pos <= clean.size()) {
        size_t next = clean.find(L'\\', pos);
        std::wstring sub = (next == std::wstring::npos) ? clean : clean.substr(0, next);
        if (!sub.empty() && !DirExists(sub)) {
            std::wstring extSub = ToExtendedPath(sub);
            if (!CreateDirectoryW(extSub.c_str(), nullptr)) {
                DWORD err = GetLastError();
                if (err != ERROR_ALREADY_EXISTS || !DirExists(sub)) {
                    if (outErr) *outErr = err;
                    return false;
                }
            }
        }
        if (next == std::wstring::npos) break;
        pos = next + 1;
    }
    return true;
}

bool ClearReadOnly(const std::wstring& path) {
    std::wstring ext = ToExtendedPath(path);
    DWORD attr = GetFileAttributesW(ext.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) return true;
    if (attr & FILE_ATTRIBUTE_READONLY) {
        DWORD newAttr = attr & ~FILE_ATTRIBUTE_READONLY;
        if (newAttr == 0) newAttr = FILE_ATTRIBUTE_NORMAL;
        return SetFileAttributesW(ext.c_str(), newAttr) != FALSE;
    }
    return true;
}

bool DeleteFileSafe(const std::wstring& path, DWORD* outErr) {
    std::wstring ext = ToExtendedPath(path);
    if (!FileExists(path)) return true;
    ClearReadOnly(path);
    if (!DeleteFileW(ext.c_str())) {
        DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) return true;
        if (outErr) *outErr = err;
        return false;
    }
    return true;
}

bool RemoveEmptyDir(const std::wstring& dir) {
    if (!DirExists(dir)) return true;
    ClearReadOnly(dir);
    std::wstring ext = ToExtendedPath(dir);
    return RemoveDirectoryW(ext.c_str()) != FALSE;
}

bool ListDirEntries(const std::wstring& dir, std::vector<std::wstring>& outFiles, std::vector<std::wstring>& outDirs) {
    outFiles.clear();
    outDirs.clear();
    if (!DirExists(dir)) return false;
    std::wstring pattern = ToExtendedPath(JoinPath(dir, L"*"));
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            outDirs.emplace_back(fd.cFileName);
        } else {
            outFiles.emplace_back(fd.cFileName);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return true;
}

bool ReadFileBytes(const std::wstring& path, std::vector<uint8_t>& outBytes, DWORD* outErr) {
    outBytes.clear();
    std::wstring ext = ToExtendedPath(path);
    HANDLE h = CreateFileW(ext.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (outErr) *outErr = GetLastError();
        return false;
    }
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0) {
        if (outErr) *outErr = GetLastError();
        CloseHandle(h);
        return false;
    }
    outBytes.resize(static_cast<size_t>(sz.QuadPart));
    size_t offset = 0;
    while (offset < outBytes.size()) {
        DWORD chunk = static_cast<DWORD>(std::min<size_t>(outBytes.size() - offset, 1 << 20));
        DWORD got = 0;
        if (!ReadFile(h, outBytes.data() + offset, chunk, &got, nullptr)) {
            if (outErr) *outErr = GetLastError();
            CloseHandle(h);
            return false;
        }
        if (got == 0) break;
        offset += got;
    }
    outBytes.resize(offset);
    CloseHandle(h);
    return true;
}

bool WriteFileAtomic(const std::wstring& path, std::span<const uint8_t> data, DWORD* outErr, bool replace) {
    std::wstring parent = ParentPath(path);
    if (!parent.empty() && !CreateDirRecursive(parent, outErr)) return false;

    wchar_t suffix[64];
    swprintf_s(suffix, L".unbound_tmp_%lu_%llu", GetCurrentProcessId(), static_cast<unsigned long long>(GetTickCount64()));
    std::wstring tmpPath = path + suffix;
    std::wstring extTmp = ToExtendedPath(tmpPath);
    std::wstring extDst = ToExtendedPath(path);

    HANDLE h = CreateFileW(extTmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (outErr) *outErr = GetLastError();
        return false;
    }

    size_t offset = 0;
    while (offset < data.size()) {
        DWORD chunk = static_cast<DWORD>(std::min<size_t>(data.size() - offset, 1 << 20));
        DWORD written = 0;
        if (!WriteFile(h, data.data() + offset, chunk, &written, nullptr) || written != chunk) {
            DWORD err = GetLastError();
            CloseHandle(h);
            DeleteFileW(extTmp.c_str());
            if (outErr) *outErr = err;
            return false;
        }
        offset += written;
    }

    if (!FlushFileBuffers(h)) {
        if (outErr) *outErr = GetLastError();
        CloseHandle(h);
        DeleteFileW(extTmp.c_str());
        return false;
    }
    CloseHandle(h);

    if (replace) ClearReadOnly(path);
    if (!MoveFileExW(extTmp.c_str(), extDst.c_str(), (replace ? MOVEFILE_REPLACE_EXISTING : 0) | MOVEFILE_WRITE_THROUGH)) {
        DWORD err = GetLastError();
        DeleteFileW(extTmp.c_str());
        if (outErr) *outErr = err;
        return false;
    }
    return true;
}

bool CopyFileAtomic(const std::wstring& src, const std::wstring& dst, DWORD* outErr, bool replace) {
    std::wstring parent = ParentPath(dst);
    if (!parent.empty() && !CreateDirRecursive(parent, outErr)) return false;

    wchar_t suffix[64];
    swprintf_s(suffix, L".unbound_tmp_%lu_%llu", GetCurrentProcessId(), static_cast<unsigned long long>(GetTickCount64()));
    std::wstring tmpPath = dst + suffix;
    std::wstring extSrc = ToExtendedPath(src);
    std::wstring extTmp = ToExtendedPath(tmpPath);
    std::wstring extDst = ToExtendedPath(dst);

    HANDLE hIn = CreateFileW(extSrc.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (hIn == INVALID_HANDLE_VALUE) {
        if (outErr) *outErr = GetLastError();
        return false;
    }

    HANDLE hOut = CreateFileW(extTmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hOut == INVALID_HANDLE_VALUE) {
        if (outErr) *outErr = GetLastError();
        CloseHandle(hIn);
        return false;
    }

    std::vector<uint8_t> buf(65536);
    DWORD got = 0;
    DWORD err = ERROR_SUCCESS;
    for (;;) {
        if (!ReadFile(hIn, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr)) {
            err = GetLastError();
            break;
        }
        if (got == 0) break;
        DWORD written = 0;
        if (!WriteFile(hOut, buf.data(), got, &written, nullptr)) {
            err = GetLastError();
            break;
        }
        if (written != got) {
            err = ERROR_WRITE_FAULT;
            break;
        }
    }
    if (!err && !FlushFileBuffers(hOut)) err = GetLastError();
    CloseHandle(hOut);
    CloseHandle(hIn);

    if (err) {
        DeleteFileW(extTmp.c_str());
        if (outErr) *outErr = err;
        return false;
    }

    if (replace) ClearReadOnly(dst);
    if (!MoveFileExW(extTmp.c_str(), extDst.c_str(), (replace ? MOVEFILE_REPLACE_EXISTING : 0) | MOVEFILE_WRITE_THROUGH)) {
        err = GetLastError();
        DeleteFileW(extTmp.c_str());
        if (outErr) *outErr = err;
        return false;
    }
    return true;
}

static std::string BytesToHexLower(const uint8_t* bytes, size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(len * 2, '\0');
    for (size_t i = 0; i < len; ++i) {
        out[i * 2]     = kHex[bytes[i] >> 4];
        out[i * 2 + 1] = kHex[bytes[i] & 0x0F];
    }
    return out;
}

namespace {
struct Sha256Context {
    BCRYPT_ALG_HANDLE  alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::vector<uint8_t> obj;

    bool Init() {
        if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return false;
        DWORD objLen = 0, cb = 0;
        if (BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objLen), sizeof(objLen), &cb, 0) < 0) return false;
        obj.resize(objLen);
        if (BCryptCreateHash(alg, &hash, obj.data(), objLen, nullptr, 0, 0) < 0) return false;
        return true;
    }
    bool Update(const uint8_t* data, size_t len) {
        while (len > 0) {
            ULONG chunk = static_cast<ULONG>(std::min<size_t>(len, 1 << 24));
            if (BCryptHashData(hash, const_cast<PUCHAR>(data), chunk, 0) < 0) return false;
            data += chunk;
            len -= chunk;
        }
        return true;
    }
    bool Finish(std::string& outHex) {
        uint8_t digest[32]{};
        if (BCryptFinishHash(hash, digest, sizeof(digest), 0) < 0) return false;
        outHex = BytesToHexLower(digest, sizeof(digest));
        return true;
    }
    ~Sha256Context() {
        if (hash) BCryptDestroyHash(hash);
        if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    }
};
} // namespace

bool Sha256Bytes(std::span<const uint8_t> data, std::string& outHex) {
    Sha256Context ctx;
    if (!ctx.Init()) return false;
    if (!data.empty() && !ctx.Update(data.data(), data.size())) return false;
    return ctx.Finish(outHex);
}

bool Sha256File(const std::wstring& path, std::string& outHex, uint64_t* outSize, DWORD* outErr) {
    std::wstring ext = ToExtendedPath(path);
    HANDLE h = CreateFileW(ext.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (outErr) *outErr = GetLastError();
        return false;
    }

    Sha256Context ctx;
    if (!ctx.Init()) {
        CloseHandle(h);
        if (outErr) *outErr = ERROR_GEN_FAILURE;
        return false;
    }

    std::vector<uint8_t> buf(65536);
    uint64_t total = 0;
    DWORD got = 0;
    for (;;) {
        if (!ReadFile(h, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr)) {
            if (outErr) *outErr = GetLastError();
            CloseHandle(h);
            return false;
        }
        if (got == 0) break;
        total += got;
        if (!ctx.Update(buf.data(), got)) {
            CloseHandle(h);
            if (outErr) *outErr = ERROR_GEN_FAILURE;
            return false;
        }
    }
    CloseHandle(h);

    if (!ctx.Finish(outHex)) {
        if (outErr) *outErr = ERROR_GEN_FAILURE;
        return false;
    }
    if (outSize) *outSize = total;
    return true;
}

std::string UtcIso8601Now() {
    SYSTEMTIME st{};
    GetSystemTime(&st);
    char buf[32];
    snprintf(buf, sizeof(buf), "%04u-%02u-%02uT%02u:%02u:%02uZ",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buf;
}

std::string UtcCompactNow() {
    SYSTEMTIME st{};
    GetSystemTime(&st);
    char buf[32];
    snprintf(buf, sizeof(buf), "%04u%02u%02uT%02u%02u%02uZ",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buf;
}

bool LoadEmbeddedResource(int resourceId, std::span<const uint8_t>& outSpan) {
    HMODULE mod = GetModuleHandleW(nullptr);
    HRSRC res = FindResourceW(mod, MAKEINTRESOURCEW(resourceId), RT_RCDATA);
    if (!res) return false;
    DWORD sz = SizeofResource(mod, res);
    HGLOBAL hMem = LoadResource(mod, res);
    if (!hMem) return false;
    const void* ptr = LockResource(hMem);
    if (!ptr && sz > 0) return false;
    outSpan = std::span<const uint8_t>(static_cast<const uint8_t*>(ptr), sz);
    return true;
}

bool IsProcessElevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION elev{};
    DWORD retLen = 0;
    BOOL ok = GetTokenInformation(token, TokenElevation, &elev, sizeof(elev), &retLen);
    CloseHandle(token);
    return ok && elev.TokenIsElevated != 0;
}

bool TestDirectoryWritable(const std::wstring& dir, bool& outAccessDenied) {
    outAccessDenied = false;
    if (!DirExists(dir)) return false;
    wchar_t name[64];
    swprintf_s(name, L".unbound_write_probe_%lu_%llu", GetCurrentProcessId(), static_cast<unsigned long long>(GetTickCount64()));
    std::wstring probe = ToExtendedPath(JoinPath(dir, name));
    HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                           FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        CloseHandle(h);
        return true;
    }
    DWORD err = GetLastError();
    if (err == ERROR_ACCESS_DENIED || err == ERROR_WRITE_PROTECT) {
        outAccessDenied = true;
    }
    return false;
}

// The same file, by whatever path (junction, mapped or subst drive). True as well when one of them does not open: better to ask once too often.
static bool SameFile(const std::wstring& a, const std::wstring& b) {
    BY_HANDLE_FILE_INFORMATION info[2]{};
    for (int i = 0; i < 2; ++i) {
        HANDLE h = CreateFileW(ToExtendedPath(i ? b : a).c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        const bool ok = h != INVALID_HANDLE_VALUE && GetFileInformationByHandle(h, &info[i]);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        if (!ok) return true;
    }
    return info[0].dwVolumeSerialNumber == info[1].dwVolumeSerialNumber && info[0].nFileIndexHigh == info[1].nFileIndexHigh &&
           info[0].nFileIndexLow == info[1].nFileIndexLow;
}

bool IsGameProcessRunning(const std::wstring& expectedExePath) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;

    std::wstring targetName = expectedExePath.empty() ? L"mirrorsedge.exe" : ToLowerW(BaseName(expectedExePath));
    bool found = false;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (ToLowerW(pe.szExeFile) != targetName) continue;
            if (expectedExePath.empty()) {
                found = true;
                break;
            }
            HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            if (!hProc) {
                DWORD err = GetLastError();
                // Only treat ERROR_ACCESS_DENIED as a protected running process; ERROR_INVALID_PARAMETER means it already exited.
                if (err == ERROR_ACCESS_DENIED) {
                    found = true;
                    break;
                }
                continue;
            }
            DWORD exitCode = 0;
            bool stillAlive = (GetExitCodeProcess(hProc, &exitCode) && exitCode == STILL_ACTIVE);
            if (stillAlive) {
                std::wstring imgPath(4096, L'\0');
                DWORD len = static_cast<DWORD>(imgPath.size());
                if (QueryFullProcessImageNameW(hProc, 0, imgPath.data(), &len)) {
                    imgPath.resize(len);
                    if (SameFile(imgPath, expectedExePath)) {
                        found = true;
                    }
                } else if (GetLastError() == ERROR_ACCESS_DENIED) {
                    found = true;
                }
            }
            CloseHandle(hProc);
            if (found) break;
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

std::wstring GetSelfExePath() {
    std::wstring buf(32768, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (!n || n >= buf.size()) return {};
    buf.resize(n);
    return buf;
}

std::wstring FormatWin32Error(DWORD err) {
    wchar_t* msg = nullptr;
    DWORD len = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                               nullptr, err, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                               reinterpret_cast<LPWSTR>(&msg), 0, nullptr);
    std::wstring out;
    if (len > 0 && msg) {
        out.assign(msg, len);
        while (!out.empty() && (out.back() == L'\r' || out.back() == L'\n' || out.back() == L' ')) out.pop_back();
    } else {
        wchar_t tmp[32];
        swprintf_s(tmp, L"Error %lu", err);
        out = tmp;
    }
    if (msg) LocalFree(msg);
    return out;
}

} // namespace ub_inst
