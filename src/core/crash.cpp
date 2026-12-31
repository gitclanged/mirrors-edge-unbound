// When the game dies, unbound.log says where. The engine catches its own errors and often closes without a word.
#include "core.h"
#include "paths.h"
#include <cstdio>
#include <cstring>

namespace {
void Name(uintptr_t a, char* out, size_t cap) {
    HMODULE m = nullptr;
    ub::paths::Path p;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)a, &m)) {
        const DWORD n = GetModuleFileNameW(m, p, _countof(p));
        if (m == GetModuleHandleW(nullptr)) { snprintf(out, cap, "%X", unsigned(a)); return; }
        if (n && n < _countof(p)) {
            const auto slash = wcsrchr(p, L'\\');
            snprintf(out, cap, "%s+%X", ub::paths::Utf8(slash ? slash + 1 : p).text, unsigned(a - uintptr_t(m)));
            return;
        }
    }
    snprintf(out, cap, "?%X", unsigned(a));
}
bool Code(uintptr_t a) {
    // Looking for a call instruction must not trip another program's guard page.
    MEMORY_BASIC_INFORMATION i;
    return VirtualQuery((void*)a, &i, sizeof i) == sizeof i && i.State == MEM_COMMIT &&
           !(i.Protect & PAGE_GUARD) && (i.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
}
} // namespace
void ub::LogCallers(uintptr_t esp) {
    char at[80];
    char line[900]; int n = 0, found = 0; line[0] = 0;                                                        // whatever on the stack looks like a return address
    NT_TIB* tib = (NT_TIB*)NtCurrentTeb();
    for (uintptr_t* s = (uintptr_t*)(esp & ~3u); s < (uintptr_t*)tib->StackBase && found < 40; ++s) {
        uintptr_t a = *s; if (a < 0x10000 || !Code(a - 7) || !Code(a)) continue;
        const uint8_t* b = (const uint8_t*)a; if (b[-5] != 0xE8 && !(b[-2] == 0xFF && (b[-1] & 0x38) == 0x10) && !(b[-3] == 0xFF && (b[-2] & 0x38) == 0x10) && !(b[-6] == 0xFF && (b[-5] & 0x38) == 0x10)) continue;
        Name(a, at, sizeof at); ++found; n += sprintf_s(line + n, sizeof line - n, " %s", at);
        if (n > 780) break;
    }
    Log("  called from:%s", line);
}
namespace {
LONG CALLBACK Caught(EXCEPTION_POINTERS* e) {
    const EXCEPTION_RECORD& r = *e->ExceptionRecord; const CONTEXT& c = *e->ContextRecord; static volatile LONG count;
    if (r.ExceptionCode != EXCEPTION_ACCESS_VIOLATION && r.ExceptionCode != EXCEPTION_STACK_OVERFLOW && r.ExceptionCode != EXCEPTION_ILLEGAL_INSTRUCTION && r.ExceptionCode != EXCEPTION_INT_DIVIDE_BY_ZERO && r.ExceptionCode != 0xC0000409 && r.ExceptionCode != 0xC0000374) return EXCEPTION_CONTINUE_SEARCH;
    if (InterlockedIncrement(&count) > 3) return EXCEPTION_CONTINUE_SEARCH;                                    // some are handled by whoever caused them
    char at[80]; Name((uintptr_t)r.ExceptionAddress, at, sizeof at);
    ub::Log("ERROR %08X at %s, thread %lu, %s %08X", (unsigned)r.ExceptionCode, at, GetCurrentThreadId(), r.NumberParameters > 1 && r.ExceptionInformation[0] ? "writing" : "reading", r.NumberParameters > 1 ? (unsigned)r.ExceptionInformation[1] : 0);
    ub::Log("  eax %08X ebx %08X ecx %08X edx %08X esi %08X edi %08X ebp %08X esp %08X", (unsigned)c.Eax, (unsigned)c.Ebx, (unsigned)c.Ecx, (unsigned)c.Edx, (unsigned)c.Esi, (unsigned)c.Edi, (unsigned)c.Ebp, (unsigned)c.Esp);
    ub::LogCallers(c.Esp);
    return EXCEPTION_CONTINUE_SEARCH;
}
bool Early() { return AddVectoredExceptionHandler(1, Caught) != nullptr; }
} // namespace
UB_MODULE(crash, "CrashLog", Early, nullptr, nullptr, nullptr);
