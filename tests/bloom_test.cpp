// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
#include "game_image.h"
#include "../src/render/bloom.cpp"

bool ub::PatchBytes(uintptr_t at, const void* bytes, const void* expect, size_t len, const char*) {
    if (memcmp((void*)at, expect, len)) return false;
    memcpy((void*)at, bytes, len);
    return true;
}
int main() {
    game::Load();
    auto construct = (void*(__thiscall*)(void*,void*,void*))0xFDB380;
    char effect[0xA4]{}, settings[0x40]{}, reference[0x44]{}, actual[0x44]{};
    ub::At<float>(effect,0xA0) = 1.45f;
    ub::At<float>(settings,4) = .65f;
    ub::At<float>(settings,0x14) = .5f;
    ub::At<float>(settings,0x18) = .75f;
    for (int flags = -1; flags <= 3; ++flags) {
        void* volume = flags == -1 ? nullptr : settings;
        ub::At<int>(settings,0) = flags;
        CHECK(Set(100));
        CHECK(!memcmp((void*)store,original,5));
        construct(reference,effect,volume);
        float base = ub::At<float>(reference,0x34);
        CHECK(base == (!volume ? 1.45f : (flags & 1) ? .65f : 0.f));
        for (int i = 0; i <= 200; i += 10) {
            CHECK(Set(i));
            construct(actual,effect,volume);
            ub::At<float>(reference,0x34) = base * (i / 100.f);
            CHECK(!memcmp(reference, actual, sizeof actual));
        }
    }
    CHECK(Set(100));
    ub::Global<uint8_t>(store) ^= 1;
    CHECK(!Set(0) && !installed);
    puts("Real bloom constructor, all strengths, volume flags, fallback and mismatch passed");
}
