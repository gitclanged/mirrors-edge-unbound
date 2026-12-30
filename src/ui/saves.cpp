// The worker only reads game files. A new snapshot must pass the game's
// integrity checks and a disk readback before it can displace any history.
#include "../core/script.h"
#include "../core/paths.h"
#include <wincrypt.h>
#include <algorithm>
#include <filesystem>
#include <vector>
#include <cstring>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")

// Import just the same Shell API the game uses. ShlObj.h also defines
// shared GUID objects in both the Interface and the optional Harness.
extern "C" __declspec(dllimport) HRESULT WINAPI SHGetFolderPathW(HWND, int, HANDLE, DWORD, LPWSTR);

namespace {
namespace fs = std::filesystem;
using Bytes = std::vector<BYTE>;
enum Problem { None, SaveFolder, BackupFolder };
std::atomic<Problem> warning{};
int keep;

void Warn(Problem problem, DWORD error = GetLastError()) {
    Problem expected = None;
    if (!warning.compare_exchange_strong(expected, problem)) return;
    if (error == ERROR_WRITE_PROTECT) ub::Log("Saves: a save or profile is read-only");
    else ub::Log("Saves: cannot write %s, Windows error %lu", problem == SaveFolder ? "save folder" : "backup", error);
}

// These are the checksums in existing files, used only to detect damage.
bool MatchesDigest(ALG_ID algorithm, const BYTE* data, DWORD length, const BYTE* stored) {
    HCRYPTPROV provider{};
    if (!CryptAcquireContextW(&provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) return false;
    HCRYPTHASH hash{};
    BYTE result[20];
    DWORD size = sizeof result;
    bool ok = CryptCreateHash(provider, algorithm, 0, 0, &hash) && CryptHashData(hash, data, length, 0) &&
              CryptGetHashParam(hash, HP_HASHVAL, result, &size, 0) &&
              size == (algorithm == CALG_MD5 ? 16u : 20u) && !memcmp(result, stored, size);
    if (hash) CryptDestroyHash(hash);
    CryptReleaseContext(provider, 0);
    return ok;
}
bool Profile(const BYTE* p, DWORD size) {
    return size > 24 && MatchesDigest(CALG_SHA1, p + 20, size - 20, p);
}
struct Slot {
    DWORD type, id, capacity, flags, used, reserved;
    BYTE digest[16];
};
static_assert(sizeof(Slot) == 40);
bool Valid(const Bytes& bytes, bool profile) {
    const BYTE* b = bytes.data();
    if (profile) return Profile(b, (DWORD)bytes.size());
    // PC version 3. The 35 entries are followed by the directory digest.
    // The data starts after the reserved header, even for unused slots.
    constexpr DWORD table = 35 * sizeof(Slot);
    DWORD offset = 100000;
    if (bytes.size() != 9134256 || memcmp(b, "\x03\0\0\0", 4) ||
        !MatchesDigest(CALG_MD5, b + 4, table, b + 4 + table)) return false;
    bool populated = false;
    for (unsigned i = 0; i < 35; ++i) {
        Slot s;
        memcpy(&s, b + 4 + i * sizeof s, sizeof s);
        if (s.capacity > bytes.size() - offset || s.used > s.capacity) return false;
        if (s.flags & 1) {
            if (!s.used || !MatchesDigest(CALG_MD5, b + offset, s.used, s.digest)) return false;
            if (s.type == 4 && !Profile(b + offset, s.used)) return false;
            populated = true;
        }
        offset += s.capacity;
    }
    return populated && offset == bytes.size();
}

struct File {
    HANDLE h;
    ~File() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
};
// A synced OneDrive placeholder is a reparse point too. Only name
// surrogates redirect the path. Do not recall a non-resident file for a copy.
bool Local(DWORD attr, DWORD tag, bool directory) {
    constexpr DWORD recallOnOpen = 0x40000, recallOnData = 0x400000;
    return bool(attr & FILE_ATTRIBUTE_DIRECTORY) == directory &&
        (!(attr & FILE_ATTRIBUTE_REPARSE_POINT) || !IsReparseTagNameSurrogate(tag)) &&
        (directory || !(attr & (FILE_ATTRIBUTE_OFFLINE | recallOnOpen | recallOnData)));
}
bool Inspect(const fs::path& path, bool directory, WIN32_FIND_DATAW& data) {
    HANDLE h = FindFirstFileW(path.c_str(), &data);
    if (h == INVALID_HANDLE_VALUE) return false;
    FindClose(h);
    return Local(data.dwFileAttributes, data.dwReserved0, directory);
}
bool Read(const fs::path& path, Bytes& bytes, bool live = false) {
    WIN32_FIND_DATAW data{};
    if (!Inspect(path, false, data) || data.nFileSizeHigh || !data.nFileSizeLow || data.nFileSizeLow > 9134256)
        return false;
    if (live) {
        // Both writers request exclusive access (11E4620 and 11E5E70).
        // Wait for stable metadata on the worker without holding a read handle.
        Sleep(100);
        WIN32_FIND_DATAW next{};
        if (!Inspect(path, false, next) || next.nFileSizeHigh || data.nFileSizeLow != next.nFileSizeLow ||
            CompareFileTime(&data.ftLastWriteTime, &next.ftLastWriteTime)) return false;
    }
    bytes.resize(data.nFileSizeLow);
    File f{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                       nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_NO_RECALL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr)};
    FILE_ATTRIBUTE_TAG_INFO tag{};
    BY_HANDLE_FILE_INFORMATION info{}, after{};
    if (f.h == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(f.h, &info) ||
        ((info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
         !GetFileInformationByHandleEx(f.h, FileAttributeTagInfo, &tag, sizeof tag)) ||
        !Local(info.dwFileAttributes, tag.ReparseTag, false) || info.nFileSizeHigh ||
        info.nFileSizeLow != data.nFileSizeLow || CompareFileTime(&info.ftLastWriteTime, &data.ftLastWriteTime)) return false;
    DWORD n;
    return ReadFile(f.h, bytes.data(), info.nFileSizeLow, &n, nullptr) && n == info.nFileSizeLow &&
           GetFileInformationByHandle(f.h, &after) && after.nFileSizeLow == n && !after.nFileSizeHigh &&
           !CompareFileTime(&after.ftLastWriteTime, &info.ftLastWriteTime);
}
bool Own(const std::wstring& name) {
    return name.size() == 23 && name.substr(0, 3) == L"ub-" && name.substr(19) == L".bak" &&
           name.find_first_not_of(L"0123456789ABCDEF", 3) == 19;
}
bool Directory(const fs::path& dir) {
    if (!CreateDirectoryW(dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
    WIN32_FIND_DATAW data{};
    return Inspect(dir, true, data);
}
bool Publish(const fs::path& path, const Bytes& bytes, Bytes& check) {
    const auto tmp = path.wstring() + L".tmp";
    DWORD written;
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    bool ok = WriteFile(f, bytes.data(), (DWORD)bytes.size(), &written, nullptr) &&
              written == bytes.size() && FlushFileBuffers(f);
    if (CloseHandle(f) && ok && Read(tmp, check) && bytes == check &&
        MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(tmp.c_str());
    return false;
}
bool Backup(const fs::path& source, bool profile) {
    Bytes bytes, check;
    for (unsigned retry = 0; ; ++retry) {
        if (Read(source, bytes, true) && Valid(bytes, profile)) break;
        if (retry == 3) {
            ub::Log("Saves: busy, empty, damaged or unknown file, keeping existing backups");
            return false;
        }
        Sleep(100u << retry);
    }
    auto base = source.parent_path() / L"Unbound Backups";
    auto dir = base / source.filename();
    if (!Directory(base) || !Directory(dir)) { Warn(BackupFolder); return false; }
    std::vector<fs::path> history;
    for (auto& entry : fs::directory_iterator(dir)) {
        auto name = entry.path().filename().wstring();
        bool temporary = name.size() == 27 && name.ends_with(L".tmp");
        if (temporary) name.resize(23);
        WIN32_FIND_DATAW data{};
        if (!Own(name) || !Inspect(entry.path(), false, data)) continue;
        if (temporary) DeleteFileW(entry.path().c_str()); // A live writer denies sharing.
        else history.push_back(entry.path());
    }
    std::sort(history.begin(), history.end());
    if (history.empty() || !Read(history.back(), check) || check != bytes) {
        FILETIME now;
        GetSystemTimeAsFileTime(&now);
        ULARGE_INTEGER stamp{now.dwLowDateTime, now.dwHighDateTime};
        if (!history.empty()) {
            auto last = wcstoull(history.back().filename().c_str() + 3, nullptr, 16);
            if (last == ULLONG_MAX) return false;
            stamp.QuadPart = std::max(stamp.QuadPart, last + 1);
        }
        wchar_t name[32];
        swprintf_s(name, L"ub-%016llX.bak", stamp.QuadPart);
        if (!Publish(dir / name, bytes, check)) { Warn(BackupFolder); return false; }
        history.push_back(dir / name);
        ub::Log("Saves: verified %lu bytes in %ls", (DWORD)bytes.size(), name);
    }
    for (size_t i = 0; i + keep < history.size(); ++i)
        if (!DeleteFileW(history[i].c_str())) Warn(BackupFolder);
    return true;
}

bool Probe(const fs::path& dir) {
    wchar_t name[64];
    swprintf_s(name, L".ub-probe-%lu-%llu.tmp", GetCurrentProcessId(), GetTickCount64());
    File f{CreateFileW((dir / name).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                       FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr)};
    DWORD n;
    return f.h != INVALID_HANDLE_VALUE && WriteFile(f.h, "U", 1, &n, nullptr) && n == 1;
}
void Scan(const fs::path& dir, bool profile) {
    for (auto& item : fs::directory_iterator(dir)) {
        const auto& path = item.path();
        if (_wcsicmp(path.extension().c_str(), profile ? L".profile" : L".dat")) continue;
        WIN32_FIND_DATAW data{};
        if (!Inspect(path, false, data)) continue;
        if (data.dwFileAttributes & FILE_ATTRIBUTE_READONLY) Warn(SaveFolder, ERROR_WRITE_PROTECT);
        Backup(path, profile);
    }
}
fs::path GameFolder() {
    constexpr int documents = 0x0005; // CSIDL_PERSONAL
    ub::paths::Path path{}, full;
#ifndef UB_RELEASE
    // Follow the harness redirect, including its SHGetFolderPathW length limit.
    DWORD n = GetEnvironmentVariableW(L"UNBOUND_USERDIR", path, MAX_PATH);
    if (n >= MAX_PATH) return {};
#endif
    if (!*path && FAILED(SHGetFolderPathW(nullptr, documents, nullptr, 0, path))) return {};
    if (!fs::path(path).is_absolute()) return {};
    auto game = fs::path(path) / L"EA Games" / L"Mirror's Edge" / L"TdGame";
    // The profile name and temporary backup suffix can outgrow MAX_PATH.
    if (!ub::paths::Full(full, game.c_str(), true)) return {};
    return full;
}

DWORD WINAPI Worker(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    try {
        auto game = GameFolder();
        if (game.empty()) { Warn(SaveFolder); return 0; }
        const fs::path dirs[] = {game / L"Savefiles", game / L"Profiles"};
        std::error_code ec;
        fs::create_directories(dirs[0], ec);
        WIN32_FIND_DATAW data{};
        if (ec) Warn(SaveFolder, ec.value());
        else if (!Inspect(dirs[0], true, data) || !Probe(dirs[0])) Warn(SaveFolder);
        // Nonrecursive watches avoid waking on our own backups and on the game's logs.
        // A missing Profiles folder may be created later. Network drives can lack notifications.
        HANDLE watch[2]{};
        bool scan[2]{true, true};
        for (;;) {
            HANDLE handles[2];
            DWORD count = 0;
            for (int i = 0; i < 2; ++i) {
                if (!watch[i] && Inspect(dirs[i], true, data)) {
                    HANDLE h = FindFirstChangeNotificationW(dirs[i].c_str(), FALSE,
                        FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_ATTRIBUTES);
                    if (h != INVALID_HANDLE_VALUE) watch[i] = h;
                    scan[i] = true;
                }
                if (watch[i]) handles[count++] = watch[i];
                if (scan[i] && Inspect(dirs[i], true, data)) {
                    try { Scan(dirs[i], i != 0); }
                    catch (const fs::filesystem_error&) { Warn(BackupFolder); }
                    scan[i] = false;
                }
            }
            if (!count) { Sleep(3000); continue; }
            DWORD result = WaitForMultipleObjects(count, handles, FALSE, count == 2 ? INFINITE : 3000);
            if (result == WAIT_TIMEOUT) continue;
            for (int i = 0; i < 2; ++i) if (watch[i] && (result >= count || handles[result] == watch[i])) {
                if (result >= count || !FindNextChangeNotification(watch[i])) {
                    FindCloseChangeNotification(watch[i]);
                    watch[i] = nullptr;
                }
                scan[i] = true;
            }
            Sleep(180); // coalesce a burst of writes on the worker only
        }
    } catch (...) { Warn(BackupFolder); }
    return 0;
}

void *mainMenu, *pauseMenu, *display;
int top;
bool shown;
void Menu(ub::ScriptCall& c) {
    c.original();
    if (shown || !warning.load() || !c.local<int>(top) ||
        !(ub::IsA(c.self, mainMenu) || ub::IsA(c.self, pauseMenu))) return;
    shown = true;
    if (ub::VT(c.self, 0xF4) != 0x114AB80) { ub::Log("SKIP Saves message: unexpected ProcessEvent"); return; }
    struct String { const wchar_t* data; int num, max; };
    auto arg = [](const wchar_t* text) { int n = (int)wcslen(text) + 1; return String{text, n, n}; };
    struct Params { String message, title; DWORD delegate[3]; };
    Params params{arg(warning.load() == SaveFolder ?
        L"Windows blocked the save folder. Progress may be lost. Allow Mirror's Edge to write to Documents and check OneDrive." :
        L"Unbound could not back up your progress. Check free space and write access to the save folder."),
        arg(L"Saving progress"), {}};
    using Process = void(__thiscall*)(void*, void*, void*, void*);
    ((Process)ub::VT(c.self, 0xF4))(c.self, display, &params, nullptr);
}
void Ready() {
    if (!ub::CfgBool("Saves", "Backup", true)) return;
    keep = std::max(1, ub::CfgInt("Saves", "Keep", 10));
    mainMenu = ub::FindObject("Class", "TdGame.TdUIScene_MainMenu");
    pauseMenu = ub::FindObject("Class", "TdGame.TdUIScene_Pause");
    display = ub::FindObject("Function", "TdGame.TdUIScene.DisplaySimpleMessageBox");
    constexpr char tick[] = "TdGame.TdUIScene.OnPostTick";
    void* fn = ub::FindObject("Function", tick);
    if (fn && mainMenu && pauseMenu && display && ub::At<uintptr_t>(display, 0xAC) == 0x1148D50 &&
        ub::At<WORD>(display, 0xA2) == 36 && ub::FieldOffset(display, "Message") == 0 &&
        ub::FieldOffset(display, "Title") == 12 && ub::FieldOffset(display, "OnMessageBoxClosed") == 24 &&
        (top = ub::FieldOffset(fn, "bTopmostScene")) == 4 && ub::At<WORD>(fn, 0xA2) == 8)
        ub::HookScript(tick, Menu);
    else ub::Log("SKIP Saves message: unexpected scene signature");
    if (HANDLE h = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr)) CloseHandle(h);
    else Warn(BackupFolder);
}
}
UB_MODULE(saves, "Saves", nullptr, Ready, nullptr, nullptr);
