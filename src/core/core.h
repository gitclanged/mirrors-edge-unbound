// Shared services for every module. Each fix lives in its own file and registers itself with UB_MODULE.
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstddef>
#include <atomic>
#include <cstdint>
#include "shared.h"

namespace ub {

// ---- log: <game>\Binaries\unbound.log
void Log(const char* fmt, ...);
// One diagnostic per fallback site, even if the next frame runs out of memory too.
struct MemoryWarning {
    std::atomic_flag said{};
    void operator()(const char* feature) {
        if (!said.test_and_set(std::memory_order_relaxed)) Log("%s: not enough memory, skipping", feature);
    }
};
void LogCallers(uintptr_t esp);     // whatever on the stack looks like a return address (src/core/crash.cpp)

// ---- settings: unbound.ini beside the DLL. Only test builds accept UNBOUND_<Section>_<Key> overrides.
int   CfgInt(const char* section, const char* key, int def);
float CfgFloat(const char* section, const char* key, float def);
bool  CfgBool(const char* section, const char* key, bool def);
void  CfgStr(const char* section, const char* key, const char* def, char* out, size_t cap);

// Saved values bypass overrides and pending upgrades. Text is UTF-8, file operations are wide.
bool ReadSetting(const char* section, const char* key, const char* fallback, char* out, size_t cap, bool raw = false);
bool WriteSetting(const char* section, const char* key, const char* value);
bool CopySettings(const wchar_t* destination); // never overwrite a backup
bool SettingsWritable();
void ReloadSettings();  // check for edits when opening a settings page

// ---- patching. Everything checks the original bytes first and leaves the game alone on a mismatch.
bool Same(uintptr_t at, const void* expect, size_t n, const char* what);
// Detour a whole function. `expect` are the first bytes of the stock function.
bool HookFn(uintptr_t target, void* detour, void** original, const char* expect, size_t expectLen, const char* what);
// Replace bytes that must currently equal `expect`.
bool PatchBytes(uintptr_t at, const void* bytes, const void* expect, size_t len, const char* what);
// Retarget one E8/E9 rel32 whose current target must be `expectTarget`. Returns the old target through `original`.
bool PatchCall(uintptr_t site, uintptr_t expectTarget, void* detour, const char* what);
// Swap one import of the game exe.
bool HookImport(const char* dll, const char* func, void* detour, void** original, HMODULE of = nullptr);    // of: another module than the game
// Swap one vtable slot whose current value must be `expect` (0 = accept any).
bool HookSlot(uintptr_t vtable, unsigned byteOffset, uintptr_t expect, void* detour, void** original, const char* what);

// ---- modules
struct Module {
    const char* name;
    bool (*early)();            // Inside DllMain, before the engine starts. Install hooks only: no LoadLibrary, no waiting, no engine calls.
    void (*engineReady)();      // Game thread, first engine tick. GEngine and the default objects exist.
    void (*preTick)(float dt);  // Game thread, before every engine tick. dt is real seconds.
    void (*postTick)(float dt); // Game thread, after every engine tick.
    Module* next;
    bool on;
};
struct ModuleReg { explicit ModuleReg(Module* m); };
#define UB_MODULE(ident, NAME, EARLY, READY, PRE, POST) \
    static ub::Module ident##_module = { NAME, EARLY, READY, PRE, POST, nullptr, false }; \
    static ub::ModuleReg ident##_reg(&ident##_module)

// Registration is available before Early. Module::on is meaningful only afterwards.
Module* Registered(const char* name);
bool HasVulkanFile();

// Optional services. Offer a named function in Early. Resolve it once in
// engineReady or later. A missing provider simply returns nullptr.
bool Offer(const char* name, void* fn);
void* Want(const char* name);

// ---- the page in the game's own settings (src/ui/menu.cpp). `apply` gets the new value on the game thread as soon as it is picked, and the old
// one again if the player cancels. Call it in engineReady. A setting without it says "restart" in the menu.
bool RegisterMenuSetting(const char* section, const char* key, void (*apply)(const char* value));

// ---- time
double Now();               // seconds, monotonic, QueryPerformanceCounter
// A number that one thread counts up and another reads for the log. Costs the counting thread no more than a plain variable. Never reset it: the
// reader remembers what it saw last and takes the difference, which also survives the wrap-around.
struct Counter {
    std::atomic<unsigned> n{ 0 };
    void operator+=(unsigned more) { n.store(n.load(std::memory_order_relaxed) + more, std::memory_order_relaxed); }
    unsigned Since(unsigned& last) const { const unsigned now = n.load(std::memory_order_relaxed), d = now - last; last = now; return d; }
};
constexpr double kStockDt = 1.0 / 62.0;   // the rate the game was tuned at
// The per-second-correct replacement for "x *= k once per stock tick" at any dt.
double DecayPerStockTick(double k, double dt);

HMODULE Self();

// Called once per frame right before the engine reads the clock and the input devices (AMD Anti-Lag 2, when the renderer has it).
void BeforeInput();

// Typed access to engine memory.
template <class T> inline T& At(const void* base, unsigned off) { return *(T*)((char*)base + off); }
template <class T> inline T& Global(uintptr_t a) { return *(T*)a; }
inline uintptr_t VT(const void* obj, unsigned byteOffset) { return *(uintptr_t*)(*(uintptr_t*)obj + byteOffset); }

} // namespace ub
