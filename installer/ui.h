#pragma once

#include "engine.h"
#include "util.h"

#include <string>

namespace ub_inst {

struct GuiLaunchOptions {
    std::optional<unsigned> parts;
    std::wstring initialDir;
    ActionKind   initialAction = ActionKind::Install;
    bool         autoStartAction = false;
    bool         registerUninstall = false;
    bool         resetIni = false;
};

// Runs the modern DPI-aware dark/light native Win32 installer window.
int RunGui(HINSTANCE hInst, const GuiLaunchOptions& launchOpt);

} // namespace ub_inst
