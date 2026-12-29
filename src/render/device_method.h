// One original method per vtable. Other modules may add a hook above ours.
#pragma once
#include "../core/core.h"

namespace ub {
template<class Fn, unsigned Index> class DeviceMethod {
    struct Entry {
        std::atomic<uintptr_t> table{};
        Fn previous{};
    } entries[16];
    SRWLOCK lock = SRWLOCK_INIT;
public:
    Fn Previous(const void* object) const {
        const auto table = *static_cast<const uintptr_t*>(object);
        for (auto& e : entries) {
            const auto at = e.table.load(std::memory_order_acquire);
            if (at == table) return e.previous;
            if (!at) break;
        }
        return nullptr;
    }
    bool Install(const void* object, Fn hook, const char* name) {
        if (!object) return false;
        if (Previous(object)) return true;
        AcquireSRWLockExclusive(&lock);
        const auto table = *static_cast<const uintptr_t*>(object);
        bool ok = false;
        for (auto& e : entries) {
            if (e.table == table) { ok = true; break; }
            if (e.table) continue;
            constexpr unsigned offset = Index * sizeof(void*);
            const auto current = VT(object, offset);
            if (!current || current == uintptr_t(hook)) break;
            e.previous = Fn(current);
            e.table.store(table, std::memory_order_release);
            void* prior;
            ok = HookSlot(table, offset, current, (void*)hook, &prior, name);
            if (!ok) e.table = 0;
            break;
        }
        ReleaseSRWLockExclusive(&lock);
        if (!ok) Log("SKIP %s: no usable device slot", name);
        return ok;
    }
};
}
