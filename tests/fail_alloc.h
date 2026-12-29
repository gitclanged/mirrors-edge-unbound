// Refuse one request and count live allocations, including new[] and nothrow new.
#pragma once
#include <cstdlib>
#include <new>
namespace fault {
inline int after = -1, live;
}
void* operator new(size_t n) {
    if (fault::after >= 0 && !fault::after--) throw std::bad_alloc();
    if (void* p = malloc(n ? n : 1)) { ++fault::live; return p; }
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { if (p) --fault::live; free(p); }
void operator delete(void* p, size_t) noexcept { ::operator delete(p); }
