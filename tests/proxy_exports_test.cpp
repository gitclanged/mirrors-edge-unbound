// Exercise the x86 jump targets without loading any input library.
#include "../src/core/core.h"
#include <cstdio>
#include <cstring>
static HMODULE library;
static int lookups;
static HRESULT WINAPI RealUnload() { return S_OK; }
static FARPROC WINAPI Lookup(HMODULE, LPCSTR name) {
    ++lookups;
    return !strcmp(name, "DllCanUnloadNow") ? (FARPROC)RealUnload : nullptr;
}
#define LoadLibraryW(path) library
#define GetProcAddress Lookup
#include "../src/core/dllmain.cpp"
#undef GetProcAddress
#undef LoadLibraryW
void ub::Start(HMODULE) {}
HMODULE ub::Self() { return nullptr; }
void ub::LogCallers(uintptr_t) {}

#define CHECK(x) do { if (!(x)) return printf("FAIL line %d: %s\n", __LINE__, #x), 1; } while (0)
int main() {
    const HMODULE self = (HMODULE)1;
    LoadReal(self);
    GUID id{};
    void* result = self;
    CHECK(((decltype(&NoInput))P0)(self, 0, id, &result, nullptr) == E_FAIL && !result);
    CHECK(((decltype(&CannotUnload))P1)() == S_FALSE);
    result = self;
    CHECK(((decltype(&NoClass))P2)(id, id, &result) == CLASS_E_CLASSNOTAVAILABLE && !result);
    CHECK(((decltype(&NoRegistration))P3)() == E_NOTIMPL);
    CHECK(((decltype(&NoRegistration))P4)() == E_NOTIMPL);
    library = self;
    LoadReal(self);
    CHECK(!lookups);
    library = (HMODULE)2;
    LoadReal(self);
    CHECK(lookups == 6 && ((decltype(&CannotUnload))P1)() == S_OK);
    CHECK(!((decltype(&NoJoystickFormat))P5)());
    puts("Missing system library, self and partial exports handled");
    return 0;
}
