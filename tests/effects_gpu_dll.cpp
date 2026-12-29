// One version of the drawn effects as a DLL for tests\effects_gpu.cpp: the real files (found through /I), with the mod's services doing nothing.
#include "effects.cpp"
#include <cstdlib>
#include <cstdio>
namespace ub {
SharedState g_shared{};
ModuleReg::ModuleReg(Module* m) { if (m->early) m->early(); }
void Log(const char*, ...) {}
static const char* Env(const char* s, const char* k) { static char n[128]; sprintf_s(n, "UNBOUND_%s_%s", s, k); return getenv(n); }
int CfgInt(const char* s, const char* k, int d) { auto e = Env(s, k); return e ? atoi(e) : d; }
float CfgFloat(const char* s, const char* k, float d) { auto e = Env(s, k); return e ? (float)atof(e) : d; }
bool CfgBool(const char* s, const char* k, bool d) { return CfgInt(s, k, d) != 0; }
bool HookFn(uintptr_t, void*, void**, const char*, size_t, const char*) { return true; }
bool PatchCall(uintptr_t, uintptr_t, void*, const char*) { return true; }
bool HookSlot(uintptr_t, unsigned, uintptr_t, void*, void**, const char*) { return true; }
bool RegisterMenuSetting(const char*, const char*, void (*)(const char*)) { return true; }
bool RunPre(const ViewContext& v) { bool r = false; for (int i = 0; i < g_numEffects; ++i) if (g_effects[i].onPreFog) r |= g_effects[i].onPreFog(v); return r; }
void RunPost(const PostSceneContext& p) { for (int i = 0; i < g_numEffects; ++i) if (g_effects[i].onPostScene) g_effects[i].onPostScene(p); }
}
extern "C" __declspec(dllexport) bool __cdecl Pre(const ub::ViewContext* v) { return ub::RunPre(*v); }
extern "C" __declspec(dllexport) void __cdecl Post(const ub::PostSceneContext* p) { ub::RunPost(*p); }
__if_exists(ub::MakeDepthReadable) { extern "C" __declspec(dllexport) void __cdecl ReadableDepth() {} }
