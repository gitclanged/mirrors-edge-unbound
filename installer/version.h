#pragma once
#include "../src/core/version.h"

namespace ub_inst {

inline constexpr wchar_t kAppTitle[]        = L"Mirror's Edge Unbound";
inline constexpr wchar_t kAppSubtitle[]     = L"Any frame rate, better graphics, working input";
inline constexpr wchar_t kAppVersion[]      = UB_WIDE(UB_VERSION);
inline constexpr char    kAppVersionUtf8[]  = UB_VERSION;
inline constexpr wchar_t kPublisher[]       = L"Mirror's Edge Unbound";
inline constexpr wchar_t kUninstallRegKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\MirrorsEdgeUnbound";

// Verified SHA-256 of Mirror's Edge 1.0.1.0 (Steam, 31,946,072 bytes).
inline constexpr char     kVerifiedExeSha256[] = "a0f653b63b299d5d3899b8b4fa6e4d47eeb390bf26b1f020710482eabfe297f0";
inline constexpr uint64_t kVerifiedExeSize     = 31946072ULL;

// Known UnhobbleX PhysXLoader.dll SHA-256 (informational only; never modified).
inline constexpr char     kKnownUnhobbleXSha256[] = "a6233cbd708e2c0d4933d59349cbcdb2dbe70de90e351aca78cbbaf861234e54";

// Process exit codes.
enum ExitCode : int {
    kExitOk             = 0,
    kExitError          = 1,
    kExitNotFound       = 2,
    kExitUnsupportedExe = 3,
    kExitGameRunning    = 4,
    kExitAccessDenied   = 5,
    kExitIntegrityError = 6,
};

} // namespace ub_inst
