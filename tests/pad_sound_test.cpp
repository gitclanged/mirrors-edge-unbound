// link: build\obj\opus.lib user32.lib ole32.lib runtimeobject.lib cfgmgr32.lib
// Wireless DualSense sound without a controller: report bytes, the shared writer, the clock and the game's output worker.
#define NOMINMAX
#include <windows.h>
#include <atomic>
#include <thread>
#include <vector>
#include "../src/sound/sound.cpp"
extern std::atomic<HWND> g_window;
#define GetForegroundWindow() g_window.load()
#include "../src/input/controller.cpp"
#undef GetForegroundWindow
#include "../src/input/pad_opus.cpp"
#include <cstdarg>
extern "C" {
#include "../third_party/opus/entdec.h"
}
#include <tlhelp32.h>
#include <cstdio>
#include <mutex>

HMODULE ub::Self() { return nullptr; }
bool ub::IsA(const void* object, const void* cls) { return object && ub::At<void*>(object, 0x34) == cls; }
void ub::Log(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    std::vprintf(fmt, args);
    va_end(args);
    std::puts("");
}
void ub::ScriptCall::original() {}
bool ub::HookScript(const char*, void (*)(ScriptCall&)) { return true; }
ub::Module* ub::steps::Find(const char*) { return nullptr; }

std::atomic<HWND> g_window;
static int g_fails = 0;
#define CHECK(x) do { if (!(x)) { ++g_fails; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

namespace fake {
struct Report { double at; std::vector<uint8_t> bytes; bool Sound() const { return bytes[0] != kBtReportId; } };
std::mutex lock;
std::vector<Report> reports;
std::atomic<bool> hold, holding, gone, refuse, busyRoute;
std::atomic<int> logs;
bool bluetooth = true;

DWORD Read(HANDLE closing, uint8_t* p, DWORD& size) {
    if (WaitForSingleObject(closing, 2) != WAIT_TIMEOUT) return ERROR_OPERATION_ABORTED;
    if (gone) return ERROR_DEVICE_NOT_CONNECTED;
    size = bluetooth ? kBtInputBytes : kUsbInputBytes;
    std::memset(p, 0, size);
    p[0] = bluetooth ? kBtReportId : kUsbInputReportId;
    if (bluetooth) WriteLe32(p + 74, Crc32WithSeed(kCrcSeedInput, p, 74));
    return ERROR_SUCCESS;
}
DWORD Write(const uint8_t* p, DWORD size) {
    while (hold) { holding = true; Sleep(1); }
    holding = false;
    if (gone) return ERROR_DEVICE_NOT_CONNECTED;
    if (p[0] == kBtReportId && busyRoute.exchange(false)) return ERROR_BUSY;
    if (refuse && p[0] == 0x39) return ERROR_INVALID_PARAMETER;
    std::lock_guard guard(lock);
    reports.push_back({ io::SteadyNowSec(), { p, p + size } });
    return ERROR_SUCCESS;
}
std::vector<Report> Take() {
    std::lock_guard guard(lock);
    return std::exchange(reports, {});
}
size_t Count() {
    std::lock_guard guard(lock);
    return reports.size();
}
const io::TestDevice device{ true, [] { return !gone; }, Read, Write };
const io::TestDevice cable{ false, [] { return true; }, Read, Write };
io::ControllerOptions Options(const io::TestDevice& d = device) {
    io::ControllerOptions o{};
    o.test = &d;
    o.log = [](const char*) { ++logs; };
    return o;
}
template<class P> bool Until(P ready, int ms = 5000) {
    for (const DWORD start = GetTickCount(); !ready(); Sleep(1))
        if (GetTickCount() - start > DWORD(ms)) return false;
    return true;
}
bool Ready(io::ControllerIo& c) {
    return Until([&] { InputReport in{}; return c.LatestInput(in); });
}
}

static int Threads() {
    HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 t{ sizeof t };
    int n = 0;
    for (BOOL ok = Thread32First(all, &t); ok; ok = Thread32Next(all, &t)) n += t.th32OwnerProcessID == GetCurrentProcessId();
    CloseHandle(all);
    return n;
}

static void ReportBytes() {
    BtSound s;
    for (int i = 0; i < 128; ++i) s.haptics[i] = int8_t(i * 3 + 1);
    for (int i = 0; i < 400; ++i) s.opus[i] = uint8_t(i * 7 + 5);
    // The checksums come from zlib over reports put together by hand from the published layouts.
    struct { const BtSoundLayout& layout; bool headphones; size_t haptics, opus; uint32_t crc; std::vector<uint8_t> head; } all[] = {
        { kBtSound39, false, 12, 142, 0xE49570A4, { 0x39, 0xB0, 0x91, 6, 0x7E, 48, 48, 48, 48, 0xFE, 0xD2, 64 } },
        { kBtSound39, true, 12, 142, 0x2381CA57, { 0x39, 0xB0, 0x91, 6, 0x7E, 48, 48, 48, 48, 0xFE, 0xD2, 64 } },
        { kBtSound36State, false, 78, 144, 0x343A0902, { 0x36, 0xB0, 0x91, 7, 0xFE, 0, 0, 0, 0, 0xFF, 0xFE, 0x90, 63 } },
        { kBtSound36, false, 13, 79, 0x6FE45862, { 0x36, 0xB0, 0x91, 7, 0xFE, 48, 48, 48, 48, 48, 0xFE, 0x92, 64 } },
        { kBtHaptics32, false, 13, 0, 0x0D81BDD2, { 0x32, 0xB0, 0x91, 7, 0xFE, 0, 0, 0, 0, 0xFF, 0xFE, 0x92, 64 } },
    };
    for (const auto& t : all) {
        s.layout = &t.layout;
        s.headphones = t.headphones;
        uint8_t out[600];
        std::memset(out, 0xCC, sizeof out);
        const size_t bytes = t.layout.bytes, slots = t.layout.slots;
        CHECK(!BuildBtSound(s, 0x1B, 0xFE, out, bytes - 1));
        CHECK(BuildBtSound(s, 0x1B, 0xFE, out, sizeof out) == bytes);
        CHECK(!std::memcmp(out, t.head.data(), t.head.size()));
        CHECK(!std::memcmp(out + t.haptics, s.haptics, 64 * slots));
        if (t.opus) {
            CHECK(out[t.opus - 2] == ((t.headphones ? 0x16 : 0x13) | (slots == 2 ? 0xC0 : 0x80)) && out[t.opus - 1] == 200);
            CHECK(!std::memcmp(out + t.opus, s.opus, 200 * slots));
        }
        CHECK(ReadLe32(out + bytes - 4) == t.crc);
        CHECK(out[bytes] == 0xCC);
        CHECK(BuildBtSound(s, 0x1B, 0xFE, out, sizeof out, 547) == 547 && ReadLe32(out + bytes - 4) == t.crc);
    }
}

// A 440 Hz tone made at 45 kHz has to come back from the decoder at 440 Hz, at its level, in both channels.
static void Codec() {
    CHECK(std::fabs(double(kBtSoundFrames) / kBtSoundRate - kBtSlotSec) < 1e-9);
    PadOpus codec;
    float mono[480], back[960];
    uint8_t packet[200];
    CHECK(!codec.Encode(mono, packet));
    CHECK(codec.Open());
    std::vector<uint64_t> memory(celt_decoder_get_size(2) / 8 + 1);
    auto decoder = reinterpret_cast<CELTDecoder*>(memory.data());
    CHECK(celt_decoder_init(decoder, 48000, 2) == 0 && celt_decoder_ctl(decoder, CELT_SET_SIGNALLING(0)) == 0);
    double s = 0, c = 0;
    int n = 0;
    for (int f = 0; f < 60; ++f) {
        for (int i = 0; i < 480; ++i) mono[i] = .5f * float(std::sin(6.283185307 * 440 * (f * 480 + i) / kBtSoundRate));
        std::memset(packet, 0, sizeof packet);
        CHECK(codec.Encode(mono, packet) && packet[0] == 0xF4);
        ec_dec range;
        ec_dec_init(&range, packet + 1, 199);
        CHECK(celt_decode_with_ec(decoder, packet + 1, 199, back, 480, &range, 0) == 480);
        for (int i = 0; f >= 10 && i < 480; ++i, ++n) {
            CHECK(std::fabs(back[2 * i] - back[2 * i + 1]) < .01f);
            s += back[2 * i] * std::sin(6.283185307 * 440 * n / kBtSoundRate);
            c += back[2 * i] * std::cos(6.283185307 * 440 * n / kBtSoundRate);
        }
    }
    CHECK(std::fabs(2 * std::hypot(s, c) / n - .5) < .02);
}

// One writer, one sequence, for sound and state together. A blocked write drops old sound, never the state.
static void Writer() {
    io::ControllerIo c;
    CHECK(c.Start(fake::Options()) && fake::Ready(c));
    OutputState state{};
    BtSound sound;
    size_t want = 0;
    for (int i = 0; i < 150; ++i) {
        sound.haptics[0] = int8_t(i);
        CHECK(c.QueueSound(sound));
        ++want;
        if (i % 10 == 0) {
            state.motorLeft = uint8_t(i + 1);
            c.SetState(state);
            ++want;
            Sleep(5);
        }
        CHECK(fake::Until([&] { return fake::Count() == want; }));
    }
    int seq = 0, counter = 0;
    for (const auto& r : fake::Take()) {
        CHECK(r.bytes[1] == (seq++ & 15) << 4);
        if (r.Sound()) CHECK(r.bytes[9] == uint8_t(counter += 2)); // wraps after 127 reports
    }
    CHECK(seq == int(want) && counter == 300);
    c.TakeSoundStats();

    fake::hold = true;
    c.QueueSound(sound);
    CHECK(fake::Until([] { return fake::holding.load(); }));
    for (int i = 1; i <= 7; ++i) { sound.haptics[0] = int8_t(i); c.QueueSound(sound); }
    state.motorLeft = 222;
    c.SetState(state);
    fake::hold = false;
    CHECK(fake::Until([] { return fake::Count() == 5; }));
    const auto after = fake::Take();
    CHECK(after.size() == 5 && after[0].Sound() && !after[1].Sound() && after[1].bytes[3 + kOffMotorLeft] == 222);
    for (int i = 2; i < 5; ++i) CHECK(after[i].Sound() && after[i].bytes[12] == i + 3);
    const auto stats = c.TakeSoundStats();
    CHECK(stats.sent == 4 && stats.dropped == 4 && !stats.failed && stats.bytes == 4 * 547 && stats.slowest > 0);

    // A route rejected once is retried before the marked sound.
    ApplySpeaker(state, true, false);
    c.SetState(state);
    CHECK(fake::Until([] { return fake::Count() == 1; }));
    fake::Take();
    fake::busyRoute = true;
    c.MarkRadio(42);
    CHECK(c.QueueSound(sound));
    CHECK(fake::Until([] { return fake::Count() == 2; }));
    const auto retried = fake::Take();
    CHECK(!fake::busyRoute && retried.size() == 2 && !retried[0].Sound() && retried[1].Sound());

    // Refused five times: quiet for a while, one line in the log, the state still gets through.
    fake::refuse = true;
    fake::logs = 0;
    for (int i = 0; i < 5; ++i) { CHECK(c.QueueSound(sound)); CHECK(fake::Until([&] { return c.TakeSoundStats().failed; })); }
    CHECK(fake::Until([&] { return !c.QueueSound(sound); }));
    state.motorLeft = 33;
    c.SetState(state);
    CHECK(fake::Until([] { return fake::Count() == 1; }) && c.IsConnected() && fake::logs == 1);
    // Refused again after the first pause: the second one is longer.
    CHECK(!c.TakesSound() && fake::Until([&] { return c.TakesSound(); }));
    for (int i = 0; i < 5; ++i) { CHECK(c.QueueSound(sound)); CHECK(fake::Until([&] { return c.TakeSoundStats().failed; })); }
    Sleep(3300);
    CHECK(!c.TakesSound() && fake::logs == 1);
    fake::refuse = false;
    c.Close();
    fake::Take();
}

static std::atomic<int> g_slots, g_filled;
static bool FillTest(float* mono, int8_t* haptics, double) {
    ++g_filled;
    if (g_slots-- <= 0) return false;
    for (int i = 0; i < 480; ++i) mono[i] = .3f;
    haptics[0] = 1;
    return true;
}

static void Clock() {
    io::ControllerIo c;
    CHECK(c.Start(fake::Options()) && fake::Ready(c));
    PadSound sound;
    const int before = Threads();
    CHECK(!sound.Playing());
    g_slots = 48;
    CHECK(sound.Play(c, FillTest) && sound.Playing() && Threads() == before + 1);
    CHECK(sound.Play(c, FillTest) && Threads() == before + 1);
    CHECK(fake::Until([&] { return !sound.Playing(); }));
    CHECK(Threads() == before);
    const size_t tail = size_t(.3 / (2 * kBtSlotSec));
    size_t dropped = 0; // only when this computer stalls
    CHECK(fake::Until([&] { return fake::Count() + (dropped += c.TakeSoundStats().dropped) == 24 + tail; }));
    const auto r = fake::Take();
    CHECK(r.front().bytes[12] == 1 && r.back().bytes[12] == 0);
    // On average 21.333 ms per report, ahead by no more than the queue can catch up.
    for (size_t i = 0; i < r.size(); ++i) CHECK(r[i].at - r[0].at > (double(i) - 2) * 2 * kBtSlotSec);
    CHECK(r.back().at - r[0].at < double(24 + tail) * 2 * kBtSlotSec + .5);

    // Unplugged during a write: the thread ends by itself.
    g_slots = 1 << 20;
    CHECK(sound.Play(c, FillTest) && fake::Until([] { return fake::Count() > 2; }));
    fake::hold = true;
    CHECK(fake::Until([] { return fake::holding.load(); }));
    fake::gone = true;
    fake::hold = false;
    CHECK(fake::Until([&] { return !c.IsConnected() && !sound.Playing(); }));
    CHECK(!c.QueueSound({}));
    sound.Stop();
    fake::gone = false;
    c.Close();
    fake::Take();
}

// The worker from controller.cpp with a stand-in pad and a published player.
static io::Latest<Pulse> g_step;

static bool Felt(const fake::Report& r) {
    if (r.Sound())
        for (int i = 0; i < 128; ++i)
            if (std::abs(int8_t(r.bytes[12 + i])) > 2) return true;
    return false;
}

// After silence the worker can wake when a 20 ms step is already over. The step still has to be felt.
// Many tries, because a stalled computer may add the other 28 ms. Without the longer limit none can work.
static bool FirstStep(int quiet) {
    for (int n = 0; n < 20; ++n) {
        if (!fake::Until([&] { return Threads() == quiet; })) return false;
        fake::Take();
        g_step.Store({ Event::Foot, io::SteadyNowSec() - .022, .5f, .25f, HapticKind::LedgeTick });
        const bool felt = fake::Until([] {
            for (const auto& r : fake::Take())
                if (Felt(r)) return true;
            return false;
        }, 300);
        g_step.Store({});
        if (felt) return true;
    }
    return false;
}

// Every footstep arrives whole, from the first sample of a report on, wherever it falls between two reports.
static void Steps() {
    const Pulse still{};
    double worst = 0, sum = 0;
    int found = 0, repeats = 0;
    constexpr int count = 40;
    // The end of an earlier wave can still be on its way.
    for (double last = io::SteadyNowSec(); io::SteadyNowSec() - last < .08; Sleep(2))
        for (const auto& r : fake::Take())
            if (Felt(r)) last = io::SteadyNowSec();
    pad->TakeSoundStats();
    for (int n = 0; n < count; ++n) {
        fake::Take();
        const Pulse step{ Event::Foot, io::SteadyNowSec(), .5f, .25f, HapticKind::LedgeTick };
        g_step.Store(step);
        Sleep(75 + n * 7 % 23);
        std::vector<int8_t> left, right;
        std::vector<double> at;
        size_t first = 0;
        // A slow computer sends the rest later. How late a step may start is checked below.
        bool whole = fake::Until([&] {
            for (const auto& r : fake::Take()) {
                if (!r.Sound()) continue;
                at.push_back(r.at);
                for (int i = 0; i < 64; ++i) left.push_back(int8_t(r.bytes[12 + 2 * i])), right.push_back(int8_t(r.bytes[13 + 2 * i]));
            }
            while (first < left.size() && std::abs(left[first]) < 2) ++first;
            return first / 32 * 32 + 60 <= left.size();
        }, 1000);
        first = first / 32 * 32;
        for (int i = 0; whole && i < 60; ++i) {
            const auto v = SampleHaptic(HapticKind::LedgeTick, double(i) / kBtHapticsRate, 1);
            whole = std::abs(left[first + i] - .5 * 127 * v.left) < 1.6 && std::abs(right[first + i] - .25 * 127 * v.right) < 1.6;
        }
        const double late = first / 64 < at.size() ? at[first / 64] - step.at : 1;
        // Reports follow every 21 ms. After a stall of 50 ms the program sends only the rest of a step (ReportWaves),
        // and a full queue gives up its oldest report. Then this step again, a few times at most.
        double gap = 0, before = step.at;
        for (const double t : at) gap = std::max(gap, t - before), before = t;
        if ((gap >= .05 || pad->TakeSoundStats().dropped) && repeats < 5) {
            ++repeats, --n;
            continue;
        }
        CHECK(whole);
        if (!whole) {
            std::printf("step %d: %.1f ms late, %zu samples from %zu, longest gap %.1f ms\n", n, 1e3 * late, left.size(), first, 1e3 * gap);
            continue;
        }
        worst = std::max(worst, late);
        sum += late;
        ++found;
    }
    g_step.Store(still);
    std::printf("footstep to report: %.1f ms on average, %.1f ms at most, %d repeated\n", 1e3 * sum / std::max(found, 1), 1e3 * worst, repeats);
    CHECK(found == count && worst < .05);
}

static void Game() {
    ub::Shared().active = kDirectSlot;
    ub::Shared().padLast = 1;
    std::atomic<bool> playing{ true };
    auto run = [&](const io::TestDevice& device, bool on, const auto& body) {
        fake::bluetooth = device.bluetooth;
        wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        pad = new io::ControllerIo;
        speakerMode = on ? SpeakerBoth : SpeakerOff;
        CHECK(pad->Start(fake::Options(device)) && fake::Ready(*pad));
        HANDLE worker = CreateThread(nullptr, 0, Output, nullptr, 0, nullptr);
        std::atomic<bool> end{};
        std::thread publisher([&] {
            for (; !end; Sleep(2)) {
                Frame f{};
                f.updated = playing ? io::SteadyNowSec() : 0;
                f.session = pad->Session();
                f.slot = playing ? kDirectSlot : -1;
                f.feel = Full;
                f.health = 100;
                f.voices[Frame::Step] = g_step.Load();
                published.Store(f);
                SetEvent(wake);
            }
        });
        CHECK(fake::Until([] { return fake::Count() > 0; }));
        body();
        end = true;
        publisher.join();
        SetEvent(stop);
        CHECK(WaitForSingleObject(worker, 5000) == WAIT_OBJECT_0);
        CloseHandle(worker);
        delete pad;
        pad = nullptr;
        fake::Take();
    };
    std::vector<short> voice(4000);
    for (int i = 0; i < 4000; ++i) voice[i] = short(20000 * std::sin(i * .3));
    const std::vector<short> twoSeconds(16000, 9000); // to be cut short: half that time is enough on a slow computer too
    auto sounds = [] {
        int n = 0;
        for (const auto& r : fake::Take()) n += r.Sound();
        return n;
    };

    run(fake::device, true, [&] {
        soundRadio = [] { return true; };
        CHECK(HasSpeaker());
        CHECK(fake::Until([] { return accepting.load(); }));
        const auto first = fake::Take().front().bytes;
        CHECK(first[0] == kBtReportId && first[3 + kOffSpeakerVolume] == 0x64 && first[3 + kOffAudioFlags] == 0x30);
        CHECK(!(first[3 + kOffFlags0] & (kFlag0CompatRumble | kFlag0HapticsSelect)));
        // The sound module may silence the main copy only for 2, and only while the pad answers.
        CHECK(fake::Until([] { return RadioRoute() == SpeakerBoth; }));
        speakerMode = SpeakerOnly;
        CHECK(RadioRoute() == SpeakerOnly);
        speakerMode = SpeakerBoth;
        const int quiet = Threads();
        CHECK(RadioBlock(voice.data(), 4000, 1, 8000, 1)); // half a second
        CHECK(fake::Until([&] { return Threads() == quiet + 1; }));
        CHECK(fake::Until([&] { return Threads() == quiet; }));
        const int n = sounds();
        CHECK(n >= 30 && n <= 40); // 24 with the voice, 14 of silence
        CHECK(radio.Empty());

        // The source pauses with audio still queued, then resumes during
        // the stream's silent tail. The pad needs the same route again.
        CHECK(RadioBlock(twoSeconds.data(), 16000, 1, 8000, 1, 11));
        CHECK(fake::Until([&] { return sounds() > 0; }));
        RadioBlock(nullptr, 0, 0, 0, 0, 11);
        CHECK(fake::Until([] { return radio.Empty(); }, 1000));
        fake::Take();
        CHECK(RadioBlock(voice.data(), 800, 1, 8000, 1, 11));
        CHECK(fake::Until([] {
            for (const auto& r : fake::Take())
                if (!r.Sound() && r.bytes[3 + kOffAudioFlags] == 0x30) return true;
            return false;
        }, 1000));
        CHECK(FirstStep(quiet));
        CHECK(fake::Until([&] { return Threads() == quiet; }));
        Steps();
        const std::vector<short> speech(40000, 9000); // the same while a voice plays: one stream, no extra wait
        // Haptics are already running. The voice must renew the speaker
        // state even if the last report set the same route.
        g_step.Store({ Event::Slide, io::SteadyNowSec(), .5f, .5f, HapticKind::Slide, true });
        CHECK(fake::Until([&] { return sounds() > 0; }));
        CHECK(RadioBlock(speech.data(), 40000, 1, 8000, 1, 2));
        CHECK(fake::Until([] {
            for (const auto& r : fake::Take())
                if (!r.Sound() && r.bytes[3 + kOffAudioFlags] == 0x30 &&
                    !(r.bytes[3 + kOffFlags0] & kFlag0HapticsSelect)) return true;
            return false;
        }, 500));
        g_step.Store({});
        Steps();
        CHECK(!radio.Empty());
        CHECK(fake::Until([&] { return Threads() == quiet; }));

        // Refused: rumble takes over at once, and later the waves come back.
        fake::refuse = true;
        auto state = [](bool rumble) {
            for (const auto& r : fake::Take())
                if (!r.Sound() && rumble == (r.bytes[3 + kOffMotorLeft] && r.bytes[3 + kOffFlags0] & kFlag0HapticsSelect) &&
                    rumble == !!(r.bytes[3 + kOffFlags2] & kFlag2CompatRumbleNew)) return true;
            return false;
        };
        g_step.Store({ Event::Slide, io::SteadyNowSec(), .5f, .5f, HapticKind::Slide, true });
        CHECK(fake::Until([&] { return state(true); }, 1000));
        fake::refuse = false;
        CHECK(fake::Until([&] { return state(false); }));
        int back = 0;
        CHECK(fake::Until([&] { return (back += sounds()) > 3; }));
        g_step.Store({});
        CHECK(fake::Until([&] { return Threads() == quiet; }));
        CHECK(RadioBlock(twoSeconds.data(), 16000, 1, 8000, 1));
        CHECK(fake::Until([&] { return Threads() == quiet + 1; }));
        const HWND foreground = g_window.exchange(nullptr);
        CHECK(fake::Until([&] { return Threads() == quiet && radio.Empty() && !accepting; }, 1000));
        CHECK(RadioRoute() == SpeakerOff); // another program in front: the main mix keeps every voice
        g_window = foreground;
        CHECK(fake::Until([] { return accepting.load(); }));
        CHECK(RadioBlock(twoSeconds.data(), 16000, 1, 8000, 1, 3));
        CHECK(fake::Until([&] { return Threads() == quiet + 1; }));
        playing = false; // No more frames from the game. Park everything.
        CHECK(fake::Until([&] { return Threads() == quiet && radio.Empty() && !accepting; }, 1000));
        playing = true;
    });
    run(fake::device, false, [&] {
        Sleep(60);
        for (const auto& r : fake::Take()) CHECK(!r.bytes[3 + kOffSpeakerVolume] && !r.bytes[3 + kOffAudioFlags]);
        const int quiet = Threads();
        CHECK(!RadioBlock(voice.data(), 4000, 1, 8000, 1));
        Sleep(100);
        CHECK(Threads() == quiet && !sounds());
    });
    run(fake::cable, true, [&] {
        CHECK(!HasSpeaker()); // no sound device found for this pad
        Sleep(100);
        CHECK(!RadioBlock(voice.data(), 4000, 1, 8000, 1));
        for (const auto& r : fake::Take()) CHECK(r.bytes[0] == kUsbOutputReportId);
    });
}

// Start with a SoundCue and stop at the fake HID handle. With UNBOUND_OPENAL
// the null backend queues and plays the buffers just as the game does.
namespace path {
bool real;
unsigned source = 7, buffers[2]{11, 12};
float pitch;
int channels, rate;
std::vector<short> samples;
bool cached, streaming;
void (*queue)(unsigned, int, const unsigned*);
void (*play)(unsigned);
void (*sourcef)(unsigned, int, float);

int __fastcall Init(void*, void*, void*) {
    const int count = streaming ? 2 : 1;
    const int length = int(samples.size()) / count;
    if (!cached) for (int i = 0; i < count; ++i)
        sound::BufferData(buffers[i], channels == 1 ? 0x1101 : 0x1103,
                          samples.data() + length * i, length * 2, rate);
    if (real) {
        queue(source, count, buffers);
        sourcef(source, 0x100A, .8f);
        sourcef(source, 0x1003, pitch);
        play(source);
        CHECK(!sound::getError());
    }
    return 1;
}

void Decode(std::vector<fake::Report> reports, double level, double duration) {
    std::vector<uint64_t> memory(celt_decoder_get_size(2) / 8 + 1);
    auto decoder = reinterpret_cast<CELTDecoder*>(memory.data());
    CHECK(celt_decoder_init(decoder, 48000, 2) == 0 && celt_decoder_ctl(decoder, CELT_SET_SIGNALLING(0)) == 0);
    bool routed = false;
    int n = 0, first = -1, last = -1;
    double sum = 0;
    for (auto& r : reports) {
        auto& p = r.bytes;
        if (!r.Sound()) {
            routed = (p[3 + kOffFlags0] & 0xA0) == 0xA0 && (p[3 + kOffFlags1] & 0x80) &&
                      p[3 + kOffAudioFlags] == 0x30 && p[3 + kOffSpeakerVolume] == 0x64 && p[3 + kOffAudioControl2] == 3;
            continue;
        }
        CHECK(routed && p.size() == 547 && p[0] == 0x39 && p[140] == 0xD3 && p[141] == 200);
        CHECK(ReadLe32(p.data() + 543) == Crc32WithSeed(kCrcSeedOutput, p.data(), 543));
        for (int j = 12; j < 140; ++j) CHECK(!p[j]);
        for (int off : {142,342}) {
            CHECK(p[off] == 0xF4);
            ec_dec range;
            ec_dec_init(&range, p.data() + off + 1, 199);
            float out[960]{};
            CHECK(celt_decode_with_ec(decoder, p.data() + off + 1, 199, out, 480, &range, 0) == 480);
            for (int i = 0; i < 480; ++i, ++n) {
                const double v = out[i * 2];
                CHECK(std::fabs(v - out[i * 2 + 1]) < .01);
                sum += v * v;
                if (std::fabs(v) > level * .25) {
                    if (first < 0) first = n;
                    last = n;
                }
            }
        }
    }
    const double seconds = double(last + 1 - first) / kBtSoundRate;
    const double amplitude = std::sqrt(2 * sum / (last + 1 - first));
    std::printf("decoded %s %d Hz x %d: %.4f s / %.4f expected, level %.4f / %.4f expected\n",
                cached ? "cached" : streaming ? "stream" : "upload", rate, channels, seconds, duration, amplitude, level);
    CHECK(first >= 0 && std::fabs(seconds / duration - 1) < .01);
    CHECK(std::fabs(amplitude / level - 1) < .01);
}

void Line(int mode, bool police, bool stream, bool replay) {
    feel = mode;
    ub::Shared().padLast = mode != Full;
    cached = replay;
    streaming = stream;
    channels = stream ? 2 : 1;
    rate = stream ? 32000 : 8000;
    pitch = stream ? .5f : 1.f;
    constexpr double duration = .64;
    const int frames = int(duration * rate * pitch);
    samples.resize(frames * channels);
    for (int i = 0; i < frames; ++i) {
        const double tone = std::sin(6.283185307 * 250 * i / (rate * pitch));
        samples[i * channels] = short((channels == 1 ? 4096 : 6144) * tone);
        if (channels == 2) samples[i * 2 + 1] = short(2048 * tone);
    }

    struct Entry { char pad[16]; wchar_t text[64]; };
    Entry group{ {}, L"DialogueRadio" }, cueName{ {}, L"A_VO_SP01_1_1_1_Merc_Cue" };
    if (police) {
        wcscpy_s(group.text, L"DialogueAI");
        wcscpy_s(cueName.text, L"A_VO_AI_RadioChatter_Nonsense_Long_1_Cue");
    }
    char* table[] = { reinterpret_cast<char*>(&group), reinterpret_cast<char*>(&cueName) };
    struct { char** data; int count; } names{ table, 2 };
    sound::namesAddr = uintptr_t(&names);
    sound::dialogueRadioIndex = sound::dialogueAiIndex = -1;
    unsigned char cue[0x50]{}, component[0x70]{}, wave[0x50]{}, buffer[0x40]{}, src[0x40]{};
    ub::At<sound::Name>(cue, 0x2C) = {1, 0};
    ub::At<void*>(component, 0x34) = sound::audioComponentClass = component;
    ub::At<void*>(component, 0x58) = cue;
    ub::At<void*>(wave, 8) = component;
    ub::At<int>(wave, 0x3C) = police;
    ub::At<int>(buffer, 4) = stream;
    ub::At<unsigned>(buffer, 8) = buffers[0];
    ub::At<unsigned>(buffer, 12) = buffers[1];
    ub::At<int>(buffer, 0x28) = int(samples.size()) * 2;
    ub::At<int>(buffer, 0x2C) = channels;
    ub::At<int>(buffer, 0x30) = rate;
    ub::At<unsigned>(src, 0x2C) = source;
    ub::At<void*>(src, 0x34) = buffer;
    CHECK(fake::Until([] { Update(); return accepting.load(); }));
    fake::Take(); // Even with the route already set, require a refresh before the voice.
    CHECK(sound::Start(src, nullptr, wave));
    const double began = ub::Now();
    do {
        Update();
        sound::Post(.004f);
        Sleep(4);
    } while (ub::Now() - began < duration + .42);
    if (stream && !real) sound::EndRadio();
    CHECK(!sound::radioVoice.source);
    Decode(fake::Take(), (police ? .25 * sound::kChatter : .25) * kRadioLevel / 2, duration);
    if (real) {
        sound::al.sourceStop(source);
        sound::al.source(source, 0x1009, 0);
        CHECK(!sound::getError());
    }
}

void Run() {
    wchar_t dll[MAX_PATH]{};
    real = GetEnvironmentVariableW(L"UNBOUND_OPENAL", dll, MAX_PATH) != 0;
    if (real) {
        SetEnvironmentVariableW(L"ALSOFT_DRIVERS", L"null");
        auto lib = LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        sound::soft = lib;
        if (!lib || !sound::Open(lib, sound::Stereo) || !sound::RadioFunctions(lib)) {
            CHECK(false);
            return;
        }
        auto gen = sound::Proc<void(*)(int, unsigned*)>(lib, "alGenSources");
        auto create = sound::Proc<void(*)(int, unsigned*)>(lib, "alGenBuffers");
        gen(1, &source);
        create(2, buffers);
        // Reproduce the old lazy-upload branch. alBufferData does not
        // grant the persistent read permission that Start used to assume.
        const short sample[8]{};
        sound::bufferData(buffers[0], 0x1101, sample, sizeof sample, 8000);
        CHECK(!sound::getError());
        CHECK(!sound::mapBuffer(buffers[0], 0, sizeof sample, 5));
        const int error = sound::getError();
        std::printf("ordinary upload then persistent read: AL=%x\n", error);
        CHECK(error == 0xA003);
        queue = sound::Proc<decltype(queue)>(lib, "alSourceQueueBuffers");
        play = sound::Proc<decltype(play)>(lib, "alSourcePlay");
        sourcef = sound::Proc<decltype(sourcef)>(lib, "alSourcef");
    } else {
        sound::soft = GetModuleHandleW(nullptr);
        sound::al.source = [](unsigned, int, int) {};
        sound::bufferData = [](unsigned, int, const void*, int, int) {};
        sound::getError = [] { return 0; };
        sound::getSourcei = [](unsigned, int, int* v) { *v = 0x1012; };
        sound::getSourcef = [](unsigned, int key, float* v) { *v = key == 0x100A ? .8f : pitch; };
    }
    sound::radioHooked = sound::radioLayout = true;
    auto trampoline = &Init;
    std::memcpy(&sound::start, &trampoline, sizeof trampoline);
    sound::radio = RadioBlock;
    fake::bluetooth = true;
    wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    pad = new io::ControllerIo;
    speakerMode = SpeakerBoth;
    auto opts = fake::Options();
    opts.log = [](const char* line) { std::puts(line); };
    CHECK(pad->Start(opts) && fake::Ready(*pad));
    HANDLE worker = CreateThread(nullptr, 0, Output, nullptr, 0, nullptr);
    ub::controllerPlay = [](int, bool) -> void* { return feel == Full ? nullptr : &current; };
    Line(Off, false, false, false);
    Line(Full, false, false, real);
    ub::Shared().padLast = 1;
    Update(); // still in a scripted lock, with pad prompts restored
    CHECK(!player && current.slot == kDirectSlot && current.feel == Off);
    speakerMode = SpeakerOff;
    Update();
    CHECK(fake::Until([] { return !accepting; }));
    speakerMode = SpeakerBoth;
    Line(Rumble, true, true, false);
    ub::Shared().active = 0;
    Update();
    CHECK(fake::Until([] { return !accepting; }));
    SetEvent(stop);
    CHECK(WaitForSingleObject(worker, 5000) == WAIT_OBJECT_0);
    CloseHandle(worker);
    delete pad;
    pad = nullptr;
    CloseHandle(wake);
    CloseHandle(stop);
    if (real) {
        sound::al.current(nullptr);
        sound::al.destroy(sound::context);
        sound::al.close(sound::device);
        FreeLibrary(sound::soft);
    }
}
} // namespace path

int main() {
    radio.volume = 50;                                        // below the limiter, so that levels can be compared
    g_window = CreateWindowW(L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    ReportBytes();
    Codec();
    Writer();
    Clock();
    Game();
    path::Run();
    if (!g_fails) std::puts("pad_sound_test: all checks passed");
    return g_fails != 0;
}
