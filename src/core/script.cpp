#include "script.h"
#include "step_hooks.h"
#include <cstdio>
#include <cstring>

namespace ub {
namespace {
constexpr uintptr_t kObjects = 0x204A344, kNames = 0x204E7D8, kProcessInternal = 0x1148D50;
constexpr unsigned kOuter = 0x28, kName = 0x2C, kClass = 0x34, kSuper = 0x3C, kNext = 0x40, kChildren = 0x4C, kPropOffset = 0x64, kFunc = 0xAC;

// ObjectPath also runs on the render thread. The name index starts empty,
// grows to 17 and can move on any later add (1117746 -> 40ADC0). Instead
// use the 4096 fixed hash heads cleared at 11134B1. Entries are initialized
// before publication at 111776B, prepend only and live until 11172A0.
// Cache by index so only new entries need walking when streaming a level.
const char* PathName(int index) {
    if (index < 0) return nullptr;
    using Entry = const char*;
    static std::atomic<Entry> entries[1 << 18]{}, visited[4096]{};
    static_assert(std::atomic<Entry>::is_always_lock_free);
    const bool cached = unsigned(index) < _countof(entries);
    if (cached) {
        if (auto e = entries[index].load(std::memory_order_relaxed)) return e;
    }
    auto heads = reinterpret_cast<Entry*>(0x204A7D8);
    for (unsigned i = 0; i < _countof(visited); ++i) {
        // Read the marker first. Another reader may be filling the same bucket.
        auto stop = cached ? visited[i].load(std::memory_order_acquire) : nullptr;
        auto head = std::atomic_ref<Entry>(heads[i]).load(std::memory_order_acquire);
        if (head == stop) continue;
        for (auto e = head; e && e != stop; e = At<Entry>(e, 0xC)) {
            auto id = At<unsigned>(e, 0);
            if (id < _countof(entries)) entries[id].store(e, std::memory_order_relaxed);
            else if (id == unsigned(index)) return e;
        }
        visited[i].store(head, std::memory_order_release);
    }
    return cached ? entries[index].load(std::memory_order_relaxed) : nullptr;
}
bool NameIs(const void* obj, const char* s, size_t n) {
    int idx = At<int>(obj, kName); int num = At<int>(obj, kName + 4);
    if (idx < 0 || idx >= Global<int>(kNames + 4) || num != 0) return false;
    char* e = Global<char**>(kNames)[idx];
    if (!e) return false;
    const wchar_t* w = (const wchar_t*)(e + 0x10);
    for (size_t i = 0; i < n; ++i) if (towlower(w[i]) != (wint_t)tolower((unsigned char)s[i])) return false;
    return w[n] == 0;
}
bool PathIs(const void* obj, const char* path) {           // compare from the last part outwards
    const char* end = path + strlen(path);
    for (;;) {
        const char* p = end; while (p > path && p[-1] != '.') --p;
        if (!obj || !NameIs(obj, p, end - p)) return false;
        obj = At<void*>(obj, kOuter);
        if (p == path) return obj == nullptr;
        end = p - 1;
    }
}
struct Hook { void* fn; ScriptHandler h; };
Hook g_hooks[128]; int g_count;
ScriptHandler g_variable[128];
using Native_t = void(__fastcall*)(void*, void*, Frame*, void*);

// Runs the newest hook of this function below `from`, or the script itself when there is none left.
void Run(void* self, Frame* f, void* result, int from) {
    for (int i = from - 1; i >= 0; --i) if (g_hooks[i].fn == f->node) {
        ScriptCall c{ self, *f, result, false, i };
        g_hooks[i].h(c);
        return;
    }
    ((Native_t)kProcessInternal)(self, nullptr, f, result);
}
void __fastcall Thunk(void* self, void*, Frame* f, void* result) { Run(self, f, result, g_count); }
// The engine calls script functions through their Func pointer, but a script calling another script jumps straight to ProcessInternal
// (the only direct call to it). Send that one through Func too, or most hooks would never run.
void __fastcall CallScript(void* self, void*, Frame* f, void* result) { ((Native_t)At<void*>(f->node, kFunc))(self, nullptr, f, result); }
} // namespace

void ScriptCall::original() { if (!done) { done = true; Run(self, &f, result, hook); } }

void* FindObject(const char* cls, const char* path) {
    void** o = Global<void**>(kObjects); int n = Global<int>(kObjects + 4);
    for (int i = 0; i < n; ++i)
        if (o[i] && At<void*>(o[i], kClass) && NameIs(At<void*>(o[i], kClass), cls, strlen(cls)) && PathIs(o[i], path)) return o[i];
    return nullptr;
}
void EachObject(void (*f)(void*, void*), void* arg) {
    void** o = Global<void**>(kObjects); int n = Global<int>(kObjects + 4);
    for (int i = 0; i < n; ++i) if (o[i] && At<void*>(o[i], kClass)) f(o[i], arg);
}
void ObjectPath(const void* obj, char* out, size_t cap) {
    const void* chain[16]; int n = 0; for (; obj && n < 16; obj = At<void*>(obj, kOuter)) chain[n++] = obj;
    size_t k = 0;
    while (n--) {
        int num = At<int>(chain[n], kName + 4);
        auto e = PathName(At<int>(chain[n], kName));
        for (const wchar_t* w = e ? (const wchar_t*)(e + 0x10) : L"?"; *w && k + 1 < cap; ++w) out[k++] = (char)*w;
        if (num && k + 12 < cap) k += sprintf_s(out + k, cap - k, "_%d", num - 1);
        if (n && k + 1 < cap) out[k++] = '.';
    }
    if (cap) out[k] = 0;
}
int FieldOffset(void* s, const char* name) {
    for (; s; s = At<void*>(s, kSuper))
        for (void* c = At<void*>(s, kChildren); c; c = At<void*>(c, kNext))
            if (NameIs(c, name, strlen(name))) return At<int>(c, kPropOffset);
    return -1;
}
bool IsA(const void* obj, const void* cls) {
    for (void* c = obj ? ClassOf(obj) : nullptr; c; c = At<void*>(c, kSuper)) if (c == cls) return true;
    return false;
}
bool HookScript(const char* path, ScriptHandler h) {
    void* fn = FindObject("Function", path);
    if (!fn) { Log("SKIP script %s: not found", path); return false; }
    void*& func = At<void*>(fn, kFunc);
    if ((uintptr_t)func != kProcessInternal && func != (void*)Thunk) { Log("SKIP script %s: not a plain script function (%p)", path, func); return false; }
    static bool direct = PatchCall(0x114AB09, 0x1148D50, (void*)CallScript, "script to script calls");
    if (!direct) { Log("SKIP script %s", path); return false; }
    if (g_count >= (int)(sizeof g_hooks / sizeof g_hooks[0])) { Log("SKIP script %s: table full", path); return false; }
    if (steps::Recording() && !steps::DrawsHUD(path)) g_variable[g_count] = h;
    g_hooks[g_count] = { fn, h }; ++g_count;
    func = (void*)Thunk;
    return true;
}
void steps::StockScripts(bool enable) {
    // Preserve the order of any other handlers on the same function.
    for (int i = 0; i < g_count; ++i) if (g_variable[i])
        g_hooks[i].h = enable ? +[](ScriptCall& call) { call.original(); } : g_variable[i];
}
} // namespace ub
