// Profile APIs can silently substitute the path or use the wrong encoding.
// Cache reads between page openings. Re-read before edits to preserve unrelated changes.
#pragma once
#include "paths.h"
#include "ini_text.h"

namespace ub::ini {
inline bool Equal(View v, const char* text) {
    return v.size() == strlen(text) && !_strnicmp(v.data(), text, v.size());
}
struct Location {
    size_t begin, end;
    bool section, found;
};
inline Location Find(View text, const char* section, const char* key) {
    bool inside = false;
    size_t start = 0;
    while (start < text.size()) {
        auto end = text.find('\n', start);
        if (end == text.npos) end = text.size();
        auto line = Trim(text.substr(start, end - start));
        if (line.starts_with('[')) {
            if (inside) return {start, start, true, false};
            inside = Equal(Trim(line.substr(1, line.find(']') - 1)), section);
        } else if (inside) {
            const auto eq = line.find('=');
            if (eq != line.npos && Equal(Trim(line.substr(0, eq)), key)) {
                const auto pos = size_t(line.data() - text.data());
                return {pos + eq + 1, pos + line.size(), true, true};
            }
        }
        start = end + 1;
    }
    return {text.size(), text.size(), inside, false};
}
struct Handle {
    HANDLE h;
    bool discard = false;
    ~Handle() {
        if (h != INVALID_HANDLE_VALUE) {
            DWORD error = GetLastError();
            if (discard) {
                FILE_DISPOSITION_INFO remove{TRUE};
                SetFileInformationByHandle(h, FileDispositionInfo, &remove, sizeof remove);
            }
            CloseHandle(h);
            SetLastError(error);
        }
    }
};

// Only one reload or edit at a time. Ordinary reads can use the previous
// complete text while the new file is being read or written.
struct EditLock {
    SRWLOCK& lock;
    explicit EditLock(SRWLOCK& l) : lock(l) { AcquireSRWLockExclusive(&lock); }
    ~EditLock() { ReleaseSRWLockExclusive(&lock); }
};

class File {
    static constexpr DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    struct Stamp {
        DWORD size = MAXDWORD;
        FILETIME written{};
        bool Read(HANDLE f) {
            BY_HANDLE_FILE_INFORMATION info;
            if (!GetFileInformationByHandle(f, &info)) return false;
            if (info.nFileSizeHigh || info.nFileSizeLow > maxFileBytes) {
                SetLastError(ERROR_FILE_TOO_LARGE);
                return false;
            }
            size = info.nFileSizeLow;
            written = info.ftLastWriteTime;
            return true;
        }
        bool Matches(DWORD bytes, FILETIME time) const {
            return size == bytes && CompareFileTime(&written, &time) == 0;
        }
    } stamp;
    SRWLOCK edit = SRWLOCK_INIT, lock = SRWLOCK_INIT;
    std::string content;

    static bool Bytes(HANDLE file, std::string& bytes, Stamp& before) {
        if (!before.Read(file)) return false;
        bytes.resize(before.size);
        DWORD read;
        Stamp after;
        if (!ReadFile(file, bytes.data(), before.size, &read, nullptr) || !after.Read(file)) return false;
        if (read == before.size && before.Matches(after.size, after.written)) return true;
        SetLastError(ERROR_RETRY);
        return false;
    }
    bool Load(std::string& bytes, Stamp& info) const {
        Handle f{CreateFileW(name, GENERIC_READ, share, nullptr, OPEN_EXISTING, 0, nullptr)};
        return f.h != INVALID_HANDLE_VALUE && Bytes(f.h, bytes, info);
    }
    void Publish(Text& text, const Stamp& info) {
        stamp = info;
        AcquireSRWLockExclusive(&lock);
        content.swap(text.content);
        ReleaseSRWLockExclusive(&lock);
    }
    bool Refresh(bool startup) try {
        EditLock guard(edit);
        if (!startup) {
            WIN32_FILE_ATTRIBUTE_DATA info;
            if (!GetFileAttributesExW(name, GetFileExInfoStandard, &info)) return false;
            if (!info.nFileSizeHigh && stamp.Matches(info.nFileSizeLow, info.ftLastWriteTime)) return true;
        }
        std::string bytes;
        Stamp info;
        // The one DllMain wait: an editor or sync tool may briefly lock
        // the INI. Early hooks need the player's choices before installation.
        // Reserve a Windows timer tick within the 32 ms startup budget.
        const double until = startup ? Now() + .032 : 0;
        while (!Load(bytes, info)) {
            DWORD error = GetLastError();
            if (!startup || (error != ERROR_SHARING_VIOLATION && error != ERROR_LOCK_VIOLATION) ||
                Now() + .016 >= until) return false;
            Sleep(1);
            if (Now() >= until) return false;
        }
        Text text;
        if (!text.Decode(bytes)) return false;
        Publish(text, info);
        return true;
    } catch (const std::exception&) { SetLastError(ERROR_OUTOFMEMORY); return false; }

    static bool Store(HANDLE file, const std::string& bytes, bool inPlace) {
        // The normal save starts with a new, empty temporary file. Only an
        // in-place update (including rollback) has to rewind and trim a tail.
        if (inPlace && !SetFilePointerEx(file, {}, nullptr, FILE_BEGIN)) return false;
        DWORD count;
        if (!WriteFile(file, bytes.data(), DWORD(bytes.size()), &count, nullptr)) return false;
        if (count != bytes.size()) { SetLastError(ERROR_WRITE_FAULT); return false; }
        return (!inPlace || SetEndOfFile(file)) && FlushFileBuffers(file);
    }
    bool InPlace(const std::string& original, const std::string& bytes, Stamp& saved) const {
        Handle f{CreateFileW(name, GENERIC_READ | GENERIC_WRITE, share, nullptr, OPEN_EXISTING, 0, nullptr)};
        if (f.h == INVALID_HANDLE_VALUE) return false;
        // Check the actual bytes again on the handle we will write. Keep the
        // exact old encoding, including any BOM, for a partial-write rollback.
        Stamp info;
        std::string current;
        if (!Bytes(f.h, current, info)) return false;
        if (current != original) { SetLastError(ERROR_RETRY); return false; }
        if (Store(f.h, bytes, true)) {
            saved.Read(f.h);
            return true;
        }
        DWORD error = GetLastError();
        if (!Store(f.h, original, true)) Log("settings: could not restore unbound.ini after a failed write, error %lu", GetLastError());
        SetLastError(error);
        return false;
    }
    bool Replace(const std::string& original, bool existed, const std::string& bytes, Stamp& saved) const {
        paths::Path temp;
        if (_snwprintf_s(temp, _TRUNCATE, L"%ls.%lu.tmp", name, GetCurrentProcessId()) < 0) return false;
        Handle output{CreateFileW(temp, GENERIC_WRITE | FILE_READ_ATTRIBUTES | DELETE, FILE_SHARE_DELETE,
                                  nullptr, CREATE_NEW, 0, nullptr), true};
        if (output.h == INVALID_HANDLE_VALUE || !Store(output.h, bytes, false)) return false;

        // An editor may have saved while the temporary file was being
        // written. Compare the bytes even when size and time still match.
        if (existed) {
            Stamp info;
            std::string current;
            if (!Load(current, info)) return false;
            if (current != original) { SetLastError(ERROR_RETRY); return false; }
        }
        // If the INI was missing, never overwrite one created in the meantime.
        if (MoveFileExW(temp, name, existed ? MOVEFILE_REPLACE_EXISTING : 0)) {
            output.discard = false;
            // The path could already refer to an editor's replacement.
            // Only associate our bytes with the stamp of our own handle.
            saved.Read(output.h);
            return true;
        }
        DWORD error = GetLastError();
        if (existed && (error == ERROR_SHARING_VIOLATION || error == ERROR_ACCESS_DENIED))
            return InPlace(original, bytes, saved);
        if (!existed && (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS)) SetLastError(ERROR_RETRY);
        return false;
    }
    bool WriteOnce(const char* section, const char* key, const char* value) {
        Text t;
        Stamp info;
        std::string original;
        const bool existed = Load(original, info);
        if (!existed && GetLastError() != ERROR_FILE_NOT_FOUND) return false;
        if (!t.Decode(original)) return false;
        auto& body = t.content;
        auto at = Find(body, section, key);
        if (at.found) body.replace(at.begin, at.end - at.begin, value);
        else {
            std::string line;
            if (at.begin && body[at.begin-1] != '\n') line = "\r\n";
            if (!at.section) line += std::string("[") + section + "]\r\n";
            line += std::string(key) + "=" + value + "\r\n";
            body.insert(at.begin, line);
        }
        std::string bytes;
        Stamp saved;
        if (!t.Encode(bytes)) return false;
        if (bytes.size() > maxFileBytes) { SetLastError(ERROR_FILE_TOO_LARGE); return false; }
        if (!Replace(original, existed, bytes, saved)) return false;
        Publish(t, saved);
        return true;
    }
public:
    paths::Path name{};
    void Open() {
        if (!Refresh(true)) Log("settings: cannot read unbound.ini, using defaults");
    }
    bool Reload() { return Refresh(false); }

    bool Read(const char* section, const char* key, const char* fallback, char* out, size_t cap, bool raw) {
        if (!cap) return false;
        AcquireSRWLockShared(&lock);
        auto at = Find(content, section, key);
        View value(fallback);
        if (at.found) {
            const auto field = View(content).substr(at.begin, at.end - at.begin);
            value = raw ? Trim(field) : Value(field);
        }
        const bool tooLong = value.size() >= cap;
        if (tooLong) value = fallback;
        size_t n = value.size() < cap ? value.size() : 0;
        if (n) memcpy(out, value.data(), n);
        out[n] = 0;
        ReleaseSRWLockShared(&lock);
        if (tooLong) Log("settings: %s.%s too long, ignored", section, key);
        return at.found && !tooLong;
    }

    bool Writable() const {
        Handle file{CreateFileW(name, GENERIC_READ | GENERIC_WRITE, share, nullptr, OPEN_EXISTING, 0, nullptr)};
        return file.h != INVALID_HANDLE_VALUE;
    }
    bool Write(const char* section, const char* key, const char* value) try {
        EditLock guard(edit);
        // Reapply just this key to the latest file. Stop after two retries
        // if another writer is still changing it.
        for (int retries = 0; ; ++retries) {
            if (WriteOnce(section, key, value)) return true;
            if (GetLastError() != ERROR_RETRY || retries == 2) return false;
        }
    } catch (const std::exception&) { SetLastError(ERROR_OUTOFMEMORY); return false; }
};
}
