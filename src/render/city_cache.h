// Files made by city.exe in the player's cache. Shared by preparation and uninstall.
#pragma once
#include "city_file.h"
#include <string_view>

namespace ub::city {
inline constexpr char kLogTag[] = "Unbound city preparation\r\n";
inline constexpr uint32_t kOldestFile = 2; // 0.9.0. The head has kept its layout since. Raise it only together with a check for the old one.
inline constexpr unsigned kFreeGiB = 2; // working space for one map, including compression

// Output writes <map>.pack.<pid>-<attempt>.new, then renames it to <map>.pack.
inline bool PackName(std::wstring_view name, bool temp) {
    const auto dot = name.find(L'.');
    if (!dot || dot == name.npos || name.substr(0, dot).find_first_not_of(L"abcdefghijklmnopqrstuvwxyz0123456789_") != name.npos) return false;
    name.remove_prefix(dot);
    if (!temp) return name == L".pack";
    if (name.size() < 13 || !name.starts_with(L".pack.") || !name.ends_with(L".new")) return false;
    name.remove_prefix(6);
    name.remove_suffix(4);
    const auto dash = name.find_first_not_of(L"0123456789");
    return dash > 0 && dash <= 10 && name[dash] == L'-' && name.size() > dash + 1 &&
        name.size() <= dash + 3 && name.find_first_not_of(L"0123456789", dash + 1) == name.npos;
}

// A reader without delete access can still ask preparation to rebuild its pack.
// A replacement at the same path does not inherit that request.
struct PackId {
    DWORD volume, indexHigh, indexLow;
    FILETIME created;
    bool Read(HANDLE f) {
        BY_HANDLE_FILE_INFORMATION i;
        if (f == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(f, &i)) return false;
        *this = {i.dwVolumeSerialNumber, i.nFileIndexHigh, i.nFileIndexLow, i.ftCreationTime};
        return true;
    }
    bool At(const wchar_t* path) const {
        HANDLE f = CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_DELETE | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, 0, nullptr);
        PackId current;
        const bool same = current.Read(f) && !memcmp(&current, this, sizeof current);
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        return same;
    }
};
struct Retry {
    char tag[24] = "Unbound damaged pack";
    PackId id{};
    bool Read(HANDLE f) {
        Retry expected;
        DWORD n;
        LARGE_INTEGER size;
        return GetFileSizeEx(f, &size) && size.QuadPart == sizeof *this &&
               ReadFile(f, this, sizeof *this, &n, nullptr) && n == sizeof *this && !memcmp(tag, expected.tag, sizeof tag);
    }
};
inline bool MarkDamaged(const wchar_t* path, HANDLE inspected) {
    Retry retry;
    wchar_t mark[1100];
    if (!retry.id.Read(inspected) || !retry.id.At(path) ||
        _snwprintf_s(mark, _TRUNCATE, L"%ls.retry", path) < 0) return false;
    HANDLE f = CreateFileW(mark, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        // A previous pack may have left a request. Reuse only our exact
        // record, on the same exclusive handle, never a link or foreign file.
        BY_HANDLE_FILE_INFORMATION info;
        Retry prior;
        if (!GetFileInformationByHandle(f, &info) || info.nNumberOfLinks != 1 ||
            (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || !prior.Read(f) ||
            !SetFilePointerEx(f, {}, nullptr, FILE_BEGIN)) {
            CloseHandle(f);
            return false;
        }
    }
    DWORD written;
    const bool ok = WriteFile(f, &retry, sizeof retry, &written, nullptr) && written == sizeof retry;
    CloseHandle(f);
    return ok;
}
inline bool NeedsRebuild(const wchar_t* path, bool finished = false) {
    wchar_t mark[1100];
    if (_snwprintf_s(mark, _TRUNCATE, L"%ls.retry", path) < 0) return false;
    HANDLE f = CreateFileW(mark, GENERIC_READ | DELETE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    Retry retry;
    const bool ours = retry.Read(f), needed = ours && retry.id.At(path);
    FILE_DISPOSITION_INFO remove{ TRUE };
    if (ours && (finished || !needed)) SetFileInformationByHandle(f, FileDispositionInfo, &remove, sizeof remove);
    CloseHandle(f);
    return needed;
}

inline bool HasLogTag(HANDLE f) {
    char tag[sizeof kLogTag - 1];
    DWORD n;
    return ReadFile(f, tag, sizeof tag, &n, nullptr) && n == sizeof tag && !memcmp(tag, kLogTag, n);
}

// Maps of every released version are ours to remove. Newer ones stay.
inline bool HasPackTag(HANDLE f, bool temp) {
    FileHead h{};
    DWORD n;
    LARGE_INTEGER size;
    if (!ReadFile(f, &h, sizeof h, &n, nullptr) || n < offsetof(FileHead, head) ||
        memcmp(h.tag, kFileTag, sizeof h.tag) || h.version < kOldestFile || h.version > kFileVersion) return false;
    h.version = kFileVersion;
    if (temp) return true; // it can end anywhere
    if (n != sizeof h || !GetFileSizeEx(f, &size) || Wrong(h, uint64_t(size.QuadPart)) ||
        !h.sources || uint64_t(h.sources) * kSource > h.bytes - h.head) return false;
    // The first source is always the tool and its revision (tools/city/format.h).
    size.QuadPart -= LONGLONG(h.sources) * kSource;
    char source[5];
    return SetFilePointerEx(f, size, nullptr, FILE_BEGIN) && ReadFile(f, source, sizeof source, &n, nullptr) &&
        n == sizeof source && !memcmp(source, "tool", sizeof source);
}

// Something else has the name of a map, and it is not ours to replace. Our own files of every version begin with the tag.
inline bool Foreign(const wchar_t* path) {
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return GetLastError() != ERROR_FILE_NOT_FOUND;
    FileHead h{};
    DWORD n;
    const bool ours = ReadFile(f, &h, sizeof h.tag, &n, nullptr) && n == sizeof h.tag && !memcmp(h.tag, kFileTag, sizeof h.tag);
    CloseHandle(f);
    return !ours;
}

// No wildcard deletion. Work on the very handle we checked. Windows can store
// a compressed pack as a WOF reparse point. Skip all other reparse points.
inline bool RemoveCacheFile(const wchar_t* path, std::wstring_view name, bool tempsOnly) {
    const bool temp = PackName(name, true), log = name == L"prepare.log";
    const bool retry = name.ends_with(L".retry") && PackName(name.substr(0, name.size() - 6), false);
    if (!temp && (tempsOnly || (!log && !retry && !PackName(name, false)))) return true;
    WIN32_FIND_DATAW data{};
    HANDLE search = FindFirstFileW(path, &data);
    if (search == INVALID_HANDLE_VALUE) return false;
    FindClose(search);
    if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        ((data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && data.dwReserved0 != IO_REPARSE_TAG_WOF)) return true;
    HANDLE f = CreateFileW(path, GENERIC_READ | DELETE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    FILE_DISPOSITION_INFO remove{ TRUE };
    const bool ok = !(log ? HasLogTag(f) : retry ? Retry{}.Read(f) : HasPackTag(f, temp)) ||
        SetFileInformationByHandle(f, FileDispositionInfo, &remove, sizeof remove);
    CloseHandle(f);
    return ok;
}
} // namespace ub::city
