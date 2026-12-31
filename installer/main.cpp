#include "detect.h"
#include "engine.h"
#include "ini_merge.h"
#include "ui.h"
#include "util.h"
#include "version.h"

#include <shellapi.h>

#include <string>
#include <vector>

namespace {

using namespace ub_inst;

class ConsoleOut {
public:
    void AttachIfNeeded() {
        HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
        if (!hOut || hOut == INVALID_HANDLE_VALUE || GetFileType(hOut) == FILE_TYPE_UNKNOWN) {
            if (AttachConsole(ATTACH_PARENT_PROCESS)) {
                attached_ = true;
            }
        }
    }

    void SetLogFile(const std::wstring& path) {
        logPath_ = path;
    }

    void WriteLine(const std::wstring& line, bool toStderr = false) {
        logBuffer_ += WideToUtf8(line) + "\r\n";
        HANDLE h = GetStdHandle(toStderr ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
        if (!h || h == INVALID_HANDLE_VALUE) return;
        DWORD mode = 0;
        if (GetConsoleMode(h, &mode)) {
            std::wstring withNl = line + L"\r\n";
            DWORD written = 0;
            WriteConsoleW(h, withNl.c_str(), static_cast<DWORD>(withNl.size()), &written, nullptr);
        } else {
            std::string utf8 = WideToUtf8(line) + "\n";
            DWORD written = 0;
            WriteFile(h, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
        }
    }

    void FlushLogFile() {
        if (logPath_.empty()) return;
        DWORD err = 0;
        if (!WriteFileAtomic(logPath_, {reinterpret_cast<const uint8_t*>(logBuffer_.data()), logBuffer_.size()}, &err, false))
            WriteLine(L"WARNING: Cannot create a new log at " + logPath_ + L". " + FormatWin32Error(err), true);
    }

    ~ConsoleOut() {
        FlushLogFile();
        if (attached_) FreeConsole();
    }

private:
    bool         attached_ = false;
    std::wstring logPath_;
    std::string  logBuffer_;
};

void PrintUsage(ConsoleOut& out) {
    out.WriteLine(L"Mirror's Edge Unbound Installer v" + std::wstring(kAppVersion));
    out.WriteLine(L"Usage: UnboundSetup.exe [options]");
    out.WriteLine(L"  /quiet, /q              Run without GUI (writes UTF-8 status lines to stdout/stderr)");
    out.WriteLine(L"  /install                Install or update Mirror's Edge Unbound (default in /quiet mode)");
    out.WriteLine(L"  /parts <list>           all, none or a comma list of FrameRate,Performance,Graphics,Glass,Interface,Sound");
    out.WriteLine(L"  /repair                 Verify and repair installation (recovers interrupted installs)");
    out.WriteLine(L"  /uninstall              Uninstall and restore verified backups");
    out.WriteLine(L"  /remove-city-cache      Also remove prepared maps during quiet uninstall");
    out.WriteLine(L"  /check                  Inspect game folder and exit without modifying files");
    out.WriteLine(L"  /dir <path>             Game root or Binaries folder. Required in quiet mode if several copies are found");
    out.WriteLine(L"  /register-uninstall     Create optional Windows Settings uninstall entry");
    out.WriteLine(L"  /all-users              Use HKLM instead of HKCU when elevated with /register-uninstall");
    out.WriteLine(L"  /reset-ini              Replace unbound.ini with defaults instead of merging user settings");
    out.WriteLine(L"  /log <path>             Write UTF-8 log to a new file");
    out.WriteLine(L"  /help, /?               Show this help");
}

bool MatchFlag(const std::wstring& arg, const wchar_t* name) {
    std::wstring low = ToLowerW(arg);
    if (low.size() >= 2 && low[0] == L'-' && low[1] == L'-') low = low.substr(2);
    else if (!low.empty() && (low[0] == L'/' || low[0] == L'-')) low = low.substr(1);
    else return false;
    return low == name;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);

    bool quiet = false;
    bool checkOnly = false;
    bool showHelp = false;
    bool elevatedRun = false;
    bool registerUninstall = false;
    bool allUsers = false;
    bool resetIni = false;
    bool removeCityCache = false;
    ActionKind action = ActionKind::Install;
    std::optional<unsigned> parts;
    std::wstring gameDir;
    std::wstring logFile;

    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        if (MatchFlag(a, L"quiet") || MatchFlag(a, L"q")) {
            quiet = true;
        } else if (MatchFlag(a, L"install")) {
            action = ActionKind::Install;
        } else if (MatchFlag(a, L"parts") && i + 1 < argc && !parts && (parts = ParseParts(argv[i + 1]))) {
            ++i;
        } else if (MatchFlag(a, L"repair")) {
            action = ActionKind::Repair;
        } else if (MatchFlag(a, L"uninstall")) {
            action = ActionKind::Uninstall;
        } else if (MatchFlag(a, L"remove-city-cache")) {
            removeCityCache = true;
        } else if (MatchFlag(a, L"check")) {
            checkOnly = true;
            quiet = true;
        } else if (MatchFlag(a, L"register-uninstall")) {
            registerUninstall = true;
        } else if (MatchFlag(a, L"all-users")) {
            allUsers = true;
        } else if (MatchFlag(a, L"reset-ini")) {
            resetIni = true;
        } else if (MatchFlag(a, L"elevated-run")) {
            elevatedRun = true;
        } else if (MatchFlag(a, L"help") || MatchFlag(a, L"h") || MatchFlag(a, L"?")) {
            showHelp = true;
            quiet = true;
        } else if (MatchFlag(a, L"dir") && i + 1 < argc && gameDir.empty() && argv[i + 1][0]) {
            gameDir = argv[++i];
        } else if (MatchFlag(a, L"log") && i + 1 < argc) {
            logFile = argv[++i];
        } else {
            ConsoleOut out;
            out.AttachIfNeeded();
            if (!logFile.empty()) out.SetLogFile(logFile);
            out.WriteLine(L"ERROR: Unknown option or invalid value for " + a, true);
            PrintUsage(out);
            if (argv) LocalFree(argv);
            return kExitError;
        }
    }
    if (argv) LocalFree(argv);

    if (parts && (checkOnly || action != ActionKind::Install)) {
        ConsoleOut out;
        out.AttachIfNeeded();
        out.WriteLine(L"ERROR: Use /parts with Install or Update. Repair keeps the installed parts.", true);
        return kExitError;
    }

    if (showHelp) {
        ConsoleOut out;
        out.AttachIfNeeded();
        if (!logFile.empty()) out.SetLogFile(logFile);
        PrintUsage(out);
        return kExitOk;
    }

    if (quiet) {
        ConsoleOut out;
        out.AttachIfNeeded();
        if (!logFile.empty()) out.SetLogFile(logFile);

        if (gameDir.empty()) {
            auto found = DiscoverGames();
            if (found.empty()) {
                out.WriteLine(L"ERROR: Mirror's Edge installation not found automatically. Specify /dir \"<path>\".", true);
                return kExitNotFound;
            }
            if (found.size() > 1) {
                out.WriteLine(L"ERROR: More than one game folder was found. Specify /dir to choose one.", true);
                return kExitError;
            }
            gameDir = found.front().rootDir;
            out.WriteLine(L"Detected game (" + found.front().source + L"): " + gameDir);
        }

        if (checkOnly) {
            GameInspection info = InspectGameFolder(gameDir);
            out.WriteLine(L"GameRoot: " + info.gameRoot);
            out.WriteLine(L"ExeStatus: " + info.exeStatusText);
            if (!info.exeSha256.empty()) out.WriteLine(L"ExeSha256: " + Utf8ToWide(info.exeSha256));
            out.WriteLine(std::wstring(L"UnboundInstalled: ") + (info.unboundInstalled ? L"yes" : L"no"));
            out.WriteLine(std::wstring(L"InterruptedInstall: ") + (info.interruptedInstall ? L"yes" : L"no"));
            for (const auto& file : info.repairFiles) out.WriteLine(L"Missing or changed. Run Repair for " + file);
            for (const auto& note : info.modNotes) out.WriteLine(L"OtherMod: " + note);
            out.WriteLine(std::wstring(L"GameRunning: ") + (info.gameRunning ? L"yes" : L"no"));
            out.WriteLine(std::wstring(L"NeedsAdmin: ") + (info.needsAdmin ? L"yes" : L"no"));
            if (!info.exeFound) return kExitNotFound;
            if (!info.exeVerified) return kExitUnsupportedExe;
            if (info.gameRunning) return kExitGameRunning;
            if (info.needsAdmin) return kExitAccessDenied;
            return kExitOk;
        }

        ActionOptions opt;
        opt.parts             = parts;
        opt.gameDir           = gameDir;
        opt.action            = action;
        opt.registerUninstall = registerUninstall;
        opt.allUsers          = allUsers;
        opt.resetIni          = resetIni;
        opt.removeCityCache   = removeCityCache;

        ActionResult res = ExecuteAction(opt, [&out](int, const std::wstring& msg) {
            bool isErr = msg.rfind(L"ERROR:", 0) == 0;
            out.WriteLine(msg, isErr);
        });
        return static_cast<int>(res.exitCode);
    }

    GuiLaunchOptions guiOpt;
    guiOpt.parts             = parts;
    guiOpt.initialDir        = gameDir;
    guiOpt.initialAction     = action;
    guiOpt.autoStartAction   = elevatedRun;
    guiOpt.registerUninstall = registerUninstall;
    guiOpt.resetIni          = resetIni;
    return RunGui(hInst, guiOpt);
}
