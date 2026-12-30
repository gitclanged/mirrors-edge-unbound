// Safe plain-text persistence, low-priority background saving and LiveSplit (.lss) import/export.
#pragma once
#include "../core/paths.h"
#include "splits.h"
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

extern "C" __declspec(dllimport) HRESULT WINAPI SHGetFolderPathW(HWND, int, HANDLE, DWORD, LPWSTR);

namespace ub::splits {

inline constexpr size_t kMaxFileBytes = 4u * 1024u * 1024u;
inline constexpr int kMaxXmlDepth = 32;
inline constexpr size_t kMaxLssSegments = 4096;
inline constexpr size_t kMaxXmlTags = 131072;
inline constexpr int64_t kMaxTimeUs = 3600LL * 1000000LL * 24LL * 3650LL; // ~10 years cap
inline constexpr const char* kTextHeader = "unbound-splits 1";

enum class LoadStatus : uint8_t { Ok, Missing, Locked, Damaged };

namespace detail {

inline std::string EscapeField(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char hex[5];
                std::snprintf(hex, sizeof hex, "\\x%02X", c);
                out += hex;
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    return out;
}

inline bool UnescapeField(std::string_view s, std::string& out) {
    out.clear();
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\') {
            out.push_back(s[i]);
            continue;
        }
        if (++i >= s.size()) return false;
        switch (s[i]) {
        case '\\': out.push_back('\\'); break;
        case 'n': out.push_back('\n'); break;
        case 'r': out.push_back('\r'); break;
        case 't': out.push_back('\t'); break;
        case 'x': {
            if (i + 2 >= s.size()) return false;
            unsigned val = 0;
            auto res = std::from_chars(s.data() + i + 1, s.data() + i + 3, val, 16);
            if (res.ec != std::errc{} || res.ptr != s.data() + i + 3) return false;
            out.push_back(static_cast<char>(val));
            i += 2;
            break;
        }
        default: return false;
        }
    }
    return true;
}

inline bool ParseI64(std::string_view s, int64_t lo, int64_t hi, int64_t& out) noexcept {
    if (s.empty()) return false;
    int64_t v = 0;
    auto res = std::from_chars(s.data(), s.data() + s.size(), v);
    if (res.ec != std::errc{} || res.ptr != s.data() + s.size() || v < lo || v > hi) return false;
    out = v;
    return true;
}

inline std::vector<std::string_view> SplitTabs(std::string_view line) {
    std::vector<std::string_view> cols;
    size_t start = 0;
    for (;;) {
        size_t pos = line.find('\t', start);
        if (pos == std::string_view::npos) {
            cols.push_back(line.substr(start));
            break;
        }
        cols.push_back(line.substr(start, pos - start));
        start = pos + 1;
    }
    return cols;
}

inline std::string SanitizeFileToken(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_') {
            out.push_back(static_cast<char>(c));
        } else if (c == ' ' || c == '.') {
            out.push_back('_');
        } else {
            char hex[4];
            std::snprintf(hex, sizeof hex, "_%02X", c);
            out += hex;
        }
        if (out.size() >= 96) break;
    }
    if (out.empty()) out = "route";
    return out;
}

struct ScopedHandle {
    HANDLE h{INVALID_HANDLE_VALUE};
    ~ScopedHandle() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
};

inline std::string_view WithoutBom(std::string_view text) noexcept {
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    return text;
}

enum class ReadKind : uint8_t { Ok, Missing, Locked, Damaged, Newer };

inline bool IsLocalResidentFile(DWORD attr, DWORD tag) noexcept {
    constexpr DWORD kRecallOnOpen = 0x40000, kRecallOnData = 0x400000;
    if (attr & FILE_ATTRIBUTE_DIRECTORY) return false;
    if ((attr & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(tag)) return false;
    if (attr & (FILE_ATTRIBUTE_OFFLINE | kRecallOnOpen | kRecallOnData)) return false;
    return true;
}

// Distinguishes missing, locked/offline (sharing violation, OneDrive placeholder, access denied),
// and completely-read or verified-empty/oversized damaged files.
inline ReadKind ReadClassified(const std::filesystem::path& path, std::string& out, std::string* err) {
    out.clear();
    WIN32_FIND_DATAW findData{};
    HANDLE findH = FindFirstFileW(path.c_str(), &findData);
    if (findH == INVALID_HANDLE_VALUE) {
        const DWORD gle = GetLastError();
        if (gle == ERROR_FILE_NOT_FOUND || gle == ERROR_PATH_NOT_FOUND) {
            if (err) *err = "File does not exist";
            return ReadKind::Missing;
        }
        if (err) *err = "File is locked or inaccessible";
        return ReadKind::Locked;
    }
    FindClose(findH);

    if (!IsLocalResidentFile(findData.dwFileAttributes, findData.dwReserved0)) {
        if (err) *err = "File is locked or an offline cloud placeholder";
        return ReadKind::Locked;
    }

    ScopedHandle f{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_NO_RECALL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr)};
    if (f.h == INVALID_HANDLE_VALUE) {
        const DWORD gle = GetLastError();
        if (gle == ERROR_FILE_NOT_FOUND || gle == ERROR_PATH_NOT_FOUND) {
            if (err) *err = "File does not exist";
            return ReadKind::Missing;
        }
        if (err) *err = "File is locked by another program";
        return ReadKind::Locked;
    }
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(f.h, &sz) || sz.QuadPart < 0) {
        if (err) *err = "File size is locked or unreadable";
        return ReadKind::Locked;
    }
    if (sz.QuadPart == 0) {
        if (err) *err = "Empty file";
        return ReadKind::Damaged;
    }
    if (static_cast<uint64_t>(sz.QuadPart) > kMaxFileBytes) {
        if (err) *err = "File exceeds 4 MB limit";
        return ReadKind::Locked; // Cannot inspect the file safely.
    }
    out.resize(static_cast<size_t>(sz.QuadPart));
    DWORD read = 0;
    if (!ReadFile(f.h, out.data(), static_cast<DWORD>(out.size()), &read, nullptr) || read != out.size()) {
        out.clear();
        if (err) *err = "File is locked or could not be read completely";
        return ReadKind::Locked;
    }
    return ReadKind::Ok;
}

inline bool ReadRawBytes(const std::filesystem::path& path, std::string& out, std::string* err) {
    return ReadClassified(path, out, err) == ReadKind::Ok;
}

inline std::filesystem::path PendingFilePath(const std::filesystem::path& path) {
    return std::filesystem::path(path.wstring() + L".pending");
}

// Preserves a damaged file beside the target as .bad (or .bad.1, .bad.2, ...) without overwriting an existing .bad.
inline std::filesystem::path PreserveBadFile(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return {};
    for (unsigned n = 0; n < 1000; ++n) {
        std::wstring candidate = path.wstring() + (n == 0 ? L".bad" : (L".bad." + std::to_wstring(n)));
        if (MoveFileExW(path.c_str(), candidate.c_str(), MOVEFILE_WRITE_THROUGH)) {
            return std::filesystem::path(candidate);
        }
        if (GetLastError() != ERROR_ALREADY_EXISTS && GetLastError() != ERROR_ACCESS_DENIED) break;
        if (std::filesystem::exists(candidate, ec)) continue;
        break;
    }
    return {};
}

inline bool AtomicWriteText(const std::filesystem::path& path, std::string_view content, std::string* err) {
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);

    static std::atomic<unsigned> seq{0};
    wchar_t suffix[64];
    swprintf_s(suffix, L".tmp.%lu.%u", GetCurrentProcessId(), ++seq);
    const std::wstring tmp = path.wstring() + suffix;

    {
        ScopedHandle f{CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)};
        if (f.h == INVALID_HANDLE_VALUE) {
            if (err) *err = "Cannot create temporary file";
            return false;
        }
        DWORD written = 0;
        const bool ok = content.empty() ||
                        (WriteFile(f.h, content.data(), static_cast<DWORD>(content.size()), &written, nullptr) &&
                         written == content.size());
        if (!ok || !FlushFileBuffers(f.h)) {
            CloseHandle(f.h);
            f.h = INVALID_HANDLE_VALUE;
            DeleteFileW(tmp.c_str());
            if (err) *err = "Failed writing temporary file";
            return false;
        }
    }

    // Readback check before replacing existing history.
    std::string check;
    if (!content.empty() && (!ReadRawBytes(tmp, check, err) || check != content)) {
        DeleteFileW(tmp.c_str());
        if (err && err->empty()) *err = "Readback verification failed";
        return false;
    }

    if (std::filesystem::exists(path, ec)) {
        if (ReplaceFileW(path.c_str(), tmp.c_str(), nullptr, REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr))
            return true;
    }
    if (MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;

    DeleteFileW(tmp.c_str());
    if (err) *err = "Cannot exchange temporary file into place";
    return false;
}

} // namespace detail

inline std::filesystem::path SplitsFolder() {
    constexpr int kDocuments = 0x0005; // CSIDL_PERSONAL
    ub::paths::Path path{}, full{};
#ifndef UB_RELEASE
    DWORD n = GetEnvironmentVariableW(L"UNBOUND_USERDIR", path, MAX_PATH);
    // The development stub consumes USERDIR before loading the proxy.
    // Never fall through to the player's Documents in a lab instance.
    if (!n && GetEnvironmentVariableW(L"UNBOUND_DLL", nullptr, 0)) {
        n = GetEnvironmentVariableW(L"UNBOUND_Harness_SplitsRoot", path, MAX_PATH);
        if (!n) return {};
    }
    if (n >= MAX_PATH) return {};
#endif
    if (!*path && FAILED(SHGetFolderPathW(nullptr, kDocuments, nullptr, 0, path))) return {};
    if (!std::filesystem::path(path).is_absolute()) return {};
    auto dir = std::filesystem::path(path) / L"EA Games" / L"Mirror's Edge" / L"TdGame" / L"Unbound Splits";
    if (!ub::paths::Full(full, dir.c_str(), true)) return {};
    return full;
}

inline std::filesystem::path RouteFilePath(const std::filesystem::path& folder, std::string_view key,
                                           std::string_view mode) {
    std::string token = detail::SanitizeFileToken(key);
    if (token != key) {
        // FNV-1a distinguishes keys lost to escaping, substitution or truncation.
        uint32_t hash = 2166136261u;
        for (unsigned char c : key) hash = (hash ^ c) * 16777619u;
        char suffix[10];
        std::snprintf(suffix, sizeof suffix, "~%08x", hash);
        token += suffix;
    }
    const std::string name = token + "__" + detail::SanitizeFileToken(mode) + ".splits";
    return folder / name;
}

inline std::string SerializeRouteText(const Route& route, std::string_view mode) {
    std::string out;
    out.reserve(1024);
    out += kTextHeader;
    out += '\n';
    out += "key\t" + detail::EscapeField(route.key) + "\n";
    out += "title\t" + detail::EscapeField(route.title) + "\n";
    out += "mode\t" + detail::EscapeField(mode) + "\n";
    out += "attempts\t" + std::to_string(std::max(0, route.attempts)) + "\n";
    out += route.complete ? "complete\t1\n" : "complete\t0\n";
    for (const auto& seg : route.segments) {
        out += "segment\t" + detail::EscapeField(seg) + "\n";
    }

    std::vector<Run> matching;
    for (const auto& r : route.runs) {
        if (r.mode == mode) matching.push_back(r);
    }
    TrimRuns(matching, route.segments.size(), kMaxRuns);
    for (const Run& r : matching) {
        out += "run\t";
        out += (r.finished ? "1\t" : "0\t");
        out += detail::EscapeField(r.date) + "\t";
        out += detail::EscapeField(r.modVersion) + "\t";
        out += detail::EscapeField(r.settings);
        const size_t n = route.segments.size();
        for (size_t s = 0; s < n; ++s) {
            out += '\t';
            if (s < r.times.size() && r.times[s].reached) {
                // Imported durations have no cumulative anchor. A dash in a
                // clock field leaves that clock absent across a round trip.
                const auto& time = r.times[s];
                const auto field = [](int64_t us) {
                    return us < 0 ? std::string("-") : std::to_string(std::min(us, kMaxTimeUs));
                };
                if (time.duration) out += 'D';
                out += field(time.us);
                out += ':';
                out += field(time.gameUs);
            } else {
                out += '-';
            }
        }
        out += '\n';
    }
    return out;
}

inline bool ParseRouteText(std::string_view text, Route& outRoute, std::string* fileMode = nullptr,
                           std::string* err = nullptr) {
    text = detail::WithoutBom(text);
    if (text.empty()) {
        if (err) *err = "Empty splits text";
        return false;
    }
    if (text.size() > kMaxFileBytes) {
        if (err) *err = "Splits text exceeds 4 MB limit";
        return false;
    }

    Route parsed;
    std::string mode;
    size_t pos = 0;
    bool sawHeader = false;
    bool sawComplete = false;

    auto nextLine = [&](std::string_view& line) -> bool {
        if (pos >= text.size()) return false;
        size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) {
            line = text.substr(pos);
            pos = text.size();
        } else {
            line = text.substr(pos, end - pos);
            pos = end + 1;
        }
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        return true;
    };

    std::string_view line;
    while (nextLine(line)) {
        if (line.empty()) continue;
        if (!sawHeader) {
            if (line != kTextHeader) {
                if (err) *err = "Missing or unsupported version header";
                return false;
            }
            sawHeader = true;
            continue;
        }
        if (line[0] == '#') continue;
        auto cols = detail::SplitTabs(line);
        const auto tag = cols[0];
        if (tag == "key") {
            if (cols.size() != 2 || !detail::UnescapeField(cols[1], parsed.key)) {
                if (err) *err = "Invalid key line";
                return false;
            }
        } else if (tag == "title") {
            if (cols.size() != 2 || !detail::UnescapeField(cols[1], parsed.title)) {
                if (err) *err = "Invalid title line";
                return false;
            }
        } else if (tag == "mode") {
            if (cols.size() != 2 || !detail::UnescapeField(cols[1], mode)) {
                if (err) *err = "Invalid mode line";
                return false;
            }
        } else if (tag == "attempts") {
            int64_t att = 0;
            if (cols.size() != 2 || !detail::ParseI64(cols[1], 0, 1000000000LL, att)) {
                if (err) *err = "Invalid attempts count";
                return false;
            }
            parsed.attempts = static_cast<int>(att);
        } else if (tag == "complete" || line == "complete 1" || line == "complete 0") {
            std::string_view val = (cols.size() == 2) ? cols[1] : line.substr(9);
            if ((cols.size() != 2 && line != "complete 1" && line != "complete 0") ||
                (val != "0" && val != "1")) {
                if (err) *err = "Invalid complete flag";
                return false;
            }
            parsed.complete = (val == "1");
            sawComplete = true;
        } else if (tag == "segment") {
            std::string seg;
            if (cols.size() != 2 || parsed.segments.size() >= kMaxLssSegments ||
                !detail::UnescapeField(cols[1], seg)) {
                if (err) *err = "Invalid or excessive segment entry";
                return false;
            }
            parsed.segments.push_back(std::move(seg));
        } else if (tag == "run") {
            if (cols.size() != 5 + parsed.segments.size()) {
                if (err) *err = "Run column count does not match segments";
                return false;
            }
            Run run;
            if (cols[1] != "0" && cols[1] != "1") {
                if (err) *err = "Invalid run finished flag";
                return false;
            }
            run.finished = (cols[1] == "1");
            run.mode = mode;
            if (!detail::UnescapeField(cols[2], run.date) ||
                !detail::UnescapeField(cols[3], run.modVersion) ||
                !detail::UnescapeField(cols[4], run.settings)) {
                if (err) *err = "Invalid run metadata";
                return false;
            }
            run.times.resize(parsed.segments.size());
            for (size_t i = 0; i < parsed.segments.size(); ++i) {
                std::string_view cell = cols[5 + i];
                if (cell == "-") continue;
                const bool duration = !cell.empty() && cell.front() == 'D';
                if (duration) cell.remove_prefix(1);
                const size_t colon = cell.find(':');
                const auto field = [](std::string_view value, int64_t& us) {
                    return value == "-" || detail::ParseI64(value, 0, kMaxTimeUs, us);
                };
                int64_t realUs = -1, gameUs = -1;
                if ((duration && run.finished) || colon == std::string_view::npos ||
                    !field(cell.substr(0, colon), realUs) || !field(cell.substr(colon + 1), gameUs) ||
                    (realUs < 0 && gameUs < 0)) {
                    if (err) *err = "Invalid segment time value";
                    return false;
                }
                run.times[i] = SegmentTime{true, realUs, gameUs, duration};
            }
            parsed.AddRun(std::move(run));
        } else {
            if (err) *err = "Unknown record tag in splits file";
            return false;
        }
    }

    if (!sawHeader) {
        if (err) *err = "Missing header line";
        return false;
    }
    if (!sawComplete) {
        parsed.complete = std::any_of(parsed.runs.begin(), parsed.runs.end(),
                                      [](const Run& r) { return r.finished; });
    }
    outRoute = std::move(parsed);
    if (fileMode) *fileMode = std::move(mode);
    return true;
}

inline bool IsEmptyHistory(const Route& route) noexcept {
    return route.runs.empty() && route.attempts == 0 && route.segments.empty();
}

namespace detail {
// Only a fully inspected, invalid file may be moved aside. A newer
// format stays read-only, including when a pending save exists beside it.
inline ReadKind ReadRoute(const std::filesystem::path& path, Route& route, std::string& mode, std::string* err) {
    std::string raw;
    auto kind = ReadClassified(path, raw, err);
    if (kind == ReadKind::Ok) {
        auto header = WithoutBom(raw);
        const auto start = header.find_first_not_of("\r\n");
        if (start != header.npos) header.remove_prefix(start);
        constexpr std::string_view prefix = "unbound-splits ";
        if (header.starts_with(prefix)) {
            header.remove_prefix(prefix.size());
            unsigned version = 0;
            auto result = std::from_chars(header.data(), header.data() + header.size(), version);
            if (version > 1 || result.ec == std::errc::result_out_of_range) {
                if (err) *err = "Newer splits format, read-only";
                return ReadKind::Newer;
            }
        }
        if (!ParseRouteText(raw, route, &mode, err)) kind = ReadKind::Damaged;
    }
    if (kind == ReadKind::Damaged) PreserveBadFile(path);
    return kind;
}

inline bool PrepareTargetForReplace(const std::filesystem::path& path, std::string* err,
                                    bool* newer = nullptr) {
    Route dummy;
    std::string mode, inspectErr;
    const auto kind = ReadRoute(path, dummy, mode, &inspectErr);
    if (newer) *newer = kind == ReadKind::Newer;
    if (kind != ReadKind::Locked && kind != ReadKind::Newer) return true;
    if (err) *err = inspectErr;
    return false;
}
} // namespace detail

inline bool LoadRouteFile(const std::filesystem::path& path, Route& outRoute, std::string* fileMode = nullptr,
                          std::string* err = nullptr, LoadStatus* statusOut = nullptr) {
    auto finish = [&](LoadStatus st, bool ok) {
        if (statusOut) *statusOut = st;
        return ok;
    };

    using detail::ReadKind;
    Route current, update;
    std::string mode, pendingMode, pendingErr;
    const auto kind = detail::ReadRoute(path, current, mode, err);
    if (kind == ReadKind::Locked || kind == ReadKind::Newer) return finish(LoadStatus::Locked, false);

    const auto pending = detail::PendingFilePath(path);
    const auto other = detail::ReadRoute(pending, update, pendingMode, &pendingErr);
    if (other == ReadKind::Locked || other == ReadKind::Newer) {
        if (err) *err = pendingErr;
        return finish(LoadStatus::Locked, false);
    }
    if (other == ReadKind::Ok && (kind != ReadKind::Ok ||
        (update.attempts >= current.attempts && current.key == update.key && mode == pendingMode))) {
        MoveFileExW(pending.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        current = std::move(update);
        mode = std::move(pendingMode);
        if (err) err->clear();
    } else if (kind != ReadKind::Ok) {
        return finish(kind == ReadKind::Missing ? LoadStatus::Missing : LoadStatus::Damaged, false);
    }
    outRoute = std::move(current);
    if (fileMode) *fileMode = std::move(mode);
    return finish(LoadStatus::Ok, true);
}

inline bool SaveRouteFile(const std::filesystem::path& path, const Route& route, std::string_view mode,
                          std::string* err = nullptr) {
    std::error_code ec;
    if (IsEmptyHistory(route) && std::filesystem::exists(path, ec)) {
        if (err) *err = "Refusing to overwrite existing splits file with empty history";
        return false;
    }
    if (!detail::PrepareTargetForReplace(path, err) ||
        !detail::PrepareTargetForReplace(detail::PendingFilePath(path), err)) return false;
    const std::string text = SerializeRouteText(route, mode);
    if (!detail::AtomicWriteText(path, text, err)) return false;
    DeleteFileW(detail::PendingFilePath(path).c_str());
    return true;
}

// Low-priority background writer so file saves never block the game thread.
// Shutdown contract: call Stop() from the game thread when the game closes, never from DllMain.
// A static object's destructor runs after Windows has already terminated background threads, so
// ~AsyncRouteWriter takes no lock and never waits.
class AsyncRouteWriter {
public:
    AsyncRouteWriter() = default;
    ~AsyncRouteWriter() noexcept {
        stop_.store(true, std::memory_order_release);
    }
    AsyncRouteWriter(const AsyncRouteWriter&) = delete;
    AsyncRouteWriter& operator=(const AsyncRouteWriter&) = delete;

    void Enqueue(std::filesystem::path path, const Route& route, std::string mode) {
        if (IsEmptyHistory(route) || stop_.load(std::memory_order_acquire)) return;
        std::string content = SerializeRouteText(route, mode);
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (stop_.load(std::memory_order_relaxed)) return;
            EnsureStartedLocked();
            bool merged = false;
            for (auto& job : queue_) {
                if (job.path == path) {
                    job.content = std::move(content);
                    merged = true;
                    break;
                }
            }
            if (!merged && queue_.size() < 64) {
                queue_.push_back(Job{std::move(path), std::move(content)});
            }
        }
        if (wake_) SetEvent(wake_);
    }

    void Flush() {
        for (;;) {
            {
                std::lock_guard<std::mutex> lock(mu_);
                if (queue_.empty() && !busy_) return;
            }
            Sleep(2);
        }
    }

    // Call from the game thread on normal window/game close (never from DllMain).
    bool Stop(DWORD limitMs = 500) noexcept {
        stop_.store(true, std::memory_order_release);
        HANDLE thread = nullptr;
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (!thread_) return true;
            thread = thread_;
            thread_ = nullptr;
        }
        if (stopEvent_) SetEvent(stopEvent_);
        if (wake_) SetEvent(wake_);
        const bool exited = (WaitForSingleObject(thread, limitMs) == WAIT_OBJECT_0);
        CloseHandle(thread);
        if (exited) {
            if (wake_) { CloseHandle(wake_); wake_ = nullptr; }
            if (stopEvent_) { CloseHandle(stopEvent_); stopEvent_ = nullptr; }
        }
        return exited;
    }

private:
    struct Job {
        std::filesystem::path path;
        std::string content;
    };

    void EnsureStartedLocked() {
        if (thread_) return;
        stop_.store(false, std::memory_order_relaxed);
        if (!wake_) wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!stopEvent_) stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        else ResetEvent(stopEvent_);
        if (!wake_ || !stopEvent_) return;
        thread_ = CreateThread(nullptr, 0, &AsyncRouteWriter::ThreadEntry, this, 0, nullptr);
    }

    static DWORD WINAPI ThreadEntry(void* param) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        static_cast<AsyncRouteWriter*>(param)->Loop();
        return 0;
    }

    void Loop() {
        for (;;) {
            Job job;
            {
                std::lock_guard<std::mutex> lock(mu_);
                if (queue_.empty()) {
                    busy_ = false;
                    if (stop_.load(std::memory_order_acquire)) return;
                } else {
                    busy_ = true;
                    job = std::move(queue_.front());
                    queue_.erase(queue_.begin());
                }
            }
            if (!job.path.empty()) {
                WriteWithRetryOrPending(job.path, job.content);
                continue;
            }
            HANDLE waits[2]{wake_, stopEvent_};
            WaitForMultipleObjects(2, waits, FALSE, INFINITE);
        }
    }

    void WriteWithRetryOrPending(const std::filesystem::path& path, std::string_view content) {
        // Initial try + 5 retries over 2 seconds (5 * 400 ms) when locked; wakes immediately on Stop().
        constexpr int kRetries = 5;
        constexpr DWORD kRetryDelayMs = 400;
        for (int attempt = 0; attempt <= kRetries; ++attempt) {
            std::string err;
            bool newer = false;
            if (detail::PrepareTargetForReplace(path, &err, &newer) &&
                detail::PrepareTargetForReplace(detail::PendingFilePath(path), &err, &newer) &&
                detail::AtomicWriteText(path, content, &err)) {
                DeleteFileW(detail::PendingFilePath(path).c_str());
                return;
            }
            if (newer) return;
            if (stop_.load(std::memory_order_acquire)) break;
            if (attempt < kRetries && stopEvent_ &&
                WaitForSingleObject(stopEvent_, kRetryDelayMs) == WAIT_OBJECT_0) {
                break;
            }
        }
        std::string err;
        const auto pending = detail::PendingFilePath(path);
        if (detail::PrepareTargetForReplace(pending, &err)) detail::AtomicWriteText(pending, content, &err);
    }

    std::mutex mu_;
    std::vector<Job> queue_;
    HANDLE wake_{};
    HANDLE stopEvent_{};
    HANDLE thread_{};
    std::atomic<bool> stop_{false};
    bool busy_{};
};

// ---- LiveSplit (.lss) XML export and bounded tolerant import ----

namespace lss {

inline bool ValidXmlText(std::string_view s) noexcept {
    if (s.empty()) return true;
    if (s.size() > kMaxFileBytes ||
        !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), nullptr, 0))
        return false;
    for (unsigned char c : s)
        if (c < 0x20 && c != '\t' && c != '\r' && c != '\n') return false;
    return s.find("\xEF\xBF\xBE") == s.npos && s.find("\xEF\xBF\xBF") == s.npos;
}

inline std::string XmlEscape(std::string_view s) {
    if (!ValidXmlText(s)) return {};
    std::string out;
    out.reserve(s.size() + 16);
    for (unsigned char c : s) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default:
            if (c >= 0x20 || c == '\t' || c == '\n' || c == '\r') out.push_back(static_cast<char>(c));
            break;
        }
    }
    return out;
}

inline void AppendUtf8(uint32_t cp, std::string& out) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

inline bool XmlUnescape(std::string_view s, std::string& out) {
    if (!ValidXmlText(s)) return false;
    out.clear();
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') {
            out.push_back(s[i]);
            continue;
        }
        size_t semi = s.find(';', i + 1);
        if (semi == std::string_view::npos || semi - i > 16) return false;
        std::string_view ent = s.substr(i + 1, semi - i - 1);
        if (ent == "amp") out.push_back('&');
        else if (ent == "lt") out.push_back('<');
        else if (ent == "gt") out.push_back('>');
        else if (ent == "quot") out.push_back('"');
        else if (ent == "apos") out.push_back('\'');
        else if (!ent.empty() && ent[0] == '#') {
            uint32_t cp = 0;
            bool hex = ent.size() > 2 && (ent[1] == 'x' || ent[1] == 'X');
            std::string_view digits = ent.substr(hex ? 2 : 1);
            if (digits.empty()) return false;
            auto res = std::from_chars(digits.data(), digits.data() + digits.size(), cp, hex ? 16 : 10);
            if (res.ec != std::errc{} || res.ptr != digits.data() + digits.size() ||
                (cp < 0x20 && cp != 9 && cp != 10 && cp != 13) || (cp >= 0xD800 && cp <= 0xDFFF) ||
                cp == 0xFFFE || cp == 0xFFFF || cp > 0x10FFFFu)
                return false;
            AppendUtf8(cp, out);
        } else {
            return false;
        }
        i = semi;
    }
    return true;
}

inline std::string FormatLssTime(int64_t us) {
    if (us < 0) us = 0;
    const int64_t frac = us % 1000000LL;
    const int64_t totalSec = us / 1000000LL;
    const int sec = static_cast<int>(totalSec % 60LL);
    const int64_t totalMin = totalSec / 60LL;
    const int min = static_cast<int>(totalMin % 60LL);
    const int64_t hours = totalMin / 60LL;
    char buf[64];
    std::snprintf(buf, sizeof buf, "%02lld:%02d:%02d.%06lld0",
                  static_cast<long long>(hours), min, sec, static_cast<long long>(frac));
    return buf;
}

inline std::string_view TrimAscii(std::string_view s) noexcept {
    while (!s.empty() && static_cast<unsigned char>(s.front()) <= 0x20) s.remove_prefix(1);
    while (!s.empty() && static_cast<unsigned char>(s.back()) <= 0x20) s.remove_suffix(1);
    return s;
}

// Parses LiveSplit TimeSpan: [D.]HH:MM:SS[.fffffff], MM:SS[.fff], or SS[.fff].
inline bool ParseLssTime(std::string_view raw, std::optional<int64_t>& out) noexcept {
    raw = TrimAscii(raw);
    if (raw.empty()) {
        out = std::nullopt;
        return true;
    }
    if (raw.front() == '-' || raw.front() == '+') return false;

    std::vector<std::string_view> parts;
    size_t start = 0;
    for (;;) {
        size_t c = raw.find(':', start);
        if (c == std::string_view::npos) {
            parts.push_back(raw.substr(start));
            break;
        }
        parts.push_back(raw.substr(start, c - start));
        start = c + 1;
        if (parts.size() > 4) return false;
    }

    int64_t days = 0, hours = 0, mins = 0, secs = 0;
    if (parts.size() == 3) {
        size_t dot = parts[0].find('.');
        if (dot != std::string_view::npos) {
            if (!detail::ParseI64(parts[0].substr(0, dot), 0, 36500, days) ||
                !detail::ParseI64(parts[0].substr(dot + 1), 0, 23, hours)) return false;
        } else if (!detail::ParseI64(parts[0], 0, 87600, hours)) {
            return false;
        }
        if (!detail::ParseI64(parts[1], 0, 59, mins)) return false;
    } else if (parts.size() == 2) {
        if (!detail::ParseI64(parts[0], 0, 59999, mins)) return false;
    } else if (parts.size() != 1) {
        return false;
    }

    std::string_view secPart = parts.back();
    std::string_view fracPart;
    size_t dot = secPart.find('.');
    if (dot != std::string_view::npos) {
        fracPart = secPart.substr(dot + 1);
        secPart = secPart.substr(0, dot);
        if (fracPart.empty()) return false;
    }
    const int64_t maxSec = parts.size() == 1 ? 315360000LL : 59LL;
    if (!detail::ParseI64(secPart, 0, maxSec, secs)) return false;

    int64_t fracUs = 0;
    if (!fracPart.empty()) {
        int64_t mult = 100000;
        for (size_t i = 0; i < fracPart.size(); ++i) {
            unsigned char ch = static_cast<unsigned char>(fracPart[i]);
            if (ch < '0' || ch > '9') return false;
            int d = ch - '0';
            if (i < 6) {
                fracUs += d * mult;
                mult /= 10;
            } else if (i == 6 && d >= 5) {
                ++fracUs;
            }
        }
    }

    const int64_t totalSec = ((days * 24 + hours) * 60 + mins) * 60 + secs;
    out = std::min<int64_t>(kMaxTimeUs, totalSec * 1000000LL + fracUs);
    return true;
}

inline bool IsNameChar(unsigned char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '_' || c == '-' || c == ':' || c == '.';
}

} // namespace lss

inline std::string ExportLss(const Route& route, std::string_view mode,
                             std::string_view gameName = "Mirror's Edge") {
    const Run* pb = Best(route, mode, Clock::Game);
    if (!pb) pb = Best(route, mode, Clock::Real);
    const auto bestReal = BestSegments(route, mode, Clock::Real);
    const auto bestGame = BestSegments(route, mode, Clock::Game);

    const std::string category = !route.title.empty() ? route.title : route.key;
    if (!lss::ValidXmlText(gameName) || !lss::ValidXmlText(category)) return {};
    for (const auto& name : route.segments)
        if (!lss::ValidXmlText(name)) return {};
    std::string xml;
    xml.reserve(2048);
    xml += "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    xml += "<Run version=\"1.7.0\">\n";
    xml += "  <GameName>" + lss::XmlEscape(gameName) + "</GameName>\n";
    xml += "  <CategoryName>" + lss::XmlEscape(category) + "</CategoryName>\n";
    xml += "  <AttemptCount>" + std::to_string(std::max(0, route.attempts)) + "</AttemptCount>\n";
    xml += "  <Segments>\n";

    for (size_t i = 0; i < route.segments.size(); ++i) {
        xml += "    <Segment>\n";
        xml += "      <Name>" + lss::XmlEscape(route.segments[i]) + "</Name>\n";
        xml += "      <SplitTimes>\n";
        xml += "        <SplitTime name=\"Personal Best\">";
        if (pb && i < pb->times.size()) {
            const auto& time = pb->times[i];
            if (time.Has(Clock::Real))
                xml += "\n          <RealTime>" + lss::FormatLssTime(time.us) + "</RealTime>";
            if (time.Has(Clock::Game))
                xml += "\n          <GameTime>" + lss::FormatLssTime(time.gameUs) + "</GameTime>";
            if (time.reached) xml += "\n        ";
        }
        xml += "</SplitTime>\n";
        xml += "      </SplitTimes>\n";
        xml += "      <BestSegmentTime>";
        if ((i < bestReal.size() && bestReal[i]) || (i < bestGame.size() && bestGame[i])) {
            xml += "\n";
            if (i < bestReal.size() && bestReal[i])
                xml += "        <RealTime>" + lss::FormatLssTime(*bestReal[i]) + "</RealTime>\n";
            if (i < bestGame.size() && bestGame[i])
                xml += "        <GameTime>" + lss::FormatLssTime(*bestGame[i]) + "</GameTime>\n";
            xml += "      ";
        }
        xml += "</BestSegmentTime>\n";
        xml += "    </Segment>\n";
    }

    xml += "  </Segments>\n";
    xml += "</Run>\n";
    return xml;
}

inline bool ImportLss(std::string_view xml, Route& outRoute, std::string_view mode = kModeEveryFrame,
                      std::string* err = nullptr) {
    auto fail = [&](const char* msg) {
        if (err) *err = msg;
        return false;
    };
    if (xml.empty()) return fail("Empty LSS file");
    if (xml.size() > kMaxFileBytes) return fail("LSS exceeds 4 MB limit");

    if (!lss::ValidXmlText(xml)) return fail("Invalid UTF-8 or forbidden XML character");

    xml = detail::WithoutBom(xml);

    struct LssSeg {
        std::string name;
        std::optional<int64_t> pbReal, pbGame;
        std::optional<int64_t> bestReal, bestGame;
    };

    struct Frame {
        std::string tag;
        std::string splitTimeName;
        std::string text;
    };

    std::vector<Frame> stack;
    stack.reserve(kMaxXmlDepth + 1);

    std::string gameName, categoryName;
    int attempts = 0;
    bool sawRun = false;
    std::vector<LssSeg> segments;
    LssSeg currentSeg{};
    size_t tagCount = 0;

    auto pathIs = [&](std::initializer_list<const char*> names) -> bool {
        if (stack.size() != names.size()) return false;
        size_t idx = 0;
        for (const char* n : names) {
            if (stack[idx++].tag != n) return false;
        }
        return true;
    };

    size_t i = 0;
    const size_t n = xml.size();
    while (i < n) {
        size_t lt = xml.find('<', i);
        std::string_view chunk = xml.substr(i, (lt == std::string_view::npos ? n : lt) - i);
        if (!stack.empty() && !chunk.empty()) {
            std::string decoded;
            if (!lss::XmlUnescape(chunk, decoded)) return fail("Invalid XML entity in text");
            if (stack.back().text.size() + decoded.size() <= 65536) stack.back().text += decoded;
        } else if (stack.empty() && !lss::TrimAscii(chunk).empty()) {
            return fail("Unexpected text outside root element");
        }
        if (lt == std::string_view::npos) break;
        i = lt;

        if (i + 1 >= n) return fail("Truncated XML tag");
        if (xml.substr(i, 4) == "<!--") {
            size_t end = xml.find("-->", i + 4);
            if (end == std::string_view::npos) return fail("Unclosed XML comment");
            i = end + 3;
            continue;
        }
        if (xml.substr(i, 9) == "<![CDATA[") {
            if (stack.empty()) return fail("CDATA outside root element");
            size_t end = xml.find("]]>", i + 9);
            if (end == std::string_view::npos) return fail("Unclosed CDATA section");
            std::string_view cdata = xml.substr(i + 9, end - (i + 9));
            if (stack.back().text.size() + cdata.size() <= 65536) stack.back().text.append(cdata);
            i = end + 3;
            continue;
        }
        if (xml.substr(i, 2) == "<?") {
            size_t end = xml.find("?>", i + 2);
            if (end == std::string_view::npos) return fail("Unclosed XML processing instruction");
            i = end + 2;
            continue;
        }
        if (xml.substr(i, 2) == "<!") {
            // Reject entity declarations / DTD expansion attacks.
            size_t end = xml.find('>', i + 2);
            if (end == std::string_view::npos) return fail("Unclosed XML declaration");
            std::string_view decl = xml.substr(i + 2, end - (i + 2));
            if (decl.find("ENTITY") != std::string_view::npos || decl.find('[') != std::string_view::npos)
                return fail("XML DTD entities are not permitted");
            i = end + 1;
            continue;
        }

        if (++tagCount > kMaxXmlTags) return fail("LSS exceeds maximum XML element count");

        bool closing = (xml[i + 1] == '/');
        size_t p = i + (closing ? 2 : 1);
        size_t nameStart = p;
        while (p < n && lss::IsNameChar(static_cast<unsigned char>(xml[p]))) ++p;
        if (p == nameStart) return fail("Malformed XML element name");
        std::string_view tagName = xml.substr(nameStart, p - nameStart);

        if (closing) {
            while (p < n && static_cast<unsigned char>(xml[p]) <= 0x20) ++p;
            if (p >= n || xml[p] != '>') return fail("Malformed closing tag");
            if (stack.empty() || stack.back().tag != tagName) return fail("Mismatched closing XML tag");

            const std::string& val = stack.back().text;
            if (pathIs({"Run", "GameName"})) {
                gameName = std::string(lss::TrimAscii(val));
            } else if (pathIs({"Run", "CategoryName"})) {
                categoryName = std::string(lss::TrimAscii(val));
            } else if (pathIs({"Run", "AttemptCount"})) {
                int64_t a = 0;
                auto trimmed = lss::TrimAscii(val);
                if (!trimmed.empty()) {
                    if (!detail::ParseI64(trimmed, 0, 1000000000LL, a)) return fail("Invalid AttemptCount");
                    attempts = static_cast<int>(a);
                }
            } else if (pathIs({"Run", "Segments", "Segment", "Name"})) {
                currentSeg.name = lss::TrimAscii(val);
            } else if (pathIs({"Run", "Segments", "Segment", "SplitTimes", "SplitTime", "RealTime"})) {
                if (stack[4].splitTimeName == "Personal Best" && !lss::ParseLssTime(val, currentSeg.pbReal))
                    return fail("Invalid Personal Best RealTime");
            } else if (pathIs({"Run", "Segments", "Segment", "SplitTimes", "SplitTime", "GameTime"})) {
                if (stack[4].splitTimeName == "Personal Best" && !lss::ParseLssTime(val, currentSeg.pbGame))
                    return fail("Invalid Personal Best GameTime");
            } else if (pathIs({"Run", "Segments", "Segment", "BestSegmentTime", "RealTime"})) {
                if (!lss::ParseLssTime(val, currentSeg.bestReal)) return fail("Invalid BestSegmentTime RealTime");
            } else if (pathIs({"Run", "Segments", "Segment", "BestSegmentTime", "GameTime"})) {
                if (!lss::ParseLssTime(val, currentSeg.bestGame)) return fail("Invalid BestSegmentTime GameTime");
            } else if (pathIs({"Run", "Segments", "Segment"})) {
                if (segments.size() >= kMaxLssSegments) return fail("LSS exceeds 4096 segment limit");
                segments.push_back(std::move(currentSeg));
                currentSeg = LssSeg{};
            }

            stack.pop_back();
            i = p + 1;
            continue;
        }

        // Opening tag: parse optional attributes and trailing '>' or '/>'.
        std::string splitAttrName;
        bool selfClosing = false;
        while (p < n) {
            while (p < n && static_cast<unsigned char>(xml[p]) <= 0x20) ++p;
            if (p >= n) return fail("Unclosed opening tag");
            if (xml[p] == '>') { ++p; break; }
            if (xml[p] == '/' && p + 1 < n && xml[p + 1] == '>') {
                selfClosing = true;
                p += 2;
                break;
            }
            size_t attrStart = p;
            while (p < n && lss::IsNameChar(static_cast<unsigned char>(xml[p]))) ++p;
            if (p == attrStart) return fail("Malformed XML attribute name");
            std::string_view attrName = xml.substr(attrStart, p - attrStart);
            while (p < n && static_cast<unsigned char>(xml[p]) <= 0x20) ++p;
            if (p >= n || xml[p] != '=') return fail("Missing '=' in XML attribute");
            ++p;
            while (p < n && static_cast<unsigned char>(xml[p]) <= 0x20) ++p;
            if (p >= n || (xml[p] != '"' && xml[p] != '\'')) return fail("Unquoted XML attribute");
            char quote = xml[p++];
            size_t valStart = p;
            size_t valEnd = xml.find(quote, valStart);
            if (valEnd == std::string_view::npos) return fail("Unclosed XML attribute quote");
            std::string decodedAttr;
            if (!lss::XmlUnescape(xml.substr(valStart, valEnd - valStart), decodedAttr))
                return fail("Invalid entity in XML attribute");
            if (tagName == "SplitTime" && attrName == "name") splitAttrName = std::move(decodedAttr);
            p = valEnd + 1;
        }

        if (stack.empty()) {
            if (sawRun || tagName != "Run") return fail("Root element must be a single <Run>");
            sawRun = true;
        }
        if (static_cast<int>(stack.size()) + 1 > kMaxXmlDepth) return fail("LSS exceeds depth limit of 32");

        if (stack.size() == 2 && stack[0].tag == "Run" && stack[1].tag == "Segments" && tagName == "Segment") {
            currentSeg = LssSeg{};
            if (selfClosing) {
                if (segments.size() >= kMaxLssSegments) return fail("LSS exceeds 4096 segment limit");
                segments.push_back(std::move(currentSeg));
            }
        }

        if (!selfClosing) {
            stack.push_back(Frame{std::string(tagName), std::move(splitAttrName), {}});
        }
        i = p;
    }

    if (!sawRun) return fail("Missing <Run> root element");
    if (!stack.empty()) return fail("Unclosed XML element");

    Route imported;
    imported.title = !categoryName.empty() ? categoryName : gameName;
    imported.key = !outRoute.key.empty() ? outRoute.key : (!imported.title.empty() ? imported.title : "imported");
    imported.attempts = attempts;
    imported.complete = true;
    imported.segments.reserve(segments.size());

    Run pbRun, gold;
    pbRun.mode = gold.mode = std::string(mode);
    bool anyPb = false, anyGold = false;
    for (const auto& seg : segments) {
        imported.segments.push_back(seg.name);
        const bool pb = seg.pbReal || seg.pbGame;
        const bool best = seg.bestReal || seg.bestGame;
        anyPb |= pb;
        anyGold |= best;
        pbRun.times.push_back(pb ? SegmentTime{true, seg.pbReal.value_or(-1), seg.pbGame.value_or(-1)}
                                 : SegmentTime{});
        gold.times.push_back(best ? SegmentTime{true, seg.bestReal.value_or(-1), seg.bestGame.value_or(-1), true}
                                  : SegmentTime{});
    }
    if (anyGold) imported.AddRun(std::move(gold));
    if (anyPb) {
        pbRun.finished = !segments.empty() && pbRun.times.back().reached;
        imported.AddRun(std::move(pbRun));
    }

    outRoute = std::move(imported);
    return true;
}

inline bool LoadLssFile(const std::filesystem::path& path, Route& outRoute,
                        std::string_view mode = kModeEveryFrame, std::string* err = nullptr) {
    std::string raw;
    if (!detail::ReadRawBytes(path, raw, err)) return false;
    return ImportLss(raw, outRoute, mode, err);
}

inline bool SaveLssFile(const std::filesystem::path& path, const Route& route,
                        std::string_view mode = kModeEveryFrame, std::string* err = nullptr) {
    std::error_code ec;
    if (route.segments.empty() && (std::filesystem::exists(path, ec) || ec)) {
        if (err) *err = "Refusing to overwrite existing LSS file with empty history";
        return false;
    }
    const auto xml = ExportLss(route, mode);
    if (xml.empty()) {
        if (err) *err = "Invalid UTF-8 or forbidden XML character";
        return false;
    }
    return detail::AtomicWriteText(path, xml, err);
}

} // namespace ub::splits
