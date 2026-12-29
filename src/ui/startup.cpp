// Skips the intro videos and the splash picture with the game's own command line switches.
#include "../core/core.h"
#include <cwchar>

static LPWSTR(WINAPI* oLine)();
static LPWSTR WINAPI Line() {
    static wchar_t line[4096];
    if (!line[0]) {
        const wchar_t* real = oLine();
        _snwprintf_s(line, _TRUNCATE, L"%s%s%s", real, wcsstr(real, L"-nostartupmovies") ? L"" : L" -nostartupmovies", wcsstr(real, L"-nosplash") ? L"" : L" -nosplash");
    }
    return line;
}
static bool Early() {
    if (!ub::CfgBool("Startup", "SkipIntro", true)) return true;
    return ub::HookImport("KERNEL32.dll", "GetCommandLineW", (void*)Line, (void**)&oLine);
}
UB_MODULE(startup, "Startup", Early, nullptr, nullptr, nullptr);
