// Working with UnrealScript from C++: find objects and fields by name, and run C++ around or instead of a script function.
#pragma once
#include "core.h"

namespace ub {
struct Frame {                 // the engine's script call frame
    void* vtable;
    void* node;                // UFunction being run
    void* object;              // self
    uint8_t* code;
    uint8_t* locals;           // parameters first, already evaluated, then local variables
};

// "Package.Class.Function" or any object path below a package. Linear search: use at engineReady, keep the pointer.
void* FindObject(const char* className, const char* path);
// Every object the engine knows, and the full name of one ("Package.Group.Object").
void EachObject(void (*f)(void* obj, void* arg), void* arg);
void ObjectPath(const void* obj, char* out, size_t cap);
// Byte offset of a variable in a class, or of a parameter or local in a function. -1 when missing. Looks in parent classes too.
int FieldOffset(void* structObj, const char* name);
bool IsA(const void* obj, const void* cls);
inline void* ClassOf(const void* obj) { return At<void*>(obj, 0x34); }

// Runs instead of the script function. Call `original()` for the stock behaviour (at most once).
// Several modules can hook one function: the last one added runs first and its original() runs the one before it.
struct ScriptCall {
    void* self; Frame& f; void* result;
    void original();
    template <class T> T& local(int off) { return *(T*)(f.locals + off); }
    template <class T> T& field(int off) { return *(T*)((char*)self + off); }
    bool done;
    int hook = -1;
};
using ScriptHandler = void (*)(ScriptCall&);
bool HookScript(const char* path, ScriptHandler h);
} // namespace ub
