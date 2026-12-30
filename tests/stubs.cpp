// The mod's own services, doing nothing, for every test that includes a module directly. A test may define its own version: that one wins.
#include "../src/core/script.h"
#include "../src/core/step_hooks.h"
#include <cstring>
#include <chrono>
namespace ub::steps {
void Installing(const char*) {}
bool Recording() { return false; }
void Remember(uintptr_t, const void*, size_t, bool) {}
}
namespace ub {
void* FindObject(const char*, const char*) { return nullptr; }
int FieldOffset(void*, const char*) { return -1; }
bool IsA(const void*, const void*) { return false; }
void ObjectPath(const void*, char* out, size_t cap) { if (cap) out[0] = 0; }
SharedState g_shared{};
ModuleReg::ModuleReg(Module*) {}
void Log(const char*, ...) {}
bool Offer(const char*, void*) { return true; }
void* Want(const char*) { return nullptr; }
double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
int CfgInt(const char*, const char*, int def) { return def; }
float CfgFloat(const char*, const char*, float def) { return def; }
bool CfgBool(const char*, const char*, bool def) { return def; }
void CfgStr(const char*, const char*, const char* def, char* out, size_t cap) { strcpy_s(out, cap, def); }
bool ReadSetting(const char*, const char*, const char* def, char* out, size_t cap, bool) { strncpy_s(out, cap, def, _TRUNCATE); return false; }
bool Same(uintptr_t, const void*, size_t, const char*) { return true; }
bool HookFn(uintptr_t, void*, void**, const char*, size_t, const char*) { return true; }
bool PatchBytes(uintptr_t, const void*, const void*, size_t, const char*) { return true; }
bool PatchCall(uintptr_t, uintptr_t, void*, const char*) { return true; }
bool HookImport(const char*, const char*, void*, void**, HMODULE) { return true; }
bool HookSlot(uintptr_t, unsigned, uintptr_t, void*, void**, const char*) { return true; }
bool RegisterMenuSetting(const char*, const char*, void (*)(const char*)) { return true; }
}
