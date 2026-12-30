// link: user32.lib
// Decision table, HID classification, hotplug order permutations, and ButtonPrompts modes for Sony pads.
#include "../src/input/sony.h"
#include "../src/input/input.cpp"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <vector>

namespace ub::steps { Module* Find(const char*) { return nullptr; } }
namespace ub::viewport { bool Install(InputKey_t, InputAxis_t) { return false; } }

using namespace ub::sony;

namespace {

int g_fails = 0;
#define CHECK(x) do { if (!(x)) { ++g_fails; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

HidSummary Hid(std::initializer_list<HidPad> list, const uint16_t* kb = nullptr, int kbCount = 0) {
    return Classify(list.begin(), list.size(), kb, kbCount);
}

void TestIgAndUsageHelpers() {
    CHECK(!HasIg(nullptr));
    CHECK(!HasIg(""));
    CHECK(!HasIg("IG"));
    CHECK(HasIg("\\\\?\\HID#VID_045E&PID_02EA&IG_00#7&1234#"));
    CHECK(HasIg("\\\\?\\hid#vid_045e&pid_028e&ig_02#7&abcd#"));
    CHECK(HasIg("IG_00"));
    CHECK(!HasIg("\\\\?\\HID#VID_054C&PID_0CE6#7&1234#"));

    CHECK(IsGamepadUsage(1, 4));
    CHECK(IsGamepadUsage(1, 5));
    CHECK(!IsGamepadUsage(1, 2));  // mouse
    CHECK(!IsGamepadUsage(1, 6));  // keyboard
    CHECK(!IsGamepadUsage(12, 1)); // consumer control
}

void TestSonyModelsAndUnknownSonyPid() {
    const uint16_t sonyPids[] = {
        kDualShock4V1,      // 05C4
        kDualShock4V2,      // 09CC
        kDualShock4Adapter, // 0BA0
        kDualSense,         // 0CE6
        kDualSenseEdge,     // 0DF2
        0x0268,             // DualShock 3 / other 054C gamepad
        0x9999              // future 054C gamepad
    };
    const uint16_t virtualOrUnknownSlots[] = { kMicrosoft, kValve, 0 };

    for (uint16_t pid : sonyPids) {
        const HidSummary solo = Hid({ { kSony, pid, false } });
        CHECK(solo.sony && !solo.other && !solo.Ambiguous());

        const HidSummary withViGEm = Hid({ { kSony, pid, false }, { kMicrosoft, kViGEm360, true } });
        CHECK(withViGEm.sony && !withViGEm.other);

        const HidSummary withSteam = Hid({ { kSony, pid, false }, { kValve, 0x11FF, true } });
        CHECK(withSteam.sony && !withSteam.other);

        const HidSummary withBothVirtual = Hid({
            { kSony, pid, false },
            { kMicrosoft, kViGEm360, true },
            { kValve, 0x11FF, true },
            { kMicrosoft, 0x0B13, false } // non-IG 045E collection is not an XInput pad
        });
        CHECK(withBothVirtual.sony && !withBothVirtual.other);

        for (uint16_t slotVid : virtualOrUnknownSlots) {
            const Decision d1 = Decide(slotVid, solo);
            const Decision d2 = Decide(slotVid, withViGEm);
            const Decision d3 = Decide(slotVid, withSteam);
            const Decision d4 = Decide(slotVid, withBothVirtual);
            CHECK(d1.sony && !d1.ambiguous);
            CHECK(d2.sony && !d2.ambiguous);
            CHECK(d3.sony && !d3.ambiguous);
            CHECK(d4.sony && !d4.ambiguous);
        }
    }
}

void TestDecisionTableAllVendors() {
    const HidSummary empty = Hid({});
    const HidSummary onlyViGEm = Hid({ { kMicrosoft, kViGEm360, true } }); // real wired 360 pad without Sony
    const HidSummary onlyXboxOne = Hid({ { kMicrosoft, 0x02EA, true } });
    const HidSummary onlySony = Hid({ { kSony, kDualSense, false }, { kMicrosoft, kViGEm360, true } });
    const HidSummary sonyAndXbox = Hid({
        { kSony, kDualSense, false },
        { kMicrosoft, kViGEm360, true },
        { kMicrosoft, 0x0B12, true } // Xbox Series physical IG_ pad
    });
    const HidSummary sonyAndThirdParty = Hid({
        { kSony, kDualShock4V2, false },
        { kValve, 0x11FF, true },
        { 0x2DC8, 0x3106, true } // 8BitDo physical pad
    });

    // 1. Active slot vendor 054C -> always Sony, regardless of HID table.
    for (HidSummary h : { empty, onlyViGEm, onlyXboxOne, onlySony, sonyAndXbox, sonyAndThirdParty }) {
        const Decision d = Decide(kSony, h);
        CHECK(d.sony && !d.ambiguous);
    }

    // 2. Active slot vendor known and real, neither 045E nor 28DE nor 0 -> never Sony.
    const uint16_t otherRealVendors[] = { 0x046D, 0x2DC8, 0x057E, 0x1532, 0x0F0D, 0x20D6 };
    for (uint16_t vid : otherRealVendors) {
        for (HidSummary h : { empty, onlySony, sonyAndXbox }) {
            const Decision d = Decide(vid, h);
            CHECK(!d.sony && !d.ambiguous);
        }
    }

    // 3. Active slot vendor 045E, 28DE, or 0 (unknown):
    for (uint16_t slotVid : { kMicrosoft, kValve, uint16_t(0) }) {
        // No Sony pad connected (including a real wired 360 pad 045E:028E alone) -> not Sony.
        CHECK(!Decide(slotVid, empty).sony && !Decide(slotVid, empty).ambiguous);
        CHECK(!Decide(slotVid, onlyViGEm).sony && !Decide(slotVid, onlyViGEm).ambiguous);
        CHECK(!Decide(slotVid, onlyXboxOne).sony && !Decide(slotVid, onlyXboxOne).ambiguous);

        // Sony pad connected and no physical other pad -> Sony.
        CHECK(Decide(slotVid, onlySony).sony && !Decide(slotVid, onlySony).ambiguous);

        // Both Sony and physical Xbox or physical other pad -> Xbox (not Sony) and ambiguous.
        const Decision mixXbox = Decide(slotVid, sonyAndXbox);
        CHECK(!mixXbox.sony && mixXbox.ambiguous);
        const Decision mixOther = Decide(slotVid, sonyAndThirdParty);
        CHECK(!mixOther.sony && mixOther.ambiguous);
    }

    // 4. Analog keyboards (31E3 and custom configured VIDs) never count anywhere.
    const HidSummary sonyWithWooting = Hid({
        { kSony, kDualSense, false },
        { kWooting, 0x1312, true },
        { kValve, 0x11FF, true }
    });
    CHECK(sonyWithWooting.sony && !sonyWithWooting.other);
    CHECK(Decide(kValve, sonyWithWooting).sony);
    CHECK(!Decide(kWooting, sonyWithWooting).sony);

    const uint16_t customKb[] = { kWooting, 0x1532 };
    const HidSummary sonyWithCustomKb = Hid({
        { kSony, kDualShock4V1, false },
        { 0x1532, 0x0266, true },
        { kMicrosoft, kViGEm360, true }
    }, customKb, 2);
    CHECK(sonyWithCustomKb.sony && !sonyWithCustomKb.other);
    CHECK(Decide(kMicrosoft, sonyWithCustomKb, customKb, 2).sony);
    CHECK(!Decide(0x1532, sonyWithCustomKb, customKb, 2).sony);
}

void TestPlugAndUnplugEveryOrder() {
    // Four devices plugged in all 4! = 24 orders and unplugged in all 4! = 24 orders (576 full sequences):
    // 0: Sony DualSense (054C:0CE6)
    // 1: ViGEm / wired 360 (045E:028E, IG_)
    // 2: Physical Xbox Wireless (045E:0B12, IG_)
    // 3: Wooting analog keyboard (31E3:1312, IG_)
    const HidPad catalog[4] = {
        { kSony, kDualSense, false },
        { kMicrosoft, kViGEm360, true },
        { kMicrosoft, 0x0B12, true },
        { kWooting, 0x1312, true }
    };

    int plugOrder[4] = { 0, 1, 2, 3 };
    do {
        int unplugOrder[4] = { 0, 1, 2, 3 };
        do {
            State st{};
            bool present[4]{};
            int logs = 0;
            bool everBoth = false;

            auto step = [&](int idx, bool on) {
                present[idx] = on;
                std::vector<HidPad> active;
                for (int k = 0; k < 4; ++k) {
                    if (present[k]) active.push_back(catalog[k]);
                }
                if (st.UpdateHid(Classify(active.data(), active.size()))) ++logs;

                const bool expectSony = present[0] && !present[2];
                const bool bothNow = present[0] && present[2];
                if (bothNow) everBoth = true;

                // Check virtual/unknown slots (045E, 28DE, 0), direct 054C slot, real third-party slot, and keyboard slot.
                for (uint16_t slotVid : { kMicrosoft, kValve, uint16_t(0) }) {
                    CHECK(st.IsSonySlot(slotVid) == expectSony);
                }
                CHECK(st.IsSonySlot(kSony));
                CHECK(!st.IsSonySlot(0x046D));
                CHECK(!st.IsSonySlot(kWooting, true));
                CHECK(logs == (everBoth ? 1 : 0));
            };

            for (int i = 0; i < 4; ++i) step(plugOrder[i], true);
            CHECK(everBoth && logs == 1);
            for (int i = 0; i < 4; ++i) step(unplugOrder[i], false);
            CHECK(!st.IsSonySlot(kMicrosoft) && !st.IsSonySlot(kValve) && !st.IsSonySlot(0));

            // Re-plugging Sony alone after a previous conflict works immediately without extra warnings.
            step(0, true);
            step(1, true);
            CHECK(st.IsSonySlot(kMicrosoft) && st.IsSonySlot(kValve) && st.IsSonySlot(0));
            // Re-plugging the physical Xbox pad falls back to Xbox again and still keeps log count at 1.
            step(2, true);
            CHECK(!st.IsSonySlot(kMicrosoft) && logs == 1);
        } while (std::next_permutation(unplugOrder, unplugOrder + 4));
    } while (std::next_permutation(plugOrder, plugOrder + 4));
}

void TestWindowsScanSmoke() {
    // Exercises GetRawInputDeviceList + GetRawInputDeviceInfoA without opening any device.
    const HidSummary live = ScanHid();
    CHECK(!live.Ambiguous() || (live.sony && live.other));
}

void TestInputPromptsModes() {
    static bool shownSony = false;
    static State sim{};
    static uint16_t slotVids[4]{};

    showSony = [](bool on) { shownSony = on; };
    padVendor = [](int s) -> WORD { return unsigned(s) < 4 ? slotVids[s] : 0; };
    padSony = [](int s) -> bool { return unsigned(s) < 4 && sim.IsSonySlot(slotVids[s]); };

    // Virtual Steam/ViGEm slot (045E) backed by a DualSense (054C:0CE6) + ViGEm (045E:028E).
    slotVids[0] = kMicrosoft;
    sim = {};
    sim.UpdateHid(Hid({ { kSony, kDualSense, false }, { kMicrosoft, kViGEm360, true } }));
    ub::Shared().active = 0;
    ub::Shared().padLast = 1;

    SetPrompts("follow");      CHECK(PadPrompts() && shownSony);
    SetPrompts("controller");  CHECK(PadPrompts() && !shownSony);
    SetPrompts("playstation"); CHECK(PadPrompts() && shownSony);
    SetPrompts("keyboard");    CHECK(!PadPrompts() && !shownSony);
    SetPrompts("stock");       CHECK(g_prompts == Stock && !shownSony);

    // Back to follow: switches to keyboard when padLast == 0, and back to Xbox when physical Xbox pad connects.
    SetPrompts("follow");      CHECK(PadPrompts() && shownSony);
    ub::Shared().padLast = 0;
    RefreshPictures();         CHECK(!PadPrompts() && !shownSony);
    ub::Shared().padLast = 1;
    RefreshPictures();         CHECK(PadPrompts() && shownSony);

    sim.UpdateHid(Hid({ { kSony, kDualSense, false }, { kMicrosoft, kViGEm360, true }, { kMicrosoft, 0x0B12, true } }));
    RefreshPictures();         CHECK(PadPrompts() && !shownSony);
    SetPrompts("playstation"); CHECK(PadPrompts() && shownSony);
}

} // namespace

int main() {
    TestIgAndUsageHelpers();
    TestSonyModelsAndUnknownSonyPid();
    TestDecisionTableAllVendors();
    TestPlugAndUnplugEveryOrder();
    TestWindowsScanSmoke();
    TestInputPromptsModes();
    if (g_fails) std::printf("sony_test failures: %d\n", g_fails);
    return g_fails != 0;
}
