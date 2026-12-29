// The game imports dinput8.dll, so Windows loads this file from the game folder. Real calls go to the system copy.
#include "core.h"
#include "paths.h"
#include <cstring>
namespace ub { void Start(HMODULE); }
static FARPROC p[6];
static void LoadReal() {
    static const char* n[6] = { "DirectInput8Create","DllCanUnloadNow","DllGetClassObject","DllRegisterServer","DllUnregisterServer","GetdfDIJoystick" };
    ub::paths::Path dir, path;
    const UINT nDir = GetSystemDirectoryW(dir, _countof(dir));
    if (!nDir || nDir >= _countof(dir) || _snwprintf_s(path, _TRUNCATE, L"%ls\\dinput8.dll", dir) < 0) return;
    if (HMODULE m = LoadLibraryW(path)) for (int i = 0; i < 6; ++i) p[i] = GetProcAddress(m, n[i]);
}
extern "C" {
__declspec(naked) void P0() { __asm jmp dword ptr [p + 0] }
__declspec(naked) void P1() { __asm jmp dword ptr [p + 4] }
__declspec(naked) void P2() { __asm jmp dword ptr [p + 8] }
__declspec(naked) void P3() { __asm jmp dword ptr [p + 12] }
__declspec(naked) void P4() { __asm jmp dword ptr [p + 16] }
__declspec(naked) void P5() { __asm jmp dword ptr [p + 20] }
}
BOOL APIENTRY DllMain(HMODULE m, DWORD why, LPVOID) {
    if (why == DLL_PROCESS_DETACH && ub::Self()) { ub::Log("the game closes"); ub::LogCallers((uintptr_t)&m); }
    if (why == DLL_PROCESS_ATTACH) { LoadReal(); ub::Start(m); }
    if (why == DLL_THREAD_ATTACH && ub::Shared().threadStarted) SetEvent(ub::Shared().threadStarted);
    return TRUE;
}
