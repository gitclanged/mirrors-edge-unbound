// A file that appears in one step. Everything goes into a temporary one beside it, which takes over the name only when every byte is on the disk.
// Whatever fails before that, the old file stays as it was and the temporary one goes.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <io.h>
#include <string>
#include <vector>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#undef far
#undef near

namespace city {
// Gives the file a name that may be taken, in one step. Also while the game reads the old one: it keeps what it has open, everybody else finds the new one.
inline bool replace(const std::filesystem::path& from, const std::filesystem::path& to) {
    const HANDLE f = CreateFileW(from.c_str(), DELETE | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    const std::wstring name = std::filesystem::absolute(to).wstring();
    std::vector<uint64_t> room((sizeof(FILE_RENAME_INFO) + name.size() * sizeof(wchar_t)) / 8 + 1);
    auto& info = *reinterpret_cast<FILE_RENAME_INFO*>(room.data());
    info.Flags = FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS;
    info.FileNameLength = DWORD(name.size() * sizeof(wchar_t));
    memcpy(info.FileName, name.data(), info.FileNameLength);
    const bool ok = SetFileInformationByHandle(f, FileRenameInfoEx, &info, DWORD(room.size() * 8));
    CloseHandle(f);
    return ok || MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING); // Windows before 10, or a disk that is not NTFS
}

class Output {
    std::filesystem::path end, temp;
    FILE* f = nullptr;
    uint64_t now = 0;
    bool ok;

public:
    explicit Output(const std::filesystem::path& to) : end(to) {
        for (int i = 0; !f && i < 100; ++i) { // a name nobody else uses, opened for us alone
            temp = to;
            temp += "." + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(i) + ".new";
            if (_wfopen_s(&f, temp.c_str(), L"wbx")) f = nullptr;
        }
        ok = f != nullptr;
    }
    ~Output() {
        if (!f) return;
        fclose(f);
        std::error_code e;
        std::filesystem::remove(temp, e);
    }
    Output(const Output&) = delete;
    Output& operator=(const Output&) = delete;

    void put(const void* p, size_t n) { ok = ok && (!n || fwrite(p, 1, n, f) == n); now += n; }
    void fill(uint64_t to) { // zeros up to this place
        static const char zero[4096]{};
        ok = ok && now <= to;
        while (ok && now < to) put(zero, size_t(std::min<uint64_t>(sizeof zero, to - now)));
    }
    // last: what else is to be done with the finished file before anybody sees it
    bool finish(void (*last)(const std::filesystem::path&) = nullptr,
                bool (*allowed)(const std::filesystem::path&) = nullptr) {
        if (!f) return false;
        ok = ok && !fflush(f) && !_commit(_fileno(f));
        ok = !fclose(f) && ok;
        f = nullptr;
        if (ok && last) last(temp);
        for (int i = 0; ok && i < 20; ++i) { // a scanner may hold one of them just now
            if (allowed && !allowed(end)) break;
            if (replace(temp, end)) return true;
            Sleep(100);
        }
        std::error_code e;
        std::filesystem::remove(temp, e);
        return false;
    }
};
} // namespace city
