// Pope's office. The window, the blind just inside and the sheet of light
// just outside are all translucent. 107AAA0 uses the view depth of each
// bounding centre. As the camera turns those depths can trade places,
// abruptly tinting a whole pane. Correct only the per-view sort keys.
#include "../core/core.h"
#include <cmath>
#include <cstring>

namespace {
struct Bounds { float x, y, z, ex, ey, ez, radius; };
struct Layer { const void* info; int priority; float depth; };
struct List { Layer* data; int count, capacity; };
static_assert(sizeof(Layer) == 12 && sizeof(List) == 12);

bool Near(float a, float b) { return std::abs(a - b) < 0.25f; }

bool Pane(const Bounds& b) {
    return Near(b.y, 8408) && Near(b.ey, 9) && Near(b.ez, 145)
        && b.ex > 96 && b.ex < 115 && b.x > 3300 && b.x < 7200
        && b.z > 12400 && b.z < 13200;
}
bool Blind(const Bounds& b) {
    if (!Near(b.y, 8397.6f) && !Near(b.y, 8397.3f)) return false;
    return b.ey < 4 && b.z > 13125 && b.z < 13155 &&
           ((Near(b.ex, 103.4f) && (Near(b.x, 3457.6f) || Near(b.x, 3897.6f) || Near(b.x, 4105.6f))) ||
            (Near(b.ex, 116.2f) && Near(b.x, 3676.8f)));
}
bool Light(const Bounds& b) {
    return Near(b.x, 6145) && Near(b.y, 8420.9f) && Near(b.z, 12767.1f)
        && Near(b.ex, 2820.7f) && Near(b.ez, 508.1f);
}

void Align(List& list) {
    for (int i = 0; i < list.count; ++i) {
        auto& layer = list.data[i];
        const auto& b = ub::At<Bounds>(layer.info, 0x2C);
        const bool blind = Blind(b);
        if (!blind && !Light(b)) continue;
        for (int j = 0; j < list.count; ++j) {
            const auto& glass = list.data[j];
            if (glass.priority != layer.priority) continue;
            const auto& p = ub::At<Bounds>(glass.info, 0x2C);
            if (!Pane(p)) continue;
            if (blind) {
                if (std::abs(b.x - p.x) < 12 && Near(p.z, 13104) && layer.depth >= glass.depth)
                    layer.depth = glass.depth - 0.25f;
            } else if (layer.depth <= glass.depth) {
                layer.depth = glass.depth + 0.25f;
            }
        }
    }
}

void __fastcall Sort(List* list, int remaining) {
    // SDPG_World is the second of five groups. 33C is the first group.
    if (remaining == 4 && list->count > 1) {
        const char* view = reinterpret_cast<const char*>(list) - 0x354;
        const float* eye = &ub::At<float>(view, 0x1D0);
        if (eye[0] > 3336 && eye[0] < 5632 && eye[1] > 5536 && eye[1] < 8408 &&
            eye[2] > 12100 && eye[2] < 13250 && eye[3] > 0)
            Align(*list);
    }
    using Original = void(__thiscall*)(List*);
    ((Original)0x1072BB0)(list);
}

__declspec(naked) void SortGroup() {
    __asm {
        mov edx, edi
        jmp Sort
    }
}

bool Early() {
    // EDI counts the remaining groups. ESI advances by a pair of lists.
    const char loop[] = "\x8D\xB0\x3C\x03\x00\x00\xBF\x05\x00\x00\x00\x8B\xCE"
                        "\xE8\x95\xE7\x38\x00\x83\xC6\x18\x83\xEF\x01\x75\xF1";
    if (memcmp((const void*)0xCE4409, loop, sizeof loop - 1)) {
        ub::Log("SKIP OfficeWindows: unexpected translucency loop at CE4409");
        return false;
    }
    return ub::PatchCall(0xCE4416, 0x1072BB0, (void*)SortGroup, "office windows");
}
} // namespace
UB_MODULE(officeWindows, "OfficeWindows", Early, nullptr, nullptr, nullptr);
