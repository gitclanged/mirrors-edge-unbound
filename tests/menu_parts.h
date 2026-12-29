#pragma once
#include "../src/core/order.h"
#include <cassert>
#include <string>

// Build the same linked list as the loader. No DLLs, devices or game widgets.
namespace menu_test {
inline ub::Module* Candidates() {
    static ub::Module modules[_countof(ub::parts::order)];
    ub::Module* head = nullptr;
    for (unsigned i = 0; i < _countof(modules); ++i) {
        const auto& entry = ub::parts::order[i];
        if (entry.owner == ub::parts::Harness) continue;
        modules[i] = {entry.name, nullptr, nullptr, nullptr, nullptr, head, true};
        head = &modules[i];
    }
    return head;
}
inline ub::Module* Modules(unsigned subset) {
    return ub::parts::Sort(Candidates(), ub::parts::Core | subset);
}
inline bool vulkan;
inline std::string MenuSection(const char* path) {
    FILE* f = fopen(path, "rb");
    assert(f);
    std::string bytes;
    for (int c; (c = fgetc(f)) != EOF; ) bytes += char(c);
    fclose(f);
    auto start = bytes.find("[Menu]");
    assert(start != std::string::npos);
    auto end = bytes.find("\n[", start);
    return bytes.substr(start, end == std::string::npos ? end : end + 1 - start);
}

// Deliberately leave listeners for absent modules. Registration must also
// guard live rows and the restart rows included in a Video preset.
inline void SaveBoth(const char* path, unsigned mask) {
    const bool graphics = (mask & ub::parts::Graphics) != 0;
    const auto before = MenuSection(path);
    for (auto& listener : listeners) listener = [](const char*) {};
    for (PageId id : {Video, Unbound}) {
        Tabs tabs{};
        tabs.Build(graphics, Present);
        Changes changes;
        for (int i = 0; i < count; ++i) {
            const auto& s = settings[i];
            changes.used[i] = tabs.available[i] && (id == Unbound || (graphics && s.scope == Video));
            if (!changes.used[i]) continue;
            changes.edits[i].Begin(s, s.fallback, 0);
            changes.edits[i].Step(1);
        }
        changes.Finish(true, true, path, graphics, [](Preset) { return true; });
        // Prove the save happened, even when the preset must be left alone.
        for (int i = 0; i < count; ++i) if (changes.used[i]) {
            const auto& s = settings[i];
            char written[128];
            GetPrivateProfileStringA(s.section, s.key, "missing", written, sizeof written, path);
            assert(!strcmp(written, changes.edits[i].Current(s).value) && strcmp(written, s.fallback));
        }
        if (!graphics) assert(MenuSection(path) == before);
    }
}
}
bool ub::HasVulkanFile() { return menu_test::vulkan; }
