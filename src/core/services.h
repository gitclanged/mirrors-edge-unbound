#pragma once
#include "core.h"
#include <cstring>

namespace ub::parts {
// Names and functions live as long as their modules. No allocation under
// the loader lock and no lookup in tick or render callbacks.
struct Services {
    enum Phase { Before, Early, Sealed, Ready } phase = Before;
    struct Entry { const char* name; void* fn; } entries[32]{};
    unsigned count{};
    bool invalid{};

    void* Find(const char* name) const {
        for (unsigned i = 0; i < count; ++i)
            if (!strcmp(name, entries[i].name)) return entries[i].fn;
        return nullptr;
    }
    bool Offer(const char* name, void* fn) {
        if (phase != Early || !fn || !name || !*name || count == _countof(entries) || Find(name)) {
            invalid = true;
            Log("ERROR invalid Offer for %s", name ? name : "(null)");
            return false;
        }
        entries[count++] = { name, fn };
        return true;
    }
    void* Want(const char* name) {
        if (phase != Ready || !name || !*name) {
            invalid = true;
            Log("ERROR invalid Want for %s", name ? name : "(null)");
            return nullptr;
        }
        return Find(name);
    }
};
} // namespace ub::parts
