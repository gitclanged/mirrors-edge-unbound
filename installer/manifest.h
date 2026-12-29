#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ub_inst {

struct FileRecord {
    std::string relPath; // Relative to Binaries/, forward-slash UTF-8 (e.g. "dinput8.dll", "unbound/d3d9.dll")
    uint64_t    size = 0;
    std::string sha256;
    std::string date;    // ISO-8601 UTC
};

struct BackupRecord {
    std::string id;                // Unique backup slot folder name (e.g. "20261226T132500Z_001")
    std::string originalRelPath;   // Relative to Binaries/
    std::string backupRelPath;     // Relative to Binaries/unbound_backup/
    uint64_t    size = 0;
    std::string sha256;
    std::string date;              // ISO-8601 UTC
    std::string reason;            // e.g. "replaced_framerate_mod", "replaced_other_dinput8", "pre_update_backup"
    bool        restoreOnUninstall = false; // not a file of ours; the newest one of a path comes back
};

struct Manifest {
    std::optional<unsigned>   parts;
    int                       schemaVersion = 1;
    std::string               installerVersion;
    bool                      installed = false;
    std::string               installedAt;
    std::string               updatedAt;
    std::string               uninstalledAt;
    std::string               gameExeSha256;
    uint64_t                  gameExeSize = 0;
    std::string               uninstallRegHive; // "", "HKCU", or "HKLM"
    std::vector<FileRecord>   installedFiles;
    std::vector<BackupRecord> backups;
};

struct PendingJournal {
    std::optional<unsigned>   parts;
    int                       schemaVersion = 1;
    std::string               operation;   // "install" or "repair"
    std::string               slotId;
    std::string               startedAt;
    int                       completedStep = 0;
    std::vector<BackupRecord> backups;
    std::vector<FileRecord>   writtenFiles; // noted before the file is written: it can still be the old one
};

// The record of a file, with this checksum unless that is empty. A path has several when an interrupted update knows the old and the new file.
const FileRecord* FindFile(const std::vector<FileRecord>& list, const std::string& relPath, const std::string& sha256 = {});

bool LoadManifest(const std::wstring& manifestPath, Manifest& out, std::wstring& outErr);
bool SaveManifest(const std::wstring& manifestPath, const Manifest& m, std::wstring& outErr);

bool LoadPendingJournal(const std::wstring& pendingPath, PendingJournal& out, std::wstring& outErr);
bool SavePendingJournal(const std::wstring& pendingPath, const PendingJournal& j, std::wstring& outErr);

} // namespace ub_inst
