// Only inspect page protection. Do not install the handler or cause a fault.
#include "../src/core/crash.cpp"

int main() {
    void* page = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!page) return 1;
    const auto at = (uintptr_t)page;
    if (Code(at)) return 2;
    DWORD old;
    if (!VirtualProtect(page, 4096, PAGE_EXECUTE_READ, &old) || !Code(at)) return 3;
    if (!VirtualProtect(page, 4096, PAGE_EXECUTE_READ | PAGE_GUARD, &old) || Code(at)) return 4;
    if (!VirtualProtect(page, 4096, PAGE_EXECUTE, &old) || !(old & PAGE_GUARD) || Code(at)) return 5;
    if (!VirtualFree(page, 0, MEM_RELEASE) || Code(at)) return 6;
    puts("Crash log skips guard, execute-only and unmapped pages");
    return 0;
}
