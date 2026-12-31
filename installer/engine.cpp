#include "engine.h"
#include "ini_merge.h"
#include "manifest.h"
#include "resource.h"
#include "util.h"
#include "../src/render/city_cache.h"
#include "../src/core/ini_text.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>

namespace ub_inst {

namespace {

void Emit(ActionResult& res, const ProgressFn& cb, int pct, const std::wstring& msg, bool isWarning = false) {
    res.logs.push_back(msg);
    if (isWarning) res.warnings.push_back(msg);
    if (cb) cb(pct, msg);
}

// Deterministic pause hook used ONLY by automated tests to kill the process between steps.
void MaybePauseForTest(int completedStep, ActionResult& res, const ProgressFn& cb) {
#ifdef UB_INSTALLER_TEST
    wchar_t stepBuf[32]{};
    DWORD n = GetEnvironmentVariableW(L"UNBOUND_TEST_PAUSE_STEP", stepBuf, static_cast<DWORD>(std::size(stepBuf)));
    if (n == 0 || n >= std::size(stepBuf)) return;
    int targetStep = _wtoi(stepBuf);
    if (targetStep != completedStep) return;

    wchar_t markerPath[4096]{};
    DWORD mn = GetEnvironmentVariableW(L"UNBOUND_TEST_PAUSE_MARKER", markerPath, static_cast<DWORD>(std::size(markerPath)));
    if (mn > 0 && mn < std::size(markerPath)) {
        std::string txt = "PAUSED_AFTER_STEP=" + std::to_string(completedStep) + "\n";
        WriteFileAtomic(markerPath, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(txt.data()), txt.size()));
    }
    Emit(res, cb, 0, L"TEST_PAUSED_AFTER_STEP=" + std::to_wstring(completedStep));
    // Wait until the test harness terminates us or takes the marker away (safety cap 60s).
    for (int i = 0; i < 600 && (!mn || FileExists(markerPath)); ++i) Sleep(100);
#else
    (void)completedStep; (void)res; (void)cb;
#endif
}

ActionResult Fail(ActionResult& res, const ProgressFn& cb, ExitCode code, const std::wstring& why) {
    res.exitCode = code;
    res.summary = why;
    Emit(res, cb, 100, L"ERROR: " + why);
    return res;
}

// One setup at a time in a folder. Windows removes the file with its handle, also when the setup is killed.
struct FolderLock {
    HANDLE h;
    explicit FolderLock(const std::wstring& backupRoot)
        : h(CreateFileW(ToExtendedPath(JoinPath(backupRoot, L"lock")).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_FLAG_DELETE_ON_CLOSE, nullptr)) {}
    ~FolderLock() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
};
std::wstring LockedText(DWORD err) {
    return L"Cannot create unbound_backup\\lock (" + FormatWin32Error(err) + L"). Another setup may be working on this folder. Try again when it is done.";
}

// The selected game may itself be on another drive. Its private installer
// directories must not redirect writes or removals into another tree.
bool CheckPrivateDirs(const std::wstring& bins, std::wstring& error) {
    for (auto name : {L"unbound", L"unbound_backup"}) {
        auto path = JoinPath(bins, name);
        DWORD attr = GetFileAttributesW(ToExtendedPath(path).c_str());
        if (attr == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND) continue;
        if (!(attr & FILE_ATTRIBUTE_DIRECTORY) || (attr & FILE_ATTRIBUTE_REPARSE_POINT)) {
            error = L"Setup needs a normal, accessible folder at " + path + L". Check for a file or a redirected folder there.";
            return false;
        }
    }
    return true;
}

// False: the record is there and stays unreadable. It names the files from before Unbound, so it must not count as missing.
template <class T>
bool LoadRecord(bool (*load)(const std::wstring&, T&, std::wstring&), const std::wstring& path, T& out, bool& there, std::wstring& err) {
    const auto file = ToExtendedPath(path);
    const DWORD attr = GetFileAttributesW(file.c_str());
    there = attr != INVALID_FILE_ATTRIBUTES;
    if (!there && GetLastError() == ERROR_FILE_NOT_FOUND) return true;
    if (!there || (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
        err = L"Expected an accessible record file at " + path;
        return false;
    }
    // A readable record may still be held without delete sharing. Check
    // before removing any installed files, as the final rename needs it.
    HANDLE h = CreateFileW(file.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    else if (GetLastError() == ERROR_SHARING_VIOLATION) {
        err = L"Close the program using " + path + L" and try again.";
        return false;
    }
    for (int i = 0; there && !load(path, out, err); ++i) { // a scanner may hold it for a moment
        if (i == 10) {
            err += L" Nothing was changed. Check " + path + L" and try again. Keep the record and original files together in unbound_backup.";
            return false;
        }
        Sleep(100);
    }
    return true;
}

std::string AllocateBackupSlot(const std::wstring& backupRoot) {
    std::string stamp = UtcCompactNow();
    for (int seq = 1; seq <= 9999; ++seq) {
        char buf[64];
        snprintf(buf, sizeof(buf), "%s_%03d", stamp.c_str(), seq);
        std::wstring slotDir = JoinPath(backupRoot, Utf8ToWide(buf));
        if (!DirExists(slotDir) && !FileExists(slotDir)) {
            return std::string(buf);
        }
    }
    return stamp + "_extra";
}

void CleanupTempFilesInDir(const std::wstring& dir, std::initializer_list<std::wstring_view> targets) {
    std::vector<std::wstring> files, dirs;
    if (!ListDirEntries(dir, files, dirs)) return;
    for (const auto& f : files) {
        // Only the exact <target>.unbound_tmp_<pid>_<ticks> form used in util.cpp.
        constexpr std::wstring_view marker = L".unbound_tmp_";
        const std::wstring_view name = f;
        auto pos = name.find(marker);
        if (pos == name.npos || std::find(targets.begin(), targets.end(), name.substr(0, pos)) == targets.end()) continue;
        auto suffix = name.substr(pos + marker.size());
        auto sep = suffix.find_first_not_of(L"0123456789");
        if (sep > 0 && sep <= 10 && suffix[sep] == L'_' && sep + 1 < suffix.size() &&
            suffix.size() <= sep + 21 && suffix.find_first_not_of(L"0123456789", sep + 1) == name.npos)
            DeleteFileSafe(JoinPath(dir, f));
    }
}

void CleanupTempFiles(const std::wstring& bins) {
    CleanupTempFilesInDir(bins, {L"dinput8.dll", L"unbound.ini", L"city.exe", L"framerate-mod.ini"});
    CleanupTempFilesInDir(JoinPath(bins, L"unbound"), {L"d3d9.dll", L"OpenAL32.dll", L"sound.conf", L"LICENSES.txt",
        L"upscale64.exe", L"amd_fidelityfx_loader_vk.dll", L"amd_fidelityfx_upscaler_vk.dll"});
    CleanupTempFilesInDir(JoinPath(bins, L"unbound_backup"), {L"manifest.json", L"pending.json", L"UnboundSetup.exe"});
}

void RemoveGameLog(const std::wstring& path, ActionResult& res, const ProgressFn& cb) {
    if (!FileExists(path)) return;
    HANDLE h = CreateFileW(ToExtendedPath(path).c_str(), GENERIC_READ | DELETE, 0, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    bool removed = false;
    if (h != INVALID_HANDLE_VALUE) {
        char header[64];
        DWORD n = 0;
        if (ReadFile(h, header, sizeof(header), &n, nullptr)) {
            const std::string_view line(header, n);
            const auto end = line.find("\r\n");
            FILE_DISPOSITION_INFO remove{TRUE};
            if (line.starts_with("Unbound ") && end != line.npos && end > 8 &&
                line.find_first_not_of("0123456789.", 8) == end)
                removed = SetFileInformationByHandle(h, FileDispositionInfo, &remove, sizeof remove) != FALSE;
        }
        CloseHandle(h);
    }
    if (!removed) {
        res.keptFiles.push_back(L"unbound.log");
        Emit(res, cb, 90, L"Kept unbound.log. It is in use or could not be identified as an Unbound log.");
    }
}

void RemoveCityCache(ActionResult& res, const ProgressFn& cb) {
    wchar_t base[32768];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, _countof(base));
    if (!n || n >= _countof(base)) return Emit(res, cb, 91, L"WARNING: Prepared maps kept, LOCALAPPDATA is not set.", true);
    const auto parent = JoinPath(base, L"Unbound");
    const auto cache = JoinPath(parent, L"city");
    for (const auto& dir : {parent, cache}) {
        const DWORD attr = GetFileAttributesW(ToExtendedPath(dir).c_str());
        if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) return Emit(res, cb, 91, L"No prepared maps in " + cache);
        if (attr & FILE_ATTRIBUTE_REPARSE_POINT) return Emit(res, cb, 91, L"WARNING: Prepared maps kept, this folder leads somewhere else: " + dir, true);
    }
    std::vector<std::wstring> files, dirs;
    if (!ListDirEntries(cache, files, dirs)) return Emit(res, cb, 91, L"WARNING: Prepared maps kept, cannot read " + cache, true);
    for (const auto& name : files) {
        if (!ub::city::RemoveCacheFile(ToExtendedPath(JoinPath(cache, name)).c_str(), name, false))
            Emit(res, cb, 91, L"WARNING: Could not check or remove city file " + name, true);
    }
    if (RemoveEmptyDir(cache)) Emit(res, cb, 91, L"Removed prepared maps and empty city folder.");
    else Emit(res, cb, 91, L"Kept remaining files in " + cache);
}

bool HasBackupRecord(const std::vector<BackupRecord>& list, const std::string& id, const std::string& origRel) {
    std::string lowId = ToLowerA(id);
    std::string lowOrig = ToLowerA(origRel);
    for (const auto& b : list) {
        if (ToLowerA(b.id) == lowId && ToLowerA(b.originalRelPath) == lowOrig) return true;
    }
    return false;
}

void FoldPendingIntoManifest(Manifest& m, const PendingJournal& pj) {
    for (const auto& b : pj.backups) {
        if (!HasBackupRecord(m.backups, b.id, b.originalRelPath)) {
            m.backups.push_back(b);
        }
    }
    for (const auto& wf : pj.writtenFiles) {
        if (!FindFile(m.installedFiles, wf.relPath, wf.sha256)) m.installedFiles.push_back(wf);
    }
}

// A file under a name of ours that we did not write. When the name is on our list, another content means that the player changed our file. But
// dinput8.dll is another mod's then, and what already waits in a backup to come back was never replaced.
bool FromBeforeUnbound(const Manifest& m, const std::string& rel, const std::string& sha) {
    if (FindFile(m.installedFiles, rel, sha)) return false;
    if (rel == "dinput8.dll" || !FindFile(m.installedFiles, rel)) return true;
    return std::any_of(m.backups.begin(), m.backups.end(), [&](const BackupRecord& b) {
        return b.restoreOnUninstall && b.originalRelPath == rel && b.sha256 == sha;
    });
}

bool BackupSingleFile(const std::wstring& binariesDir,
                      const std::wstring& backupRoot,
                      const std::string& slotId,
                      const std::string& origRelJson,
                      const std::string& reason,
                      bool restoreOnUninstall,
                      BackupRecord& outRec,
                      std::wstring& outErr) {
    std::wstring srcPath = JoinPath(binariesDir, JsonToRelPath(origRelJson));
    if (!FileExists(srcPath)) {
        outErr = L"Source file does not exist for backup: " + Utf8ToWide(origRelJson);
        return false;
    }

    std::string origSha;
    uint64_t origSize = 0;
    DWORD err = 0;
    if (!Sha256File(srcPath, origSha, &origSize, &err)) {
        outErr = L"Failed to hash " + Utf8ToWide(origRelJson) + L" before backup: " + FormatWin32Error(err);
        return false;
    }

    std::string backupRelJson = slotId + "/" + origRelJson;
    std::wstring dstPath = JoinPath(backupRoot, JsonToRelPath(backupRelJson));

    // Never overwrite an older backup file.
    if (FileExists(dstPath)) {
        outErr = L"Refusing to overwrite existing backup file: " + Utf8ToWide(backupRelJson);
        return false;
    }

    if (!CopyFileAtomic(srcPath, dstPath, &err, false)) {
        outErr = L"Failed to copy " + Utf8ToWide(origRelJson) + L" to backup: " + FormatWin32Error(err);
        return false;
    }
    ClearReadOnly(dstPath);

    std::string copySha;
    uint64_t copySize = 0;
    if (!Sha256File(dstPath, copySha, &copySize, &err) || copySha != origSha || copySize != origSize) {
        outErr = L"Backup checksum verification failed for " + Utf8ToWide(origRelJson);
        return false;
    }

    outRec.id                 = slotId;
    outRec.originalRelPath    = origRelJson;
    outRec.backupRelPath      = backupRelJson;
    outRec.size               = origSize;
    outRec.sha256             = origSha;
    outRec.date               = UtcIso8601Now();
    outRec.reason             = reason;
    outRec.restoreOnUninstall = restoreOnUninstall;
    return true;
}

bool WriteRegSz(HKEY hKey, const wchar_t* name, const std::wstring& value) {
    DWORD cb = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    return RegSetValueExW(hKey, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), cb) == ERROR_SUCCESS;
}

bool WriteRegDword(HKEY hKey, const wchar_t* name, DWORD value) {
    return RegSetValueExW(hKey, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value)) == ERROR_SUCCESS;
}

std::wstring StoredSetup(const std::wstring& backupRoot) { return JoinPath(backupRoot, L"UnboundSetup.exe"); }

// What the Windows Settings entry starts. An older one would take a newer Unbound back.
bool StoreSetup(const std::wstring& storedExe, std::wstring& outErr) {
    const std::wstring selfExe = GetSelfExePath();
    DWORD err = 0;
    if (selfExe.empty() || PathEqualsInsensitive(selfExe, storedExe) || CopyFileAtomic(selfExe, storedExe, &err)) return true;
    outErr = L"Could not copy installer into unbound_backup for Windows Settings entry: " + FormatWin32Error(err);
    return false;
}

bool RegisterWindowsUninstallEntry(const std::wstring& gameRoot,
                                   const std::wstring& backupRoot,
                                   bool allUsers,
                                   uint64_t totalBytes,
                                   std::string& outHive,
                                   std::wstring& outErr) {
    const std::wstring storedExe = StoredSetup(backupRoot);
    if (!StoreSetup(storedExe, outErr)) return false;

    HKEY rootHive = (allUsers && IsProcessElevated()) ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    outHive = (rootHive == HKEY_LOCAL_MACHINE) ? "HKLM" : "HKCU";

    HKEY hKey = nullptr;
    LONG rc = RegCreateKeyExW(rootHive, kUninstallRegKey, 0, nullptr, REG_OPTION_NON_VOLATILE,
                              KEY_WRITE, nullptr, &hKey, nullptr);
    if (rc != ERROR_SUCCESS) {
        outErr = L"Could not create Windows Settings uninstall registry key: " + FormatWin32Error(static_cast<DWORD>(rc));
        return false;
    }

    std::wstring cleanRoot = StripExtendedPrefix(gameRoot);
    std::wstring cleanExe  = StripExtendedPrefix(storedExe);
    std::wstring uninstallCmd      = L"\"" + cleanExe + L"\" /uninstall /dir \"" + cleanRoot + L"\"";
    std::wstring quietUninstallCmd = L"\"" + cleanExe + L"\" /uninstall /quiet /dir \"" + cleanRoot + L"\"";
    std::wstring modifyCmd         = L"\"" + cleanExe + L"\" /repair /dir \"" + cleanRoot + L"\"";
    DWORD estKb = static_cast<DWORD>(std::max<uint64_t>(1, (totalBytes + 1023) / 1024));

    bool ok = WriteRegSz(hKey, L"DisplayName", kAppTitle) &&
              WriteRegSz(hKey, L"DisplayVersion", kAppVersion) &&
              WriteRegSz(hKey, L"Publisher", kPublisher) &&
              WriteRegSz(hKey, L"InstallLocation", cleanRoot) &&
              WriteRegSz(hKey, L"DisplayIcon", cleanExe) &&
              WriteRegSz(hKey, L"UninstallString", uninstallCmd) &&
              WriteRegSz(hKey, L"QuietUninstallString", quietUninstallCmd) &&
              WriteRegSz(hKey, L"ModifyPath", modifyCmd) &&
              WriteRegDword(hKey, L"NoModify", 0) &&
              WriteRegDword(hKey, L"NoRepair", 0) &&
              WriteRegDword(hKey, L"EstimatedSize", estKb);
    RegCloseKey(hKey);
    if (!ok) {
        outErr = L"Failed to write one or more uninstall registry values.";
        return false;
    }
    return true;
}

void RemoveWindowsUninstallEntry(const std::string& hive, ActionResult& res, const ProgressFn& cb) {
    if (hive.empty()) return;
    HKEY rootHive = (hive == "HKLM") ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    LONG rc = RegDeleteTreeW(rootHive, kUninstallRegKey);
    if (rc == ERROR_SUCCESS) {
        Emit(res, cb, 92, L"Removed Windows Settings uninstall entry (" + Utf8ToWide(hive) + L").");
    } else if (rc != ERROR_FILE_NOT_FOUND && rc != ERROR_PATH_NOT_FOUND) {
        Emit(res, cb, 92, L"WARNING: Could not remove Windows Settings uninstall entry (" + Utf8ToWide(hive) + L"): " +
             FormatWin32Error(static_cast<DWORD>(rc)), true);
    }
}

// An empty filter means all files. A failed read or delete stays retryable.
bool RemoveInstalled(const GameInspection& info, const Manifest& manifest, const std::set<std::string>& only,
                     std::set<std::string>& keptLowerPaths, std::vector<FileRecord>& left,
                     ActionResult& res, const ProgressFn& cb) {
    std::set<std::string> seen;
    bool ioError = false;

    for (const auto& f : manifest.installedFiles) {
        if (!only.empty() && !only.contains(ToLowerA(f.relPath))) continue;
        if (!seen.insert(ToLowerA(f.relPath)).second) continue;
        auto keepForNext = [&] {
            ioError = true;
            keptLowerPaths.insert(ToLowerA(f.relPath));
            for (const auto& r : manifest.installedFiles) if (ToLowerA(r.relPath) == ToLowerA(f.relPath)) left.push_back(r);
        };
        std::wstring full = JoinPath(info.binariesDir, JsonToRelPath(f.relPath));
        if (!FileExists(full)) {
            Emit(res, cb, 35, L"Already absent: " + Utf8ToWide(f.relPath));
            continue;
        }
        std::string curSha;
        DWORD hashErr = 0;
        if (!Sha256File(full, curSha, nullptr, &hashErr)) {
            Emit(res, cb, 35, L"ERROR: Could not read " + Utf8ToWide(f.relPath) + L": " + FormatWin32Error(hashErr));
            keepForNext();
            continue;
        }
        if (!FindFile(manifest.installedFiles, f.relPath, curSha)) {
            Emit(res, cb, 40, L"WARNING: File was modified after install — kept instead of deleting: " + Utf8ToWide(f.relPath), true);
            res.keptFiles.push_back(Utf8ToWide(f.relPath));
            keptLowerPaths.insert(ToLowerA(f.relPath));
            continue;
        }
        DWORD delErr = 0;
        if (!DeleteFileSafe(full, &delErr)) {
            Emit(res, cb, 45, L"ERROR: Failed to delete " + Utf8ToWide(f.relPath) + L": " + FormatWin32Error(delErr));
            keepForNext();
            continue;
        }
        Emit(res, cb, 45, L"Removed unmodified file: " + Utf8ToWide(f.relPath));
    }

    return !ioError;
}

// Changing parts and uninstalling share the same restoration rules.
void RestoreBackups(const GameInspection& info, const std::wstring& backupRoot, const Manifest& manifest,
                    const std::set<std::string>& only, std::set<std::string>& restored,
                    bool& ioError, bool& integrityError, ActionResult& res, const ProgressFn& cb) {
    // The newest file that is not ours comes back: another mod may have been updated since Unbound came.
    std::vector<size_t> toRestoreIdx;
    std::set<std::string> seenRestoreRel;
    for (size_t i = manifest.backups.size(); i-- > 0;) {
        const auto& b = manifest.backups[i];
        if (b.restoreOnUninstall && (only.empty() || only.contains(ToLowerA(b.originalRelPath))) && seenRestoreRel.insert(ToLowerA(b.originalRelPath)).second) toRestoreIdx.push_back(i);
    }

    for (size_t idx : toRestoreIdx) {
        const auto& b = manifest.backups[idx];
        std::wstring backupPath = JoinPath(backupRoot, JsonToRelPath(b.backupRelPath));
        std::wstring dstPath    = JoinPath(info.binariesDir, JsonToRelPath(b.originalRelPath));

        if (!FileExists(backupPath)) {
            Emit(res, cb, 70, L"ERROR: Backup file missing: unbound_backup\\" + JsonToRelPath(b.backupRelPath));
            integrityError = true;
            continue;
        }
        std::string bakSha;
        uint64_t bakSize = 0;
        DWORD err = 0;
        if (!Sha256File(backupPath, bakSha, &bakSize, &err)) {
            Emit(res, cb, 70, L"ERROR: Could not read unbound_backup\\" + JsonToRelPath(b.backupRelPath) + L": " + FormatWin32Error(err));
            ioError = true;
            continue;
        }
        if (ToLowerA(bakSha) != ToLowerA(b.sha256) || bakSize != b.size) {
            Emit(res, cb, 70, L"ERROR: Backup checksum mismatch for " + Utf8ToWide(b.originalRelPath) +
                 L" (unbound_backup\\" + JsonToRelPath(b.backupRelPath) + L") — refusing to restore corrupted backup.");
            integrityError = true;
            continue;
        }

        // If an unexpected/user-modified file is still at dstPath, do NOT overwrite it!
        if (FileExists(dstPath)) {
            std::string existingSha;
            if (Sha256File(dstPath, existingSha) && ToLowerA(existingSha) == ToLowerA(b.sha256)) {
                Emit(res, cb, 75, L"Already restored: " + Utf8ToWide(b.originalRelPath));
                res.restoredFiles.push_back(Utf8ToWide(b.originalRelPath));
                restored.insert(ToLowerA(b.originalRelPath));
                continue;
            }
            Emit(res, cb, 75, L"WARNING: Kept unexpected/modified file at " + Utf8ToWide(b.originalRelPath) +
                 L"; original backup remains intact in unbound_backup\\" + JsonToRelPath(b.backupRelPath) + L".", true);
            continue;
        }

        if (!CopyFileAtomic(backupPath, dstPath, &err, false)) {
            Emit(res, cb, 78, L"ERROR: Failed to restore " + Utf8ToWide(b.originalRelPath) + L": " + FormatWin32Error(err));
            ioError = true;
            continue;
        }

        std::string restoredSha;
        if (!Sha256File(dstPath, restoredSha) || ToLowerA(restoredSha) != ToLowerA(b.sha256)) {
            Emit(res, cb, 80, L"ERROR: Restored file checksum verification failed for " + Utf8ToWide(b.originalRelPath));
            ioError = true;
            continue;
        }
        Emit(res, cb, 80, L"Restored " + Utf8ToWide(b.originalRelPath) + L" from backup (SHA-256 verified).");
        res.restoredFiles.push_back(Utf8ToWide(b.originalRelPath));
        restored.insert(ToLowerA(b.originalRelPath));
    }
}

ActionResult RunInstallOrRepair(const ActionOptions& opt, const ProgressFn& cb) {
    ActionResult res;
    const bool isRepair = (opt.action == ActionKind::Repair);

    Emit(res, cb, 5, L"Inspecting game folder...");
    GameInspection info = InspectGameFolder(opt.gameDir);
    if (!info.exeFound) {
        res.exitCode = kExitNotFound;
        res.summary = info.exeStatusText;
        Emit(res, cb, 100, L"ERROR: " + res.summary);
        return res;
    }
    if (!info.exeVerified) {
        res.exitCode = kExitUnsupportedExe;
        res.summary = info.exeStatusText;
        Emit(res, cb, 100, L"ERROR: " + res.summary);
        return res;
    }
    Emit(res, cb, 10, info.exeStatusText + L" (SHA-256 matched).");

    for (const auto& note : info.modNotes) Emit(res, cb, 12, L"NOTE: " + note);
    if (opt.reviewedMods && *opt.reviewedMods != info.modNotes)
        return Fail(res, cb, kExitError, L"The mods in this folder changed. Click Recheck and review them before continuing.");
    if (info.physxLocalPresent) {
        Emit(res, cb, 12, L"NOTE: Binaries\\PhysXLocal\\PhysXLoader.dll present — untouched.");
    }

    if (info.gameRunning) {
        res.exitCode = kExitGameRunning;
        res.summary = L"Mirror's Edge is currently running. Please close the game first, then try again.";
        Emit(res, cb, 100, L"ERROR: " + res.summary);
        return res;
    }

    bool accessDenied = false;
    if (!TestDirectoryWritable(info.binariesDir, accessDenied)) {
        res.exitCode = accessDenied ? kExitAccessDenied : kExitError;
        res.summary = accessDenied
            ? L"Administrator rights are required to modify files in " + info.binariesDir + L"."
            : L"Cannot write to " + info.binariesDir + L".";
        Emit(res, cb, 100, L"ERROR: " + res.summary);
        return res;
    }

    // Load embedded payloads from our own executable resources.
    std::span<const uint8_t> dinputBytes, dxvkBytes, cityBytes, iniBytes, licenceBytes, soundBytes, configBytes;
    if (!LoadEmbeddedResource(IDR_PAYLOAD_DINPUT8, dinputBytes) ||
        !LoadEmbeddedResource(IDR_PAYLOAD_DXVK, dxvkBytes) ||
        !LoadEmbeddedResource(IDR_PAYLOAD_SOUND, soundBytes) || soundBytes.empty() ||
        !LoadEmbeddedResource(IDR_PAYLOAD_CONFIG, configBytes) || configBytes.empty() ||
        !LoadEmbeddedResource(IDR_PAYLOAD_CITY, cityBytes) ||
        !LoadEmbeddedResource(IDR_PAYLOAD_LICENCES, licenceBytes) || licenceBytes.empty() ||
        !LoadEmbeddedResource(IDR_PAYLOAD_INI, iniBytes)) {
        res.exitCode = kExitError;
        res.summary = L"Installer payload resources are missing or damaged.";
        Emit(res, cb, 100, L"ERROR: " + res.summary);
        return res;
    }

    std::string dinputPayloadSha, dxvkPayloadSha, cityPayloadSha, licenceSha, soundSha, configSha;
    if (!Sha256Bytes(dinputBytes, dinputPayloadSha) ||
        !Sha256Bytes(dxvkBytes, dxvkPayloadSha) ||
        !Sha256Bytes(licenceBytes, licenceSha) ||
        !Sha256Bytes(soundBytes, soundSha) || !Sha256Bytes(configBytes, configSha) ||
        !Sha256Bytes(cityBytes, cityPayloadSha)) {
        res.exitCode = kExitError;
        res.summary = L"Failed to compute payload checksums.";
        Emit(res, cb, 100, L"ERROR: " + res.summary);
        return res;
    }

    std::wstring backupRoot   = JoinPath(info.binariesDir, L"unbound_backup");
    std::wstring manifestPath = JoinPath(backupRoot, L"manifest.json");
    std::wstring pendingPath  = JoinPath(backupRoot, L"pending.json");
    std::wstring errMsg;
    if (!CheckPrivateDirs(info.binariesDir, errMsg)) return Fail(res, cb, kExitError, errMsg);

    DWORD dirErr = 0;
    if (!CreateDirRecursive(backupRoot, &dirErr)) {
        res.exitCode = (dirErr == ERROR_ACCESS_DENIED) ? kExitAccessDenied : kExitError;
        res.summary = L"Failed to create backup directory: " + FormatWin32Error(dirErr);
        Emit(res, cb, 100, L"ERROR: " + res.summary);
        return res;
    }

    const FolderLock lock(backupRoot);
    if (lock.h == INVALID_HANDLE_VALUE) return Fail(res, cb, kExitError, LockedText(GetLastError()));

    // Load existing manifest and recover any pending journal from an interrupted install.
    Manifest manifest;
    PendingJournal prevPending;
    bool hadManifest = false, recoveringInterrupted = false;
    if (!LoadRecord(LoadManifest, manifestPath, manifest, hadManifest, errMsg) ||
        !LoadRecord(LoadPendingJournal, pendingPath, prevPending, recoveringInterrupted, errMsg)) {
        return Fail(res, cb, kExitError, errMsg);
    }
    const bool update = manifest.installed && !recoveringInterrupted;
    CleanupTempFiles(info.binariesDir);
    if (recoveringInterrupted) {
        Emit(res, cb, 18, L"Recovering from an interrupted installation (slot " + Utf8ToWide(prevPending.slotId) + L")...");
        FoldPendingIntoManifest(manifest, prevPending);
    }

    // Read under the lock. The journal wins over an INI not yet written when
    // a previous run stopped. The manifest also survives a missing INI.
    const auto iniPath = JoinPath(info.binariesDir, L"unbound.ini");
    const auto frModPath = JoinPath(info.binariesDir, L"framerate-mod.ini");
    std::vector<uint8_t> existing;
    DWORD readErr = 0;
    const bool haveIni = FileExists(iniPath);
    if (haveIni && !ReadFileBytes(iniPath, existing, &readErr))
        return Fail(res, cb, kExitError, L"Cannot read your settings in unbound.ini: " + FormatWin32Error(readErr));
    const std::string_view oldIni = existing.empty() ? std::string_view{} :
        std::string_view(reinterpret_cast<const char*>(existing.data()), existing.size());
    const auto saved = haveIni ? IniParts(oldIni) : manifest.installed ? manifest.parts.value_or(ub::parts::Players) : ub::parts::Players;
    const unsigned parts = opt.parts.value_or(prevPending.parts.value_or(saved));
    res.installedParts = parts;
    const bool renderer = (parts & ub::parts::RendererHosts) != 0;
    const bool sound = (parts & ub::parts::Sound) != 0;
    const bool graphics = (parts & ub::parts::Graphics) != 0;
    constexpr int ids[] = {IDR_FSR4_LOADER, IDR_FSR4_UPSCALER, IDR_FSR4_HELPER};
    static_assert(std::size(ids) == std::size(Fsr4Files));
    std::span<const uint8_t> fsrBytes[std::size(ids)];
    std::string fsrSha[std::size(ids)];
    if (graphics) {
        std::span<const uint8_t> hashes;
        if (!LoadEmbeddedResource(IDR_FSR4_HASHES, hashes) || hashes.size() != 64 * std::size(ids))
            return Fail(res, cb, kExitIntegrityError, L"Missing FSR 4 checksums. Download Setup again.");
        for (size_t i = 0; i < std::size(ids); ++i) {
            if (!LoadEmbeddedResource(ids[i], fsrBytes[i]) || fsrBytes[i].empty() ||
                !Sha256Bytes(fsrBytes[i], fsrSha[i]) ||
                fsrSha[i].compare(0, 64, reinterpret_cast<const char*>(hashes.data() + 64*i), 64) != 0)
                return Fail(res, cb, kExitIntegrityError, L"Damaged FSR 4 file in Setup. Download Setup again.");
        }
    }
    Emit(res, cb, 22, L"Parts: " + PartsList(parts));

    // Prepare new write-ahead journal for this operation.
    PendingJournal journal;
    journal.parts         = parts;
    journal.operation     = isRepair ? "repair" : "install";
    journal.slotId        = AllocateBackupSlot(backupRoot);
    journal.startedAt     = UtcIso8601Now();
    journal.completedStep = 0;
    // Preserve any backup records from an interrupted run inside this journal too, so even a second kill won't lose them.
    if (recoveringInterrupted) {
        journal.backups      = prevPending.backups;
        journal.writtenFiles = prevPending.writtenFiles;
    }

    // Prepare target unbound.ini bytes (merge existing user settings unless resetIni is requested).
    const std::string_view plainIni(reinterpret_cast<const char*>(iniBytes.data()), iniBytes.size());
    const bool mergedUserIni = !opt.resetIni && haveIni;
    const auto defaults = MergeIniPreservingUserSettings(plainIni, {}, parts);
    const auto finalIniStr = mergedUserIni ? MergeIniPreservingUserSettings(plainIni, oldIni, parts) : defaults;
    // A failed conversion can leave the input unchanged. Never commit a
    // selection that the proxy would ignore and replace with all defaults.
    if (finalIniStr.size() > ub::ini::maxFileBytes || !ub::ini::Text{}.Decode(finalIniStr) || IniParts(finalIniStr) != parts)
        return Fail(res, cb, kExitError, L"Cannot save the selected parts. Check the encoding and size of unbound.ini before retrying.");
    if (!SavePendingJournal(pendingPath, journal, errMsg)) return Fail(res, cb, kExitError, errMsg);
    std::span<const uint8_t> finalIniSpan(reinterpret_cast<const uint8_t*>(finalIniStr.data()), finalIniStr.size());
    std::string finalIniSha, defaultsSha;
    if (!Sha256Bytes(finalIniSpan, finalIniSha) ||
        !Sha256Bytes({reinterpret_cast<const uint8_t*>(defaults.data()), defaults.size()}, defaultsSha))
        return Fail(res, cb, kExitError, L"Failed to hash unbound.ini.");

    // ---- STEP 1: Back up every existing file we will replace or move (never overwriting older backups). ----
    Emit(res, cb, 25, L"Backing up replaced files to Binaries\\unbound_backup\\" + Utf8ToWide(journal.slotId) + L"...");

    auto maybeBackup = [&](const std::string& relJson,
                           const std::string& newSha,
                           const std::string& thirdPartyReason,
                           bool isFramerateModIni) -> bool {
        std::wstring full = JoinPath(info.binariesDir, JsonToRelPath(relJson));
        if (!FileExists(full)) return true;

        std::string curSha;
        if (!Sha256File(full, curSha)) {
            errMsg = L"Failed to hash existing file: " + Utf8ToWide(relJson);
            return false;
        }

        // If repairing/recovering and file already matches what we are installing, no backup needed.
        if (!newSha.empty() && ToLowerA(curSha) == ToLowerA(newSha) && (isRepair || recoveringInterrupted) &&
            FindFile(manifest.installedFiles, relJson, curSha)) {
            return true;
        }

        bool restoreOnUninstall = false;
        std::string reason;
        if (isFramerateModIni) {
            restoreOnUninstall = true;
            reason = "replaced_framerate_mod";
        } else if (FromBeforeUnbound(manifest, relJson, curSha)) {
            restoreOnUninstall = true;
            reason = thirdPartyReason;
        } else {
            restoreOnUninstall = false;
            reason = isRepair ? "pre_repair_backup" : "pre_update_backup";
        }

        BackupRecord rec;
        if (!BackupSingleFile(info.binariesDir, backupRoot, journal.slotId, relJson, reason, restoreOnUninstall, rec, errMsg)) {
            return false;
        }
        journal.backups.push_back(rec);
        Emit(res, cb, 30, L"Backed up " + Utf8ToWide(relJson) + L" -> unbound_backup\\" +
             JsonToRelPath(rec.backupRelPath) + L" (SHA-256 verified).");

        // Persist journal immediately after each backup.
        return SavePendingJournal(pendingPath, journal, errMsg);
    };

    if (graphics) {
        for (size_t i = 0; i < std::size(ids); ++i)
            if (!maybeBackup(Fsr4Files[i], fsrSha[i], "replaced_existing_file", false))
                return Fail(res, cb, kExitError, errMsg);
    }
    const bool hasFrModIni = FileExists(frModPath);
    if (!maybeBackup("dinput8.dll", dinputPayloadSha, hasFrModIni ? "replaced_framerate_mod" : "replaced_other_dinput8", false) ||
        !maybeBackup("framerate-mod.ini", "", "replaced_framerate_mod", true) ||
        !maybeBackup("unbound/LICENSES.txt", licenceSha, "replaced_existing_file", false) ||
        (renderer && !maybeBackup("unbound/d3d9.dll", dxvkPayloadSha, "replaced_existing_file", false)) ||
        (sound && (!maybeBackup("unbound/OpenAL32.dll", soundSha, "replaced_existing_file", false) ||
                   !maybeBackup("unbound/sound.conf", configSha, "replaced_existing_file", false))) ||
        !maybeBackup("unbound.ini", "", "replaced_existing_file", false)) {
        return Fail(res, cb, kExitError, errMsg);
    }
    // Uninstall removes only what has the recorded checksum. The one of the plain file keeps the player's values, unless they come back from the backup.
    const bool iniComesBack = !journal.backups.empty() && journal.backups.back().originalRelPath == "unbound.ini" && journal.backups.back().restoreOnUninstall;
    const std::string iniSha = iniComesBack || finalIniStr == MergeIniPreservingUserSettings(plainIni, plainIni, parts) ? finalIniSha : defaultsSha;

    // Move framerate-mod.ini out of Binaries\ now that its verified backup is persisted in pending.json.
    if (hasFrModIni) {
        DWORD delErr = 0;
        if (!DeleteFileSafe(frModPath, &delErr)) {
            res.exitCode = (delErr == ERROR_ACCESS_DENIED) ? kExitAccessDenied : kExitError;
            res.summary = L"Failed to move framerate-mod.ini after backup: " + FormatWin32Error(delErr);
            Emit(res, cb, 100, L"ERROR: " + res.summary);
            return res;
        }
        Emit(res, cb, 38, L"Moved framerate-mod.ini into backup.");
    }

    journal.completedStep = 1;
    if (!SavePendingJournal(pendingPath, journal, errMsg)) {
        res.exitCode = kExitError;
        res.summary = errMsg;
        Emit(res, cb, 100, L"ERROR: " + errMsg);
        return res;
    }
    MaybePauseForTest(1, res, cb);

    // ---- STEPS 2 to 6: write notices before any binaries, even for core alone. ----
    std::vector<FileRecord> written;
    ExitCode errCode = kExitError;
    // record: the checksum by which uninstall knows the file. It is noted before the file changes. Whatever happens in between, the old or the new one is ours.
    auto installFile = [&](int step, int progress, const std::string& rel, std::span<const uint8_t> bytes, const std::string& sha, const std::string& record) {
        const auto name = L"Binaries\\" + JsonToRelPath(rel), path = JoinPath(info.binariesDir, JsonToRelPath(rel));
        const FileRecord fr{rel, bytes.size(), record, UtcIso8601Now()};
        errCode = kExitError;
        if (!FindFile(journal.writtenFiles, rel, record)) journal.writtenFiles.push_back(fr);
        journal.completedStep = step - 1;
        if (!SavePendingJournal(pendingPath, journal, errMsg)) return false;
        DWORD err = 0;
        if (!WriteFileAtomic(path, bytes, &err)) {
            if (err == ERROR_ACCESS_DENIED) errCode = kExitAccessDenied;
            errMsg = L"Failed to write " + name + L": " + FormatWin32Error(err) +
                     L" Check folder permissions and antivirus history, then retry Setup.";
            return false;
        }
        MaybePauseForTest(step * 10, res, cb);
        std::string now;
        for (int i = 0; !Sha256File(path, now) && i < 20; ++i) Sleep(100); // a scanner may hold a new file for a moment
        if (now != sha) {
            errCode = kExitIntegrityError;
            errMsg = L"Could not verify " + name + L" after writing it. Check antivirus history and verify the download before retrying Setup.";
            return false;
        }
        written.push_back(fr);
        Emit(res, cb, progress, L"Installed " + name + L" (SHA-256 verified).");
        MaybePauseForTest(step, res, cb);
        return true;
    };
    // Write the helper last so an interrupted fresh install cannot start it
    // with only one of its libraries present.
    auto installGraphics = [&]() {
        for (int i = 0; i < int(std::size(ids)); ++i)
            if (!installFile(11+i, 71+i, Fsr4Files[i], fsrBytes[i], fsrSha[i], fsrSha[i])) return false;
        return true;
    };
    if (!installFile(2, 45, "unbound/LICENSES.txt", licenceBytes, licenceSha, licenceSha) ||
        !installFile(3, 55, "dinput8.dll", dinputBytes, dinputPayloadSha, dinputPayloadSha) ||
        (renderer && !installFile(4, 70, "unbound/d3d9.dll", dxvkBytes, dxvkPayloadSha, dxvkPayloadSha)) ||
        (graphics && !installGraphics()) ||
        (sound && (!installFile(9, 74, "unbound/sound.conf", configBytes, configSha, configSha) ||
                   !installFile(10, 76, "unbound/OpenAL32.dll", soundBytes, soundSha, soundSha))) ||
        !installFile(5, 80, "unbound.ini", finalIniSpan, finalIniSha, iniSha)) {
        return Fail(res, cb, errCode, errMsg);
    }
    if (mergedUserIni) Emit(res, cb, 82, L"Your settings in unbound.ini were kept.");
    // Only one choice of Window glass needs the tool, and virus protection may take it away. The mod does not depend on it.
    if (graphics && (!maybeBackup("city.exe", cityPayloadSha, "replaced_existing_file", false) ||
        !installFile(6, 88, "city.exe", cityBytes, cityPayloadSha, cityPayloadSha))) {
        Emit(res, cb, 88, L"WARNING: city.exe could not be installed. " + errMsg + L" Everything else works, only Window glass: All buildings cannot be "
             L"prepared. Virus protection may have blocked it. Repair tries again.", true);
    }

    // Prepare the new manifest and retire files from deselected parts.
    Emit(res, cb, 90, L"Writing manifest...");
    std::string now = UtcIso8601Now();
    manifest.schemaVersion    = 1;
    manifest.parts            = parts;
    manifest.installerVersion = kAppVersionUtf8;
    manifest.installed        = true;
    if (manifest.installedAt.empty()) manifest.installedAt = now;
    manifest.updatedAt        = now;
    manifest.uninstalledAt.clear();
    manifest.gameExeSha256    = info.exeSha256;
    manifest.gameExeSize      = info.exeSize;

    // What this version did not write stays on the list: a file only a newer version has, or a city.exe that is held open.
    FoldPendingIntoManifest(manifest, journal);
    std::erase_if(manifest.installedFiles, [&](const FileRecord& f) { return FindFile(written, f.relPath) != nullptr; });
    manifest.installedFiles.insert(manifest.installedFiles.begin(), written.begin(), written.end());

    // The old manifest and the journal still cover both generations until
    // commit. Repair may therefore repeat either removal or restoration.
    std::set<std::string> retired;
    if (!renderer && FindFile(manifest.installedFiles, "unbound/d3d9.dll")) retired.insert("unbound/d3d9.dll");
    if (!sound) for (auto path : {"unbound/OpenAL32.dll", "unbound/sound.conf"})
        if (FindFile(manifest.installedFiles, path)) retired.insert(ToLowerA(path));
    if (!graphics) {
        if (FindFile(manifest.installedFiles, "city.exe")) retired.insert("city.exe");
        for (const auto* path : Fsr4Files)
            if (FindFile(manifest.installedFiles, path)) retired.insert(path);
    }
    if (!retired.empty()) {
        std::set<std::string> kept, restored;
        std::vector<FileRecord> left;
        if (!RemoveInstalled(info, manifest, retired, kept, left, res, cb))
            return Fail(res, cb, kExitError, L"Close the programs using these files and run Repair to finish changing parts.");
        MaybePauseForTest(7, res, cb);
        bool ioError = false, integrityError = false;
        RestoreBackups(info, backupRoot, manifest, retired, restored, ioError, integrityError, res, cb);
        if (ioError || integrityError)
            return Fail(res, cb, integrityError ? kExitIntegrityError : kExitError, L"Could not restore files from before Unbound. Check the backups and retry.");
        for (auto& b : manifest.backups) if (restored.contains(ToLowerA(b.originalRelPath))) b.restoreOnUninstall = false;
        std::erase_if(manifest.installedFiles, [&](const FileRecord& f) { return retired.contains(ToLowerA(f.relPath)); });
        MaybePauseForTest(8, res, cb);
    }

    // Optional Windows Settings uninstall entry.
    if (opt.registerUninstall) {
        uint64_t totalBytes = 0;
        for (const auto& f : written) totalBytes += f.size;
        std::string hive;
        std::wstring regErr;
        if (RegisterWindowsUninstallEntry(info.gameRoot, backupRoot, opt.allUsers, totalBytes, hive, regErr)) {
            manifest.uninstallRegHive = hive;
            Emit(res, cb, 94, L"Registered Windows Settings uninstall entry (" + Utf8ToWide(hive) + L").");
        } else {
            Emit(res, cb, 94, L"WARNING: " + regErr, true);
        }
    } else if (!manifest.uninstallRegHive.empty() && !StoreSetup(StoredSetup(backupRoot), errMsg)) {
        Emit(res, cb, 94, L"WARNING: " + errMsg, true);
    }

    if (!SaveManifest(manifestPath, manifest, errMsg)) return Fail(res, cb, kExitError, errMsg);
    if (!DeleteFileSafe(pendingPath)) return Fail(res, cb, kExitError, L"Could not clear pending.json. Run Repair to finish.");

    res.exitCode = kExitOk;
    if (isRepair) {
        res.summary = res.warnings.empty() ? L"Repair complete. All Mirror's Edge Unbound files are verified." :
                                             L"Repair finished with warnings.";
    } else if (update) {
        res.summary = opt.resetIni ? L"Update complete. Settings reset." : L"Update complete. Your settings were kept.";
    } else if (recoveringInterrupted) {
        res.summary = L"Recovered from interrupted installation and finished installing Mirror's Edge Unbound.";
    } else {
        res.summary = L"Mirror's Edge Unbound has been installed.";
    }
    if (!res.warnings.empty()) res.summary += L" Please read the warnings above.";
    Emit(res, cb, 100, res.summary);
    return res;
}

ActionResult RunUninstall(const ActionOptions& opt, const ProgressFn& cb) {
    ActionResult res;
    Emit(res, cb, 5, L"Inspecting installation for uninstall...");
    GameInspection info = InspectGameFolder(opt.gameDir);
    if (!DirExists(info.binariesDir)) {
        res.exitCode = kExitNotFound;
        res.summary = L"Binaries\\ folder was not found in the selected directory.";
        Emit(res, cb, 100, L"ERROR: " + res.summary);
        return res;
    }
    if (info.gameRunning) {
        res.exitCode = kExitGameRunning;
        res.summary = L"Mirror's Edge is currently running. Please close the game first, then uninstall.";
        Emit(res, cb, 100, L"ERROR: " + res.summary);
        return res;
    }

    bool accessDenied = false;
    if (!TestDirectoryWritable(info.binariesDir, accessDenied)) {
        res.exitCode = accessDenied ? kExitAccessDenied : kExitError;
        res.summary = accessDenied
            ? L"Administrator rights are required to modify files in " + info.binariesDir + L"."
            : L"Cannot write to " + info.binariesDir + L".";
        Emit(res, cb, 100, L"ERROR: " + res.summary);
        return res;
    }

    std::wstring backupRoot   = JoinPath(info.binariesDir, L"unbound_backup");
    std::wstring manifestPath = JoinPath(backupRoot, L"manifest.json");
    std::wstring pendingPath  = JoinPath(backupRoot, L"pending.json");
    std::wstring unboundDir   = JoinPath(info.binariesDir, L"unbound");
    std::wstring errMsg;
    if (!CheckPrivateDirs(info.binariesDir, errMsg)) return Fail(res, cb, kExitError, errMsg);
    if (!DirExists(backupRoot)) return Fail(res, cb, kExitIntegrityError, L"No Unbound backup folder found. Nothing was removed.");

    const FolderLock lock(backupRoot);
    if (lock.h == INVALID_HANDLE_VALUE) return Fail(res, cb, kExitError, LockedText(GetLastError()));

    Manifest manifest;
    PendingJournal pj;
    bool hasManifest = false, hasPending = false;
    if (!LoadRecord(LoadManifest, manifestPath, manifest, hasManifest, errMsg) || !LoadRecord(LoadPendingJournal, pendingPath, pj, hasPending, errMsg)) {
        return Fail(res, cb, kExitIntegrityError, L"Cannot uninstall safely: " + errMsg);
    }
    if (hasPending) {
        Emit(res, cb, 15, L"Found interrupted installation journal — folding into uninstall plan...");
        FoldPendingIntoManifest(manifest, pj);
        manifest.installed = true;
    }

    if (!hasManifest && !hasPending) {
        res.exitCode = kExitIntegrityError;
        res.summary = L"No Mirror's Edge Unbound manifest found in Binaries\\unbound_backup. Nothing was removed.";
        Emit(res, cb, 100, L"ERROR: " + res.summary);
        return res;
    }

    if (!manifest.installed && opt.removeCityCache) {
        RemoveCityCache(res, cb);
        res.summary = L"Mirror's Edge Unbound was already uninstalled in this folder. See above for the prepared maps.";
        Emit(res, cb, 100, res.summary);
        return res;
    }
    if (!manifest.installed) {
        res.exitCode = kExitIntegrityError;
        res.summary = L"Mirror's Edge Unbound is already marked as uninstalled in this folder.";
        Emit(res, cb, 100, L"ERROR: " + res.summary);
        return res;
    }

    // Clean any leftover temp files from interrupted runs.
    CleanupTempFiles(info.binariesDir);

    // ---- STEP 1: Remove only files we installed that nobody changed. ----
    Emit(res, cb, 25, L"Verifying installed files before removal...");
    std::set<std::string> keptLowerPaths;
    std::vector<FileRecord> left; // for the next uninstall
    bool ioError = !RemoveInstalled(info, manifest, {}, keptLowerPaths, left, res, cb);

    // Report any unexpected files remaining in Binaries\unbound\; remove directory only if empty.
    if (DirExists(unboundDir)) {
        std::vector<std::wstring> remFiles, remDirs;
        if (ListDirEntries(unboundDir, remFiles, remDirs)) {
            for (const auto& rf : remFiles) {
                std::wstring rel = L"unbound/" + rf;
                if (keptLowerPaths.find(ToLowerA(WideToUtf8(rel))) == keptLowerPaths.end()) {
                    Emit(res, cb, 52, L"WARNING: Unexpected file kept instead of deleting: " + rel, true);
                    res.keptFiles.push_back(rel);
                }
            }
            for (const auto& rd : remDirs) {
                Emit(res, cb, 52, L"WARNING: Unexpected folder kept instead of deleting: unbound/" + rd, true);
                res.keptFiles.push_back(L"unbound/" + rd);
            }
            if (remFiles.empty() && remDirs.empty()) {
                if (RemoveEmptyDir(unboundDir)) {
                    Emit(res, cb, 55, L"Removed empty Binaries\\unbound\\ folder.");
                }
            }
        }
    }

    // ---- STEP 2: Restore pre-Unbound backups with checksum verification. ----
    Emit(res, cb, 60, L"Checking backups to restore...");
    std::set<std::string> restored;
    bool integrityError = false;
    RestoreBackups(info, backupRoot, manifest, {}, restored, ioError, integrityError, res, cb);

    RemoveGameLog(JoinPath(info.binariesDir, L"unbound.log"), res, cb);

    if (opt.removeCityCache) RemoveCityCache(res, cb);
    // ---- STEP 3: Remove optional Windows Settings uninstall entry & update manifest. ----
    // After a file error Unbound counts as installed, so that a second uninstall can do the rest.
    const bool incomplete = ioError || integrityError;
    if (!incomplete) {
        RemoveWindowsUninstallEntry(manifest.uninstallRegHive, res, cb);
        manifest.uninstallRegHive.clear();
        manifest.uninstalledAt = UtcIso8601Now();
    }
    manifest.installed = incomplete;
    manifest.installedFiles = left;
    for (auto& b : manifest.backups) if (!incomplete || restored.count(ToLowerA(b.originalRelPath))) b.restoreOnUninstall = false;

    if (!SaveManifest(manifestPath, manifest, errMsg)) return Fail(res, cb, kExitError, errMsg + L" Retry uninstall.");
    if (!DeleteFileSafe(pendingPath)) return Fail(res, cb, kExitError, L"Could not clear pending.json. Retry uninstall.");

    if (ioError) {
        res.exitCode = kExitError;
        res.summary = L"Uninstall is not complete. Close the programs that use the files named above, then run uninstall again.";
    } else if (integrityError) {
        res.exitCode = kExitIntegrityError;
        res.summary = L"Uninstall is not complete. Check the backups named above, then retry uninstall.";
    } else if (!res.keptFiles.empty()) {
        res.exitCode = kExitOk;
        res.summary = L"Uninstall complete. " + std::to_wstring(res.keptFiles.size()) +
                      L" modified/unexpected file(s) were kept untouched and reported above.";
    } else {
        res.exitCode = kExitOk;
        res.summary = L"Mirror's Edge Unbound has been cleanly uninstalled.";
    }
    Emit(res, cb, 100, res.summary);
    return res;
}

} // namespace

ActionResult ExecuteAction(const ActionOptions& opt, const ProgressFn& onProgress) {
    if (opt.action == ActionKind::Uninstall) {
        return RunUninstall(opt, onProgress);
    }
    return RunInstallOrRepair(opt, onProgress);
}

} // namespace ub_inst
