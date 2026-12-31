#include "../src/input/gamesir.h"
#include <cmath>
#include <cstdio>

using namespace ub::gamesir;
namespace pad = ub::pad;
static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static void Telemetry() {
    uint8_t p[61]{0xe0};
    Reading r;
    auto read = [&] { return Decode(0, 0x10, p, 60, r); };
    // Post-remap buttons, Home, M, physical triggers and reserved bits must stay out.
    p[5] = p[6] = p[51] = p[52] = p[55] = p[56] = 0xff;
    for (unsigned mask = 0; mask < 32; ++mask) {
        p[53] = uint8_t(0xe5 | (mask & pad::L4 ? 8 : 0) | (mask & pad::R4 ? 16 : 0) | (mask & pad::Share ? 2 : 0));
        p[54] = uint8_t(0xfc | (mask & pad::L5 ? 1 : 0) | (mask & pad::R5 ? 2 : 0));
        CHECK(read() && r.buttons == mask);
    }
    auto put = [&](int at, int v) { p[at] = uint8_t(v); p[at+1] = uint8_t(uint16_t(v) >> 8); };
    put(13, -1000); put(15, 1000); put(17, 0);
    put(19, 4096); put(21, -8192); put(23, -32768);
    CHECK(read());
    CHECK(std::abs(r.dps[0] + 70) < .001 && std::abs(r.dps[1] - 69.3017) < .001 && std::abs(r.dps[2] + 9.8631) < .001);
    CHECK(r.g[0] == .5f && r.g[1] == -1 && r.g[2] == -4);
    put(13, 1000); put(15, 0); put(17, -1000);
    put(19, -1); put(21, 8192); put(23, 32767);
    CHECK(read());
    CHECK(std::abs(r.dps[0] - 70) < .001 && std::abs(r.dps[1] + 9.8631) < .001 && std::abs(r.dps[2] + 69.3017) < .001);
    CHECK(r.g[0] == -1/8192.f && r.g[1] == 1 && r.g[2] == 32767/8192.f);
    MotionSink motion;
    for (int i = 0; i < 100; ++i) motion.Sample(r.dps, r.g, .01);
    CHECK(motion.look.reports == 100);
    CHECK(std::abs(pad::Delta(motion.look.pitch, 0) - 70) < .001);
    CHECK(std::abs(pad::Delta(motion.look.yaw, 0) - 9.8631) < .001);
    // Upright, about +Y: a drift the DualSense would keep is learned here while the pad lies still.
    const float rest[3]{.4f, 1.2f, -.3f}, down[3]{0, 1, 0};
    motion = {};
    for (int i = 0; i < 600; ++i) motion.Sample(rest, down, i ? .016 : 0);
    const auto still = motion.look;
    for (int i = 0; i < 600; ++i) motion.Sample(rest, down, .016);
    CHECK(std::abs(pad::Delta(motion.look.yaw, still.yaw)) < .01 && std::abs(pad::Delta(motion.look.pitch, still.pitch)) < .01);
    for (size_t n = 0; n <= 61; ++n) CHECK(Decode(0, 0x10, p, n, r) == (n == 60));
    CHECK(!Decode(0, 0x10, nullptr, 60, r));
    CHECK(!Decode(1, 0x10, p, 60, r));
    CHECK(!Decode(0, 0x12, p, 60, r));
    for (unsigned marker = 0; marker < 256; ++marker) {
        p[0] = uint8_t(marker);
        CHECK(read() == (marker == 0xe0));
    }
}

static void Timing() {
    CHECK(SampleDt(0, .016) == 0);
    CHECK(SampleDt(1, 1) == 0 && SampleDt(1, .999) == 0);
    CHECK(std::abs(SampleDt(1, 1.016) - .016) < 1e-9);
    CHECK(std::abs(SampleDt(1, 1.040) - .040) < 1e-9);
    CHECK(SampleDt(1, 1.040001) == 0);
    CHECK(Fresh(1, 1) && Fresh(1, 1.150));
    CHECK(!Fresh(1, 1.150001) && !Fresh(1, .999));
    const uint64_t start = 0xfffffff0ULL;
    const auto deadline = start + returnMs;
    CHECK(RemainingMs(deadline, start) == 15000);
    CHECK(RemainingMs(deadline, start + heartbeatMs) == 14750);
    CHECK(RemainingMs(deadline, deadline - 1) == 1);
    CHECK(RemainingMs(deadline, deadline) == 0 && RemainingMs(deadline, deadline + 1) == 0);
}

static void Switching() {
    constexpr char pairs[] = "ga\0\0me\0\0si\0\0ra\0\0pp";
    static_assert(sizeof(sequence) == sizeof(pairs) - 1);
    size_t offset = 0;
    for (auto pair : sequence) {
        CHECK(pair.LeftMotor() == (pairs[offset++] << 8));
        CHECK(pair.RightMotor() == (pairs[offset++] << 8));
    }
    static_assert(spacingMs == 20 && returnMs == 15000 && heartbeatMs == 250);
    constexpr uint16_t ids[] = {0x100a,0x106b,0x1003,0x1004,0x109b,0x109c,0x10ba,0x10bb,
                                0x10a7,0x10a8,0x10a9,0x105d,0x105e,0x106a,0x1022};
    for (auto id : ids) {
        CHECK(Known(0x3537, id) && !Known(0x045e, id));
        CHECK(Gip(0x3537, id) == (id == 0x1003 || id == 0x1004 || id == 0x106b));
        CHECK(!Gip(0x045e, id));
        for (unsigned flags = 0; flags < 64; ++flags) {
            SwitchState state{uint16_t(flags & 32 ? 0x045e : 0x3537), id, bool(flags & 1), bool(flags & 2),
                              bool(flags & 4), bool(flags & 8), bool(flags & 16)};
            CHECK(MaySwitch(state) == (id == 0x100a && flags == 15));
        }
    }
    CHECK(!Known(0x3537, 0x1010) && !Known(0x3537, 0x100b));
    CHECK(!MaySwitch({0x3537, 0x100b, true, true, true, true}));
}

int main() {
    Telemetry();
    Timing();
    Switching();
    return failures ? 1 : 0;
}
