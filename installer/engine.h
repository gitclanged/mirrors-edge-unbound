#pragma once

#include "detect.h"
#include "version.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ub_inst {

enum class ActionKind {
    Install,
    Repair,
    Uninstall,
};

struct ActionOptions {
    std::optional<unsigned> parts;
    std::optional<std::vector<std::wstring>> reviewedMods; // GUI only
    std::wstring gameDir;
    ActionKind   action = ActionKind::Install;
    bool         registerUninstall = false;
    bool         allUsers = false;
    bool         resetIni = false;
    bool         removeCityCache = false;
};

struct ActionResult {
    ExitCode                  exitCode = kExitOk;
    std::wstring              summary;
    std::vector<std::wstring> logs;
    std::vector<std::wstring> warnings;
    std::vector<std::wstring> keptFiles;
    std::vector<std::wstring> restoredFiles;
    unsigned                  installedParts{};
};

// Progress callback: percent [0..100], message line.
using ProgressFn = std::function<void(int percent, const std::wstring& message)>;

ActionResult ExecuteAction(const ActionOptions& opt, const ProgressFn& onProgress = nullptr);

} // namespace ub_inst
