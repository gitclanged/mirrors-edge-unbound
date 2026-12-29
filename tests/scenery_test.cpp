// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
// Exercise the actual compact constructor with the game's sparse allocation layout.
#include "game_image.h"
#include "../src/render/scenery.cpp"
#include <cmath>
#include <initializer_list>

static void (*change)(const char*);
bool ub::RegisterMenuSetting(const char* section, const char* key, void (*fn)(const char*)) {
    CHECK(!strcmp(section, "Graphics") && !strcmp(key, "SceneryDistance"));
    change = fn;
    return true;
}

int main() {
    game::Load();
    CHECK(Early());
    Ready();
    CHECK(change && requested == 0);
    static char scene[0x1000], renderer[0x110], other[0x1000], proxy[0x80], info[131][0xAC];
    static Compact slots[131];
    At<void*>(renderer, 0) = scene;
    At<Compact*>(scene, 0xE18) = slots;
    auto& live = At<Bits>(scene, 0xE30);
    live.count = 65;
    live.local[0] = 1;
    live.local[1] = 1u << 31;
    live.local[2] = ~0u; // only bit zero is in range
    auto add = [&](unsigned i, float distance) {
        At<void*>(info[i], 4) = scene;
        At<void*>(info[i], 8) = proxy;
        At<float>(info[i], 0x48) = distance;
        At<float>(info[i], 0x2C) = 91;
        CHECK(Make(&slots[i], nullptr, info[i]) == &slots[i]);
        CHECK(slots[i].info == info[i] && At<float>(&slots[i], 0x10) == 91);
    };
    add(0, 12000);
    add(63, 30000);
    add(64, world);
    Prepare(renderer);
    CHECK(!currentScene && slots[0].farthest == 12000);
    change("1");
    CHECK(slots[0].farthest == 12000); // game thread cannot change a half-drawn picture
    Prepare(renderer);
    CHECK(slots[0].farthest == 24000 && slots[63].farthest == 60000 && slots[64].farthest == world);
    CHECK(At<float>(info[0], 0x48) == 12000);
    add(0, 12000); // transform update
    CHECK(slots[0].farthest == 24000);
    unsigned heap[5] = { 1, 0, 1, 0, 4 };
    live.heap = heap;
    live.count = 131;
    slots[63].info = nullptr; // no longer allocated
    add(130, 6000);
    CHECK(slots[130].farthest == 12000);
    change("2");
    Prepare(renderer);
    CHECK(slots[0].farthest == world && slots[130].farthest == world && slots[63].farthest == 60000);
    for (auto offset : {0x100, 0x104, 0}) {
        if (offset) At<int>(renderer, offset) = 1;
        else ub::enlargedMirrorRenderer = renderer;
        Prepare(renderer);
        CHECK(slots[0].farthest == 12000 && slots[130].farthest == 6000);
        if (offset) At<int>(renderer, offset) = 0;
        ub::enlargedMirrorRenderer = nullptr;
        Prepare(renderer);
        CHECK(slots[0].farthest == world);
    }
    At<void*>(renderer, 0) = other;
    change("0");
    Prepare(renderer);
    At<void*>(renderer, 0) = scene;
    Prepare(renderer);
    CHECK(slots[0].farthest == 12000 && slots[130].farthest == 6000);
    change("1");
    Prepare(renderer);
    change("invalid");
    Prepare(renderer);
    CHECK(slots[0].farthest == 12000);
    CHECK(Distance(-1, 2) == -1 && Distance(0, 2) == 0 && std::isnan(Distance(NAN, 1)));
    CHECK(Distance(INFINITY, 1) == INFINITY && Distance(world * 2, 2) == world * 2);
    // A mismatch at any of the three sites must reject the entire group.
    for (auto address : {0xBCAE13, 0xBC2419, 0xCE6CCB}) {
        auto& byte = ub::Global<unsigned char>(address);
        byte ^= 1;
        CHECK(!Early());
        byte ^= 1;
    }
    puts("scenery: compact creation, live changes, holes, captures and stock restoration passed");
}
