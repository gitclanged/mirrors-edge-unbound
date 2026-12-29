#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ub_inst {

// UTF-8 <-> UTF-16 conversions.
std::string  WideToUtf8(std::wstring_view w);
std::wstring Utf8ToWide(std::string_view s);

// Path helpers (extended-length \\?\ aware for paths > MAX_PATH and Unicode).
std::wstring NormalizeSlashes(std::wstring path);
std::wstring StripExtendedPrefix(std::wstring path);
std::wstring ToExtendedPath(const std::wstring& path);
std::wstring JoinPath(const std::wstring& a, const std::wstring& b);
std::wstring ParentPath(const std::wstring& path);
std::wstring BaseName(const std::wstring& path);
std::string  RelPathToJson(const std::wstring& rel);
std::wstring JsonToRelPath(const std::string& rel);
bool         PathEqualsInsensitive(const std::wstring& a, const std::wstring& b);
std::wstring ToLowerW(std::wstring_view s);
std::string  ToLowerA(std::string_view s);

// Filesystem operations (all use extended-length paths).
bool     FileExists(const std::wstring& path);
bool     DirExists(const std::wstring& path);
bool     GetFileSize64(const std::wstring& path, uint64_t& outSize);
bool     CreateDirRecursive(const std::wstring& dir, DWORD* outErr = nullptr);
bool     ClearReadOnly(const std::wstring& path);
bool     DeleteFileSafe(const std::wstring& path, DWORD* outErr = nullptr);
bool     RemoveEmptyDir(const std::wstring& dir);
bool     ListDirEntries(const std::wstring& dir, std::vector<std::wstring>& outFiles, std::vector<std::wstring>& outDirs);

bool     ReadFileBytes(const std::wstring& path, std::vector<uint8_t>& outBytes, DWORD* outErr = nullptr);
bool     WriteFileAtomic(const std::wstring& path, std::span<const uint8_t> data, DWORD* outErr = nullptr, bool replace = true);
bool     CopyFileAtomic(const std::wstring& src, const std::wstring& dst, DWORD* outErr = nullptr, bool replace = true);

// SHA-256 via Windows CNG (bcrypt).
bool     Sha256Bytes(std::span<const uint8_t> data, std::string& outHex);
bool     Sha256File(const std::wstring& path, std::string& outHex, uint64_t* outSize = nullptr, DWORD* outErr = nullptr);

// Timestamps (UTC).
std::string UtcIso8601Now();
std::string UtcCompactNow();

// Embedded RCDATA payload loader.
bool LoadEmbeddedResource(int resourceId, std::span<const uint8_t>& outSpan);

// System / process / privilege checks.
bool IsProcessElevated();
bool TestDirectoryWritable(const std::wstring& dir, bool& outAccessDenied);
bool IsGameProcessRunning(const std::wstring& expectedExePath);
std::wstring GetSelfExePath();
std::wstring FormatWin32Error(DWORD err);

} // namespace ub_inst
