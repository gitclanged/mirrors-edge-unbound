// The game imports dinput8.dll, so Windows loads this file from the game folder. Real calls go to the system copy.
#include "core.h"
#include "paths.h"
#include <cstring>
namespace ub { void Start(HMODULE); }
// Wine's dinput8 can lack GetdfDIJoystick. Each missing export still needs
// a target with the right x86 stack cleanup, even if the whole DLL is absent.
static HRESULT WINAPI NoInput(HINSTANCE, DWORD, REFIID, void** out, void*) {
    if (out) *out = nullptr;
    return E_FAIL;
}
static HRESULT WINAPI NoClass(REFCLSID, REFIID, void** out) {
    if (out) *out = nullptr;
    return CLASS_E_CLASSNOTAVAILABLE;
}
static HRESULT WINAPI CannotUnload() { return S_FALSE; }
static HRESULT WINAPI NoRegistration() { return E_NOTIMPL; }
static const void* WINAPI NoJoystickFormat() { return nullptr; }
static FARPROC p[6] = { (FARPROC)NoInput, (FARPROC)CannotUnload, (FARPROC)NoClass,
                        (FARPROC)NoRegistration, (FARPROC)NoRegistration, (FARPROC)NoJoystickFormat };
static void LoadReal(HMODULE self) {
    static const char* n[6] = { "DirectInput8Create","DllCanUnloadNow","DllGetClassObject","DllRegisterServer","DllUnregisterServer","GetdfDIJoystick" };
    ub::paths::Path dir, path;
    const UINT nDir = GetSystemDirectoryW(dir, _countof(dir));
    if (!nDir || nDir >= _countof(dir) || _snwprintf_s(path, _TRUNCATE, L"%ls\\dinput8.dll", dir) < 0) return;
    HMODULE m = LoadLibraryW(path);
    if (!m || m == self) return;
    for (int i = 0; i < 6; ++i) if (auto target = GetProcAddress(m, n[i])) p[i] = target;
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
    if (why == DLL_PROCESS_ATTACH) { LoadReal(m); ub::Start(m); }
    if (why == DLL_THREAD_ATTACH && ub::Shared().threadStarted) SetEvent(ub::Shared().threadStarted);
    return TRUE;
}
