#include "../src/sound/radio.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#define CHECK(cond)                                                                 \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            std::exit(1);                                                           \
        }                                                                           \
    } while (0)

namespace {

std::vector<short> MakeRamp(size_t count, int offset = 0) {
    std::vector<short> out(count);
    for (size_t i = 0; i < count; ++i) {
        out[i] = static_cast<short>((static_cast<int>(i) + offset) % 30000 - 15000);
    }
    return out;
}

void TestStepRates() {
    const unsigned rate = 44100;
    const std::vector<short> src = MakeRamp(rate);
    const int stepHzList[] = {30, 62, 144, 500, 1000, 2000};

    for (int hz : stepHzList) {
        sound::RadioVoice v;
        v.Begin(7, 1, rate, false, 0.0);
        v.Append(src.data(), src.size());

        std::vector<short> got;
        got.reserve(src.size());
        double now = 0.0;
        const double dt = 1.0 / static_cast<double>(hz);
        bool alive = true;
        int guard = 0;
        while (alive && guard < hz * 3) {
            now += dt;
            ++guard;
            alive = v.Step(now, true, 0.75f, [&](const short* pcm, unsigned frames, unsigned ch, unsigned r, float gain) {
                CHECK(ch == 1);
                CHECK(r == rate);
                CHECK(frames > 0 && frames <= 1024);
                CHECK(std::fabs(gain - 0.75f) < 1e-6f);
                got.insert(got.end(), pcm, pcm + frames);
                return true;
            });
        }
        CHECK(!alive);
        CHECK(got.size() == src.size());
        CHECK(got == src);
    }
}

void TestPause() {
    const unsigned rate = 44100;
    const std::vector<short> src = MakeRamp(rate);

    sound::RadioVoice v;
    v.Begin(11, 1, rate, false, 10.0);
    v.Append(src.data(), src.size());

    std::vector<short> got;
    double now = 10.0;
    for (int i = 0; i < 20; ++i) {
        now += 1.0 / 60.0;
        CHECK(v.Step(now, true, 1.0f, [&](const short* pcm, unsigned frames, unsigned, unsigned, float) {
            got.insert(got.end(), pcm, pcm + frames);
            return true;
        }));
    }
    const size_t beforePause = got.size();
    CHECK(beforePause > 0 && beforePause < src.size());

    for (int i = 0; i < 120; ++i) {
        now += 2.0 / 120.0;
        size_t sentDuringPause = 0;
        CHECK(v.Step(now, false, 1.0f, [&](const short*, unsigned frames, unsigned, unsigned, float) {
            sentDuringPause += frames;
            return true;
        }));
        CHECK(sentDuringPause == 0);
    }
    CHECK(got.size() == beforePause);

    bool alive = true;
    int guard = 0;
    while (alive && guard < 200) {
        now += 1.0 / 60.0;
        ++guard;
        alive = v.Step(now, true, 1.0f, [&](const short* pcm, unsigned frames, unsigned, unsigned, float) {
            got.insert(got.end(), pcm, pcm + frames);
            return true;
        });
    }
    CHECK(!alive);
    CHECK(got == src);
}

void TestStreamingMemoryAndOrder() {
    const unsigned rate = 44100;
    const size_t blockFrames = 12288;
    const size_t totalBlocks = 12;
    const std::vector<short> full = MakeRamp(blockFrames * totalBlocks);

    sound::RadioVoice v;
    v.Begin(3, 1, rate, true, 0.0);

    size_t nextBlock = 0;
    v.Append(full.data() + nextBlock * blockFrames, blockFrames);
    ++nextBlock;
    v.Append(full.data() + nextBlock * blockFrames, blockFrames);
    ++nextBlock;

    std::vector<short> got;
    got.reserve(full.size());
    double now = 0.0;
    const double dt = 1.0 / 200.0;
    double nextAppendTime = static_cast<double>(blockFrames) / static_cast<double>(rate);

    while (got.size() < full.size()) {
        now += dt;
        if (nextBlock < totalBlocks && now >= nextAppendTime) {
            v.Append(full.data() + nextBlock * blockFrames, blockFrames);
            CHECK(v.pcm.size() < 3 * blockFrames);
            ++nextBlock;
            nextAppendTime += static_cast<double>(blockFrames) / static_cast<double>(rate);
        }
        CHECK(v.pcm.size() < 3 * blockFrames);
        const bool alive = v.Step(now, true, 0.5f, [&](const short* pcm, unsigned frames, unsigned, unsigned, float) {
            got.insert(got.end(), pcm, pcm + frames);
            return true;
        });
        CHECK(alive);
        CHECK(now < 20.0);
        CHECK(got.size() <= size_t((now + .061) * rate));
    }

    CHECK(got == full);
    v.End();
    CHECK(v.source == 0);
    CHECK(v.pcm.capacity() == 0);
}

void TestLateConnection() {
    const unsigned rate = 8000;
    const auto src = MakeRamp(rate);
    sound::RadioVoice v;
    v.Begin(5, 1, rate, false, 0.0);
    v.Append(src.data(), src.size());

    // The worker opens after the first poll. Keep upcoming speech while
    // skipping 0.5 seconds of real time at half pitch.
    for (int i = 0; i <= 4; ++i) {
        CHECK(v.Step(i * .125, true, 1.f, [](const short*, unsigned, unsigned, unsigned r, float) {
            CHECK(r == 4000);
            return false;
        }, .5f));
    }
    CHECK(v.fed == 2000);
    std::vector<short> accepted;
    for (int i = 4; i <= 16; ++i) {
        v.Step(i * .125, true, 1.f, [&](const short* pcm, unsigned frames, unsigned, unsigned r, float) {
            CHECK(r == 4000);
            accepted.insert(accepted.end(), pcm, pcm + frames);
            return true;
        }, .5f);
    }
    CHECK(accepted == std::vector<short>(src.begin() + 2000, src.end()));
}

void TestAheadLimitAndGuards() {
    const unsigned rate = 48000;
    const std::vector<short> src = MakeRamp(rate * 2);

    sound::RadioVoice v;
    v.Begin(9, 1, rate, false, 0.0);
    v.Append(src.data(), src.size());

    const size_t maxLead = static_cast<size_t>(0.06 * rate) + 1024;
    size_t totalSent = 0;
    double now = 0.0;
    for (int i = 0; i < 300; ++i) {
        now += 0.005;
        v.Step(now, true, 1.0f, [&](const short*, unsigned frames, unsigned, unsigned, float) {
            totalSent += frames;
            return true;
        });
        const size_t playedNow = static_cast<size_t>(now * rate);
        CHECK(totalSent <= playedNow + maxLead);
    }

    // Invalid parameters and negative time must be harmless.
    sound::RadioVoice bad;
    bad.Begin(1, 1, 0, false, 0.0);
    CHECK(!bad.Step(1.0, true, 1.0f, [](const short*, unsigned, unsigned, unsigned, float) { return true; }));

    bad.Begin(1, 3, 44100, false, -5.0);
    CHECK(!bad.Step(1.0, true, 1.0f, [](const short*, unsigned, unsigned, unsigned, float) { return true; }));

    bad.Begin(1, 2, 1000, false, -2.0);
    std::vector<short> stereo(2000 * 65, 1);
    bad.Append(stereo.data(), 1000 * 65);
    CHECK(bad.pcm.size() == 1000 * 60 * 2);
    CHECK(bad.Step(-1.0, true, 1.0f, [](const short*, unsigned, unsigned, unsigned, float) { return true; }));
}

} // namespace

int main() {
    TestStepRates();
    TestPause();
    TestStreamingMemoryAndOrder();
    TestLateConnection();
    TestAheadLimitAndGuards();
    std::printf("radio_test: all checks passed\n");
    return 0;
}
