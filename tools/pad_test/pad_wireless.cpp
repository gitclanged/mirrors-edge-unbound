// Hand test for a DualSense on Bluetooth: sound from its speaker and real haptics, without a cable.
// First the loudness of the voice and the strength of the game's effects, then on request the measurements and the
// report layouts of public projects. Writes pad_test_wireless.txt beside the program, without serial number or address.
#include "input/controller_audio.h"
#include "input/pad_sound.h"

#include <conio.h>
#include <functional>
#include <cstdarg>
#include <timeapi.h>

using namespace ub::controller;

namespace {
io::ControllerIo g_pad;
PadSound g_sound;
FILE* g_log;

void Line(const char* format, ...) {
    va_list args;
    va_start(args, format);
    char text[512];
    vsnprintf(text, sizeof text, format, args);
    va_end(args);
    printf("%s\n", text);
    if (g_log) {
        fprintf(g_log, "%s\n", text);
        fflush(g_log);
    }
}

constexpr double kTau = 6.283185307179586;

// "pad_test_wireless --dry <file>" needs no controller: a stand-in answers, keys press themselves and the file
// gets every report as time (double), length (DWORD) and bytes.
namespace dry {
FILE* file;
std::atomic<bool> shaking;
DWORD Read(HANDLE stop, uint8_t* p, DWORD& size) {
    if (WaitForSingleObject(stop, 1) != WAIT_TIMEOUT) return ERROR_OPERATION_ABORTED;
    static uint8_t turn;
    size = kBtInputBytes;
    std::memset(p, 0, size);
    p[0] = kBtReportId;
    p[2 + 53] = 0;
    const int16_t up = int16_t(8192 + (shaking && (++turn & 1) ? 900 : turn & 3));
    std::memcpy(p + 2 + 23, &up, 2);
    WriteLe32(p + 74, Crc32WithSeed(kCrcSeedInput, p, 74));
    return ERROR_SUCCESS;
}
DWORD Write(const uint8_t* p, DWORD size) {
    const double now = io::SteadyNowSec();
    fwrite(&now, sizeof now, 1, file);
    fwrite(&size, sizeof size, 1, file);
    fwrite(p, size, 1, file);
    const uint8_t* moves = p + (p[0] == kBtReportId ? 3 + kOffMotorRight : p[0] == 0x39 ? 12 : p[11] == 0x90 ? 78 : 13);
    shaking = std::any_of(moves, moves + (p[0] == kBtReportId ? 2 : 64), [](uint8_t v) { return v != 0; });
    return ERROR_SUCCESS;
}
const io::TestDevice device{ true, [] { return true; }, Read, Write };
}

int Key() { return dry::file ? '1' : _getch(); }

// ---- What the clips play

float Tone(double t) { return .4f * float(std::sin(kTau * 440 * t)); }

// Syllables of a buzzing "voice" with moving vowels, about as wide as a radio.
float Voice(double t) {
    const double syllable = std::fmod(t, .22) / .22;
    const double loud = std::sin(kTau * .5 * std::min(syllable * 1.25, 1.));
    const double pitch = 125 + 12 * std::sin(kTau * .7 * t);
    const double vowel = .5 + .5 * std::sin(kTau * 1.3 * t);
    double v = 0;
    for (int k = 3; k <= 22; ++k) {
        const double f = 125. * k;
        const double a = (f - (420 + 380 * vowel)) / 160, b = (f - (2100 - 900 * vowel)) / 260;
        v += (std::exp(-a * a) + .6 * std::exp(-b * b)) * std::sin(kTau * pitch * k * t);
    }
    return float(std::clamp(.22 * loud * v, -.8, .8));
}

StereoSample Sweep(double t) { // left hand 1.5 s, right hand 1.5 s
    const double u = std::fmod(t, 1.5);
    const double fade = std::min({ 1., u * 20, (1.5 - u) * 20 });
    const float v = float(.9 * fade * std::sin(kTau * (45 * u + (230 - 45) * u * u / 3)));
    return t < 1.5 ? StereoSample{ v, 0 } : StereoSample{ 0, v };
}
// The game's own effects, through the game's own code.
StereoSample Effect(Pulse pulse, int voice, double t) {
    Frame f{};
    f.updated = t;
    f.slot = kDirectSlot;
    f.feel = Full;
    f.voices[voice] = pulse;
    return Audio(f, t, 0);
}
StereoSample Steps(double t) {
    const int n = int(t / .35);
    return Effect({ Event::Foot, n * .35, n & 1 ? .06f : .02f, n & 1 ? .02f : .06f, HapticKind::LedgeTick }, Frame::Step, t);
}
StereoSample Landings(double t) { return Effect(t < .8 ? Landing(.05, 300) : Landing(.8, 580), Frame::Impact, t); }
StereoSample Sliding(double t) { return Effect(Movement(t < 1.2 ? 16 : 4, t < 1.2 ? 0 : 1.2), Frame::Motion, t); }
StereoSample Buzz(double t) { const float v = float(std::sin(kTau * 100 * t)); return { v, v }; }

Radio g_radio;
struct Clip {
    double seconds;
    float (*sound)(double);
    StereoSample (*feel)(double);
    bool radio{}; // the voice takes the game's way: 16 bit at 22050 Hz, then evened out
} g_clip;
unsigned g_slot;
uint8_t g_preamp = kSpeakerPreamp;

bool Fill(float* mono, int8_t* haptics, double) {
    const double t = g_slot++ * kBtSlotSec;
    if (t >= g_clip.seconds) return false;
    for (size_t i = 0; g_clip.sound && i < kBtSoundFrames; ++i) {
        const double at = t + kBtSlotSec * i / kBtSoundFrames;
        mono[i] = g_clip.sound(at) * float(std::clamp((g_clip.seconds - at) * 50, 0., 1.));
    }
    for (size_t i = 0; g_clip.radio && i < kBtSoundFrames; ++i) mono[i] = g_radio.Next(kBtSoundRate);
    for (size_t i = 0; g_clip.feel && i < kBtHapticsFrames; ++i) {
        const auto v = g_clip.feel(t + double(i) / kBtHapticsRate);
        haptics[2 * i] = QuantizeS8(v.left);
        haptics[2 * i + 1] = QuantizeS8(v.right);
    }
    return true;
}

// ---- Controller state

bool Headphones() {
    InputReport in{};
    return g_pad.LatestInput(in) && in.headphones;
}
OutputState Quiet(bool haptics) {
    OutputState s = MakeGoodbyeState();
    s.flags1 = kFlag1LightBar;
    s.green = 60;
    if (haptics) {
        s.flags0 &= ~(kFlag0CompatRumble | kFlag0HapticsSelect);
        s.flags2 &= ~kFlag2CompatRumbleNew;
    }
    ApplySpeaker(s, true, Headphones());
    if (s.audioControl2) s.audioControl2 = g_preamp;
    return s;
}

void Stats(const char* name) {
    const auto s = g_pad.TakeSoundStats();
    Line("    %s: %u reports, %u bytes accepted, %u failed (last error %lu), %u late, %u dropped, slowest write %.1f ms",
         name, s.sent, s.bytes, s.failed, s.error, g_sound.TakeLate(), s.dropped, s.slowest * 1000);
}

void Play(const char* name, const Clip& clip, const BtSoundLayout& layout) {
    g_pad.SetState(Quiet(true));
    Sleep(40);
    g_clip = clip;
    g_slot = 0;
    if (clip.radio) {
        std::vector<short> pcm(size_t(clip.seconds * 22050)); // a loud half and a quiet half
        for (size_t i = 0; i < pcm.size(); ++i)
            pcm[i] = short(32767 * (i < pcm.size() / 2 ? 1 : .35) * Voice(double(i) / 22050));
        g_radio.Clear();
        g_radio.headphones = Headphones();
        if (!g_radio.Push(pcm.data(), unsigned(pcm.size()), 1, 22050, 1)) Line("    the voice does not fit");
    }
    g_sound.Play(g_pad, Fill, layout);
    while (g_sound.Playing()) Sleep(10);
    g_pad.SetState(Quiet(false));
    Stats(name);
}

// 0: stop. Otherwise the number of the answer.
template<class Replay>
int Ask(const char* what, const char* one, const char* two, const char* three, Replay replay) {
    for (;;) {
        printf("  %s?\n    [1] %s  [2] %s  [3] %s  [r] again  [q] stop: ", what, one, two, three);
        const int key = Key();
        printf("%c\n", key > 32 && key < 127 ? key : ' ');
        if (key == 'r' || key == 'R') { replay(); continue; }
        if (key == 'q' || key == 'Q' || key == 27) { Line("  %s: stopped here", what); return 0; }
        if (key >= '1' && key <= '3') {
            Line("  %s: %s", what, key == '1' ? one : key == '2' ? two : three);
            return key - '0';
        }
    }
}

// ---- The pad's own motion sensor says when a vibration starts

double Onset(const std::function<void()>& before, const std::function<void()>& start) {
    auto shake = [](const InputReport& a, const InputReport& b) {
        int most = 0;
        for (int i = 0; i < 3; ++i) most = std::max(most, std::abs(a.accel[i] - b.accel[i]));
        return most;
    };
    InputReport rest{}, in{};
    Sleep(500);
    if (!g_pad.LatestInput(rest)) return -1;
    int noise = 0;
    for (double end = io::SteadyNowSec() + .25; io::SteadyNowSec() < end; Sleep(1))
        if (g_pad.LatestInput(in)) noise = std::max(noise, shake(in, rest));
    const int limit = std::max(250, noise * 3);
    before();
    const double begin = io::SteadyNowSec();
    start();
    double onset = -1;
    for (double now = begin; now < begin + .4 && onset < 0; now = io::SteadyNowSec(), Sleep(1))
        if (g_pad.LatestInput(in) && shake(in, rest) > limit) onset = now - begin;
    return onset;
}

void MeasureOnset(const char* name, const std::function<void()>& start) {
    double best[3];
    char text[80]{};
    for (double& ms : best) {
        ms = Onset([] {}, start) * 1000;
        while (g_sound.Playing()) Sleep(5);
        g_pad.SetState(Quiet(false));
        const size_t used = strlen(text);
        if (ms < 0) snprintf(text + used, sizeof text - used, "  none");
        else snprintf(text + used, sizeof text - used, "  %.0f ms", ms);
    }
    Line("  %-34s%s", name, text);
}

void MeasureHaptics(const char* name, const BtSoundLayout& layout, bool silencer = false) {
    MeasureOnset(name, [&] {
        OutputState s = Quiet(true);
        if (silencer) s.flags0 |= kFlag0HapticsSelect;
        g_pad.SetState(s);
        g_clip = { .25, nullptr, Buzz };
        g_slot = 0;
        g_sound.Play(g_pad, Fill, layout);
    });
    g_pad.TakeSoundStats();
    g_sound.TakeLate();
}

// A footstep in the game meets a running stream and has to wait for its next report.
std::atomic<bool> g_run, g_kick;
bool FillKicks(float*, int8_t* haptics, double) {
    static int left;
    if (g_kick.exchange(false)) left = 6;
    for (size_t i = 0; left && i < kBtHapticsFrames; ++i)
        haptics[2 * i] = haptics[2 * i + 1] = QuantizeS8(float(std::sin(kTau * 3 * double(i) / kBtHapticsFrames)));
    if (left) --left;
    return g_run;
}
void MeasureStream(const char* name, const BtSoundLayout& layout) {
    g_pad.SetState(Quiet(true));
    g_run = true;
    g_sound.Play(g_pad, FillKicks, layout);
    double sum = 0, least = 1e9, most = 0;
    int found = 0;
    for (int i = 0; i < 8; ++i) {
        const double ms = 1000 * Onset([i] { Sleep(i * 5 % 23); }, [] { g_kick = true; });
        if (ms < 0) continue;
        ++found;
        sum += ms;
        least = std::min(least, ms);
        most = std::max(most, ms);
    }
    g_run = false;
    while (g_sound.Playing()) Sleep(5);
    Line("  %-34s  %.0f to %.0f ms, %.0f on average, %d of 8 felt", name, found ? least : 0, most, found ? sum / found : 0, found);
    Stats("stream");
}

// ---- Firmware: feature report 0x20 has build date and versions, no serial number

void Firmware() {
    const auto found = io::FindDualSenseHid();
    io::HidDll hid;
    HANDLE h = found.path.empty() ? INVALID_HANDLE_VALUE
        : CreateFileW(found.path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                      OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    io::PHIDP_PREPARSED_DATA prepared{};
    io::HIDP_CAPS caps{};
    if (hid.Load() && hid.getPreparsed(h, &prepared) && prepared) {
        hid.getCaps(prepared, &caps);
        hid.freePreparsed(prepared);
    }
    Line("Windows report lengths: input %u, output %u, feature %u",
         caps.InputReportByteLength, caps.OutputReportByteLength, caps.FeatureReportByteLength);
    std::vector<uint8_t> data(std::max<size_t>(caps.FeatureReportByteLength, 64));
    data[0] = 0x20;
    if (hid.getFeature && hid.getFeature(h, data.data(), ULONG(data.size())))
        Line("Firmware: built %.11s %.8s, version %08X, hardware %08X, update %04X", reinterpret_cast<char*>(&data[1]),
             reinterpret_cast<char*>(&data[12]), ReadLe32(&data[28]), ReadLe32(&data[24]), data[44] | data[45] << 8);
    else Line("Firmware: not readable (error %lu)", GetLastError());
    CloseHandle(h);
}

BOOL WINAPI OnClose(DWORD) {
    g_pad.ShutdownAtProcessExit();
    Sleep(150); // the writer sends its goodbye
    return FALSE;
}

int Test() {
    io::ControllerOptions options{};
    if (dry::file) options.test = &dry::device;
    else Firmware();
    options.log = [](const char* s) { Line("[pad] %s", s); };
    g_pad.Start(options);
    InputReport in{};
    for (int i = 0; i < 400 && !g_pad.LatestInput(in); ++i) Sleep(10);
    if (!g_pad.IsConnected() || !in.bluetooth) {
        Line(g_pad.IsConnected() ? "The controller is on the cable. Unplug it, press the PS button and start this again."
                                 : "No DualSense found. Press its PS button and start this again.");
        return 1;
    }
    Line("Connection: Bluetooth, product %04X, battery %u%%, %s", g_pad.ProductId(), in.battery.percent,
         in.headphones ? "headphones in the controller (sound goes there)" : "sound goes to the controller's speaker");

    printf("\nPart 1. Take the controller in your hands. A robot voice speaks one loud and one quiet sentence,\n"
           "at three levels. Press a key to begin. ");
    Key();
    printf("\n");
    Line("Loudness of the voice (preamp 2, 3 and 5, volume 64)");
    const uint8_t levels[] = { 2, 3, 5 };
    auto speak = [&] {
        for (int i = 0; i < 3; ++i) {
            printf("  Level %d ...\n", i + 1);
            g_preamp = levels[i];
            Play("voice", { 2.8, nullptr, nullptr, true }, kBtSound39);
            Sleep(400);
        }
    };
    speak();
    int level = Ask("Which level is right for the game", "level 1", "level 2", "level 3", speak);
    if (!level) return 0;
    g_preamp = levels[level - 1];
    if (!Ask("And how is that level", "good", "still too quiet", "too loud or rough", [] {
            Play("voice", { 2.8, nullptr, nullptr, true }, kBtSound39); })) return 0;

    printf("\nPart 2. The game's effects as they are now. Press a key. ");
    Key();
    printf("\n");
    Line("Strength of the effects");
    const struct { const char* name; Clip clip; } effects[] = {
        { "Eight footsteps", { 2.8, nullptr, Steps } },
        { "A small and a big landing", { 1.4, nullptr, Landings } },
        { "A slide, then a wall run on the left", { 2.4, nullptr, Sliding } },
        { "Voice and footsteps together", { 2.8, nullptr, Steps, true } },
    };
    for (const auto& e : effects) {
        auto play = [&] { printf("  %s ...\n", e.name); Play("effect", e.clip, kBtSound39); };
        play();
        if (!Ask(e.name, "good", "too weak or something missing", "too strong", play)) return 0;
    }

    printf("\nThat was the important part. [m] measures delays and compares report layouts (3 minutes), any other key ends: ");
    const int more = dry::file ? 'm' : Key();
    printf("\n");
    if (more != 'm' && more != 'M') return 0;

    printf("\nPart 3. Lay the controller on something soft and do not touch it for one minute.\n"
           "It buzzes many times and measures itself. Press a key to begin. ");
    Key();
    printf("\n");
    Line("Time from the command to the first shake:");
    // 0x32 has to come first. ds5haptics saw pads ignore it after a report with sound.
    MeasureHaptics("Haptics, report 32", kBtHaptics32);
    MeasureOnset("Rumble", [] {
        OutputState s = Quiet(false);
        s.motorLeft = s.motorRight = 255;
        g_pad.SetState(s);
    });
    MeasureHaptics("Haptics, report 39 (A)", kBtSound39);
    MeasureHaptics("Haptics, report 39, rumble bit set", kBtSound39, true);
    MeasureHaptics("Haptics, report 36 with state (B)", kBtSound36State);
    MeasureHaptics("Haptics, report 36 (C)", kBtSound36);
    Line("The same inside a running stream, as in the game:");
    static constexpr BtSoundLayout shortBuffer{ 0x36, 398, 1, false, true, 24, 24 };
    MeasureStream("Report 39 (A)", kBtSound39);
    MeasureStream("Report 36 (C)", kBtSound36);
    MeasureStream("Report 36, buffer 24 (D)", shortBuffer);

    printf("\nPart 4. Take the controller in your hands. Each variant plays:\n"
           "  a steady tone for 1 second, then 2.5 seconds of the robot voice,\n"
           "  then a rising vibration, first only left, then only right (1.5 seconds each).\n");
    const struct { const char* name; const BtSoundLayout& layout; } variants[] = {
        { "Variant A (report 39)", kBtSound39 },
        { "Variant B (report 36 with state)", kBtSound36State },
        { "Variant C (report 36)", kBtSound36 },
        { "Variant D (report 36, buffer 24)", shortBuffer },
    };
    for (const auto& v : variants) {
        printf("\nPress a key for %s. ", v.name);
        Key();
        printf("\n");
        Line("%s", v.name);
        auto sound = [&] {
            Play("tone", { 1, Tone }, v.layout);
            Play("voice", { 2.5, Voice }, v.layout);
        };
        auto feel = [&] { Play("vibration", { 3, nullptr, Sweep }, v.layout); };
        sound();
        if (!Ask("Sound", "clear", "crackles, gaps or wrong pitch", "nothing", sound)) return 0;
        feel();
        if (!Ask("Vibration", "left, then right", "felt, but not like that", "nothing", feel)) return 0;
    }
    return 0;
}
} // namespace

int main(int count, char** words) {
    if (count == 3 && !strcmp(words[1], "--dry") && (dry::file = fopen(words[2], "wb")) == nullptr) return 1;
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (wchar_t* name = wcsrchr(path, L'\\')) wcscpy_s(name + 1, MAX_PATH - (name + 1 - path), L"pad_test_wireless.txt");
    g_log = _wfopen(path, L"w");
    SetConsoleCtrlHandler(OnClose, TRUE);
    timeBeginPeriod(1);
    Line("Wireless DualSense test. Close the game, Steam and other controller programs first.");
    const int result = Test();
    g_sound.Stop();
    if (g_pad.IsConnected()) {
        g_pad.SetState(MakeGoodbyeState());
        Sleep(40);
    }
    g_pad.Close();
    Line("Done. Everything is off again.");
    if (g_log) fclose(g_log);
    if (dry::file) fclose(dry::file);
    printf("The answers are in pad_test_wireless.txt beside this program. Press a key to close. ");
    Key();
    return result;
}
