// The memory of the PhysX threads stays out of the pool for quickly loaded shapes.
//
// PhysXExtensions.dll stands between PhysX and the game's memory manager. While the game thread prepares a collision shape, it hands out pieces of one
// small pool, does nothing for "free", and starts from the beginning of the pool with the next shape. Requests of other threads should go past it: the
// library compares GetCurrentProcess() and GetCurrentThread(), but these return the same two constants everywhere. In the original game nobody else
// asks at that time. Here cloth and glass are calculated beside the game thread. They got memory that was given away again, or none when the pool was
// full: the crash in the self-collision of a cloth at the end of a level (PhysXCore.dll+F0026, "Reallocation during acceleration").
//
// Every thread but the game's own now asks the game's memory manager, as the library meant to do.
#include "../core/core.h"
#include <cstring>

namespace {
using ub::At;
DWORD owner;                                                 // the thread that loads shapes
void* original[6];                                           // malloc with file and type, with file, with type, plain; realloc; free

template <int I, class... A> void* __fastcall Ask(void* pool, void* edx, A... a) {
    using Fn = void*(__fastcall*)(void*, void*, A...);
    if (GetCurrentThreadId() == owner) return ((Fn)original[I])(pool, edx, a...);
    void* manager = At<void*>(pool, 4);                      // the one of the game, with the same table
    return ((Fn)At<void**>(manager, 0)[I])(manager, edx, a...);
}
void* const ours[6] = {
    (void*)Ask<0, int, const char*, int, const char*, int>, (void*)Ask<1, int, const char*, int>, (void*)Ask<2, int, int>, (void*)Ask<3, int>,
    (void*)Ask<4, void*, int>, (void*)Ask<5, void*>
};

bool Guard(char* library, DWORD thread) {
    constexpr unsigned size = 0x2A000, table = 0x1B6C4, slots[6] = { 0x3650, 0x35F0, 0x37B0, 0x3760, 0x38B0, 0x3980 };
    const auto nt = (IMAGE_NT_HEADERS*)(library + ((IMAGE_DOS_HEADER*)library)->e_lfanew);
    if (nt->OptionalHeader.SizeOfImage != size || nt->FileHeader.TimeDateStamp != 0x479779C5) return false;
    void** entry = (void**)(library + table);
    for (int i = 0; i < 6; ++i) if (entry[i] != library + slots[i]) return false;
    DWORD old;
    if (!VirtualProtect(entry, sizeof ours, PAGE_READWRITE, &old)) return false;
    memcpy(original, entry, sizeof original);
    owner = thread;
    for (int i = 0; i < 6; ++i) InterlockedExchangePointer(&entry[i], ours[i]);
    VirtualProtect(entry, sizeof ours, old, &old);
    return true;
}

#ifndef UB_QUICK_LOAD_TEST
void Ready() {                                               // first engine tick, on the game thread: the library is loaded, no scene has run yet
    const auto library = (char*)GetModuleHandleA("PhysXExtensions.dll");
    if (!library || !Guard(library, GetCurrentThreadId())) ub::Log("SKIP quick shapes: %s", library ? "unknown PhysXExtensions.dll" : "no PhysXExtensions.dll");
}
#endif
}
#ifndef UB_QUICK_LOAD_TEST
UB_MODULE(quickShapes, "QuickShapes", nullptr, Ready, nullptr, nullptr);
#endif
