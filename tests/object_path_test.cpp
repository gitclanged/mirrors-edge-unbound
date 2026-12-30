// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
#include "game_image.h"
#include "../src/core/script.cpp"

int main() {
    game::Load();
    // Verify the fixed hash location/count and the actual runtime array
    // growth code, with the test executable's replacement allocator.
    CHECK(!memcmp((void*)0x11134B1,"\xB9\x00\x10\x00\x00\xBF\xD8\xA7\x04\x02\xF3\xAB",12));
    struct Table { void* data; int count, capacity; } table{};
    auto add = (int(__thiscall*)(Table*,int,int,int))0x40ADC0;
    for (int i = 0; i < 100000; ++i) {
        int prior = table.capacity;
        CHECK(add(&table,1,4,8) == i && table.count == i+1);
        CHECK(table.capacity == (i < prior ? prior : i+1+(i+1)*3/8+16));
    }
    _aligned_free(table.data);
    // Publish names through the game's fixed hash heads while the resizable
    // index still points to an obsolete table. Do this on a cold lookup too.
    struct Entry { int id, flags[2]; Entry* next; wchar_t text[16]; };
    static_assert(offsetof(Entry, text) == 0x10);
    Entry package{1, {}, nullptr, L"Package"}, item{2, {}, &package, L"Item"};
    Entry other{3, {}, &item, L"Other"};
    auto heads = (Entry**)0x204A7D8;
    heads[11] = &item;
    Entry* stale[4]{};
    ub::Global<Entry**>(0x204E7D8) = stale;
    ub::Global<int>(0x204E7DC) = 4;
    char root[64]{}, child[64]{}, path[64];
    ub::At<int>(root, 0x2C) = 1;
    ub::At<void*>(child, 0x28) = root;
    ub::At<int>(child, 0x2C) = 2;
    ub::At<int>(child, 0x30) = 4;
    ub::ObjectPath(child, path, sizeof path);
    CHECK(!strcmp(path, "Package.Item_3"));
    heads[11] = &other;
    ub::Global<Entry**>(0x204E7D8) = nullptr;
    ub::At<int>(child, 0x2C) = 3;
    ub::ObjectPath(child, path, sizeof path);
    CHECK(!strcmp(path, "Package.Other_3"));
    ub::ObjectPath(child, path, 5);
    CHECK(!strcmp(path, "Pack"));
    Entry high{400000, {}, &other, L"Late"};
    heads[11] = &high;
    ub::At<int>(child, 0x2C) = high.id;
    ub::ObjectPath(child, path, sizeof path);
    CHECK(!strcmp(path, "Package.Late_3"));
    puts("Object paths survive name array relocation and late hash insertions");
}
