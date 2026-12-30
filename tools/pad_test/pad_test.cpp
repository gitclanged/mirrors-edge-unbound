// Hand-test console tool for DualSense (USB & Bluetooth) and Xbox trigger rumble (Windows.Gaming.Input).
// Never packaged for players. Writes effect-by-effect answers to pad_test.txt and leaves every motor/trigger/LED off.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <conio.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <roapi.h>
#include <winstring.h>
#include <windows.gaming.input.h>
#include <wrl/client.h>

#include "input/dualsense_io.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;
using namespace ub::dualsense;

namespace {

io::ControllerIo g_ds;

struct XInputVib { WORD leftMotor; WORD rightMotor; };
struct XInputPad { WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };
struct XInputState { DWORD packet; XInputPad pad; };
using XInputGetState_t = DWORD(WINAPI*)(DWORD, XInputState*);
using XInputSetState_t = DWORD(WINAPI*)(DWORD, XInputVib*);

struct XInputApi {
    HMODULE mod{};
    XInputGetState_t getState{};
    XInputSetState_t setState{};

    bool Load() {
        if (getState && setState) return true;
        mod = LoadLibraryW(L"xinput1_4.dll");
        if (!mod) mod = LoadLibraryW(L"xinput1_3.dll");
        if (!mod) return false;
        getState = reinterpret_cast<XInputGetState_t>(GetProcAddress(mod, "XInputGetState"));
        setState = reinterpret_cast<XInputSetState_t>(GetProcAddress(mod, "XInputSetState"));
        return getState && setState;
    }

    int FirstConnectedSlot() {
        if (!Load()) return -1;
        for (DWORD i = 0; i < 4; ++i) {
            XInputState st{};
            if (getState(i, &st) == ERROR_SUCCESS) return static_cast<int>(i);
        }
        return -1;
    }

    void StopAll() {
        if (!setState) return;
        for (DWORD i = 0; i < 4; ++i) {
            XInputVib off{};
            setState(i, &off);
        }
    }
} g_xi;

BOOL WINAPI ConsoleCtrlHandler(DWORD) {
    g_ds.ShutdownAtProcessExit();
    g_xi.StopAll();
    return FALSE;
}

void AtExitCleanup() {
    g_ds.ShutdownAtProcessExit();
    g_xi.StopAll();
}

void PrintLog(const char* line) {
    std::printf("[io] %s\n", line);
}

struct ReportWriter {
    FILE* f{};

    explicit ReportWriter(const char* path) {
        f = std::fopen(path, "w");
    }
    ~ReportWriter() {
        if (f) std::fclose(f);
    }
    void Line(const char* fmt, ...) {
        va_list ap;
        va_start(ap, fmt);
        char buf[512]{};
        std::vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);
        std::printf("%s\n", buf);
        if (f) {
            std::fprintf(f, "%s\n", buf);
            std::fflush(f);
        }
    }
};

// Prompts: [1] felt it, [2] felt nothing, [3] wrong, [r] replay, [q] quit.
// Returns false if user chose to quit early.
template <typename ReplayFn>
bool AskAnswer(ReportWriter& rep, const char* effectName, ReplayFn&& replay, bool heard = false) {
    while (true) {
        std::printf("  %s -> [1] %s  [2] %s  [3] wrong  [r] replay  [q] quit: ",
                    effectName, heard ? "heard it" : "felt/saw it", heard ? "heard nothing" : "felt nothing");
        std::fflush(stdout);
        const int ch = _getch();
        std::printf("%c\n", (ch >= 32 && ch < 127) ? ch : '?');
        if (ch == '1') { rep.Line("%-42s : %s", effectName, heard ? "heard it" : "felt it"); return true; }
        if (ch == '2') { rep.Line("%-42s : %s", effectName, heard ? "heard nothing" : "felt nothing"); return true; }
        if (ch == '3') { rep.Line("%-42s : wrong", effectName); return true; }
        if (ch == 'r' || ch == 'R') { replay(); continue; }
        if (ch == 'q' || ch == 'Q' || ch == 27) {
            rep.Line("%-42s : quit requested", effectName);
            return false;
        }
    }
}

// ---- WASAPI 4-channel DualSense USB haptics player (channels 3 & 4 only; never touches default audio device)

struct WasapiHaptics {
    ComPtr<IMMDevice> device;
    std::wstring friendlyName;

    bool FindPadFourChannelEndpoint() {
        device.Reset();
        friendlyName.clear();

        ComPtr<IMMDeviceEnumerator> enumerator;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                    IID_PPV_ARGS(&enumerator)))) {
            return false;
        }
        ComPtr<IMMDeviceCollection> list;
        if (FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &list))) {
            return false;
        }
        UINT count = 0;
        if (FAILED(list->GetCount(&count))) return false;

        for (UINT i = 0; i < count; ++i) {
            ComPtr<IMMDevice> cand;
            if (FAILED(list->Item(i, &cand))) continue;

            ComPtr<IPropertyStore> props;
            if (FAILED(cand->OpenPropertyStore(STGM_READ, &props))) continue;
            PROPVARIANT pv;
            PropVariantInit(&pv);
            std::wstring name;
            if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) {
                name = pv.pwszVal;
            }
            PropVariantClear(&pv);

            const bool looksLikeDualSense =
                io::HasSubstringInsensitive(name.c_str(), L"Wireless Controller") ||
                io::HasSubstringInsensitive(name.c_str(), L"DualSense");
            if (!looksLikeDualSense) continue;

            ComPtr<IAudioClient> client;
            if (FAILED(cand->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client))) continue;
            WAVEFORMATEX* mix = nullptr;
            if (FAILED(client->GetMixFormat(&mix)) || !mix) continue;
            const WORD channels = mix->nChannels;
            CoTaskMemFree(mix);

            if (channels >= 4) {
                device = cand;
                friendlyName = name;
                return true;
            }
        }
        return false;
    }

    bool PlayWaveform(HapticKind kind, float strength) {
        if (!device) return false;
        ComPtr<IAudioClient> client;
        if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client))) return false;

        WAVEFORMATEX* mix = nullptr;
        if (FAILED(client->GetMixFormat(&mix)) || !mix) return false;

        const bool isFloat = (mix->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) ||
            (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
             reinterpret_cast<WAVEFORMATEXTENSIBLE*>(mix)->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
        const bool isPcm16 = (mix->wFormatTag == WAVE_FORMAT_PCM && mix->wBitsPerSample == 16) ||
            (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mix->wBitsPerSample == 16 &&
             reinterpret_cast<WAVEFORMATEXTENSIBLE*>(mix)->SubFormat == KSDATAFORMAT_SUBTYPE_PCM);

        if (mix->nChannels < 4 || (!isFloat && !isPcm16)) {
            CoTaskMemFree(mix);
            return false;
        }

        const REFERENCE_TIME bufDur = 500000; // 50 ms shared buffer
        if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, bufDur, 0, mix, nullptr))) {
            CoTaskMemFree(mix);
            return false;
        }

        UINT32 bufFrames = 0;
        ComPtr<IAudioRenderClient> render;
        if (FAILED(client->GetBufferSize(&bufFrames)) ||
            FAILED(client->GetService(IID_PPV_ARGS(&render)))) {
            CoTaskMemFree(mix);
            return false;
        }

        const double rate = static_cast<double>(mix->nSamplesPerSec);
        const WORD nCh = mix->nChannels;
        const double totalSec = HapticDuration(kind) + 0.030;
        const UINT32 totalFrames = static_cast<UINT32>(std::ceil(totalSec * rate));
        UINT32 cursor = 0;
        bool started = false;

        while (cursor < totalFrames) {
            UINT32 padding = 0;
            if (FAILED(client->GetCurrentPadding(&padding))) break;
            const UINT32 avail = (bufFrames > padding) ? (bufFrames - padding) : 0;
            if (avail == 0) {
                if (!started) { client->Start(); started = true; }
                Sleep(2);
                continue;
            }
            const UINT32 chunk = std::min<UINT32>(avail, totalFrames - cursor);
            BYTE* data = nullptr;
            if (FAILED(render->GetBuffer(chunk, &data)) || !data) break;
            std::memset(data, 0, static_cast<size_t>(chunk) * mix->nBlockAlign);

            for (UINT32 f = 0; f < chunk; ++f) {
                const double t = static_cast<double>(cursor + f) / rate;
                const StereoSample s = SampleHaptic(kind, t, strength);
                // Channels 0 & 1 (speaker/headset) stay 0; channels 2 & 3 drive left & right haptic actuators.
                if (isFloat) {
                    float* row = reinterpret_cast<float*>(data) + static_cast<size_t>(f) * nCh;
                    row[2] = s.left;
                    row[3] = s.right;
                } else {
                    int16_t* row = reinterpret_cast<int16_t*>(data) + static_cast<size_t>(f) * nCh;
                    row[2] = static_cast<int16_t>(std::lround(std::clamp(s.left, -1.0f, 1.0f) * 32767.0f));
                    row[3] = static_cast<int16_t>(std::lround(std::clamp(s.right, -1.0f, 1.0f) * 32767.0f));
                }
            }
            render->ReleaseBuffer(chunk, 0);
            cursor += chunk;
            if (!started) { client->Start(); started = true; }
        }

        if (started) {
            Sleep(35);
            client->Stop();
        }
        CoTaskMemFree(mix);
        return true;
    }

    bool PlaySpeakerTone440() {
        if (!device) return false;
        ComPtr<IAudioClient> client;
        if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client))) return false;

        WAVEFORMATEX* mix = nullptr;
        if (FAILED(client->GetMixFormat(&mix)) || !mix) return false;

        const bool isFloat = (mix->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) ||
            (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
             reinterpret_cast<WAVEFORMATEXTENSIBLE*>(mix)->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
        const bool isPcm16 = (mix->wFormatTag == WAVE_FORMAT_PCM && mix->wBitsPerSample == 16) ||
            (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mix->wBitsPerSample == 16 &&
             reinterpret_cast<WAVEFORMATEXTENSIBLE*>(mix)->SubFormat == KSDATAFORMAT_SUBTYPE_PCM);

        if (mix->nChannels < 4 || (!isFloat && !isPcm16)) {
            CoTaskMemFree(mix);
            return false;
        }

        const REFERENCE_TIME bufDur = 500000; // 50 ms shared buffer
        if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, bufDur, 0, mix, nullptr))) {
            CoTaskMemFree(mix);
            return false;
        }

        UINT32 bufFrames = 0;
        ComPtr<IAudioRenderClient> render;
        if (FAILED(client->GetBufferSize(&bufFrames)) ||
            FAILED(client->GetService(IID_PPV_ARGS(&render)))) {
            CoTaskMemFree(mix);
            return false;
        }

        const double rate = static_cast<double>(mix->nSamplesPerSec);
        const WORD nCh = mix->nChannels;
        constexpr double toneSec = 1.0;
        constexpr double tau = 6.28318530717958647692;
        const UINT32 totalFrames = static_cast<UINT32>(std::ceil(toneSec * rate));
        UINT32 cursor = 0;
        bool started = false;

        while (cursor < totalFrames) {
            UINT32 padding = 0;
            if (FAILED(client->GetCurrentPadding(&padding))) break;
            const UINT32 avail = (bufFrames > padding) ? (bufFrames - padding) : 0;
            if (avail == 0) {
                if (!started) { client->Start(); started = true; }
                Sleep(2);
                continue;
            }
            const UINT32 chunk = std::min<UINT32>(avail, totalFrames - cursor);
            BYTE* data = nullptr;
            if (FAILED(render->GetBuffer(chunk, &data)) || !data) break;
            std::memset(data, 0, static_cast<size_t>(chunk) * mix->nBlockAlign);

            for (UINT32 f = 0; f < chunk; ++f) {
                const double t = static_cast<double>(cursor + f) / rate;
                double env = 1.0;
                if (t < 0.015) env = t / 0.015;
                else if (toneSec - t < 0.015) env = std::max(0.0, (toneSec - t) / 0.015);
                const float sample = static_cast<float>(0.12 * env * std::sin(tau * 440.0 * t));
                // Channels 0 & 1 drive speaker/headset; channels 2 & 3 (haptics) stay 0.
                if (isFloat) {
                    float* row = reinterpret_cast<float*>(data) + static_cast<size_t>(f) * nCh;
                    row[0] = sample;
                    row[1] = sample;
                } else {
                    int16_t* row = reinterpret_cast<int16_t*>(data) + static_cast<size_t>(f) * nCh;
                    const int16_t q = static_cast<int16_t>(std::lround(std::clamp(sample, -1.0f, 1.0f) * 32767.0f));
                    row[0] = q;
                    row[1] = q;
                }
            }
            render->ReleaseBuffer(chunk, 0);
            cursor += chunk;
            if (!started) { client->Start(); started = true; }
        }

        if (started) {
            Sleep(55);
            client->Stop();
        }
        CoTaskMemFree(mix);
        return true;
    }
};

// ---- Windows.Gaming.Input Xbox trigger rumble (plain ABI COM, no C++/WinRT codegen dependency)

void RunXboxTest(ReportWriter& rep, int slot) {
    rep.Line("=== Xbox controller test (XInput slot %d) ===", slot);
    rep.Line("Note (Microsoft Windows.Gaming.Input docs): Gamepad.Gamepads enumeration and GamepadVibration");
    rep.Line("are focus-gated to the foreground application. A desktop console program without a foreground");
    rep.Line("window in front may observe Gamepads.Size == 0 or suppressed trigger vibration; motors must also");
    rep.Line("be zeroed before losing focus so they do not latch on.");

    auto pulseXInput = [&](WORD left, WORD right, DWORD ms) {
        XInputVib v{ left, right };
        g_xi.setState(static_cast<DWORD>(slot), &v);
        Sleep(ms);
        XInputVib off{};
        g_xi.setState(static_cast<DWORD>(slot), &off);
    };

    auto runLeft = [&]() { pulseXInput(42000, 0, 500); };
    runLeft();
    if (!AskAnswer(rep, "Xbox XInput left motor (heavy)", runLeft)) { g_xi.StopAll(); return; }

    auto runRight = [&]() { pulseXInput(0, 42000, 500); };
    runRight();
    if (!AskAnswer(rep, "Xbox XInput right motor (light)", runRight)) { g_xi.StopAll(); return; }

    // Attempt Windows.Gaming.Input trigger impulse vibration.
    HWND consoleWnd = GetConsoleWindow();
    const bool consoleInFront = (consoleWnd != nullptr && GetForegroundWindow() == consoleWnd);
    rep.Line("Windows.Gaming.Input focus check: GetConsoleWindow=%p, foreground=%s",
             static_cast<void*>(consoleWnd), consoleInFront ? "yes" : "no");

    const HRESULT roHr = RoInitialize(RO_INIT_MULTITHREADED);
    const bool roUninit = SUCCEEDED(roHr);

    HSTRING classId = nullptr;
    const wchar_t* kClassName = RuntimeClass_Windows_Gaming_Input_Gamepad;
    HRESULT hr = WindowsCreateString(kClassName, static_cast<UINT32>(std::wcslen(kClassName)), &classId);
    ComPtr<ABI::Windows::Gaming::Input::IGamepadStatics> statics;
    if (SUCCEEDED(hr)) {
        hr = RoGetActivationFactory(classId, IID_PPV_ARGS(&statics));
        WindowsDeleteString(classId);
    }

    if (FAILED(hr) || !statics) {
        rep.Line("Windows.Gaming.Input unavailable (hr=0x%08lX)", static_cast<unsigned long>(hr));
        if (roUninit) RoUninitialize();
        return;
    }

    // WGI populates Gamepad.Gamepads asynchronously after activation; wait up to 400 ms.
    ComPtr<ABI::Windows::Gaming::Input::IGamepad> pad;
    UINT32 wgiCount = 0;
    for (int tries = 0; tries < 20 && !pad; ++tries) {
        ComPtr<ABI::Windows::Foundation::Collections::IVectorView<ABI::Windows::Gaming::Input::Gamepad*>> view;
        if (SUCCEEDED(statics->get_Gamepads(&view)) && view) {
            view->get_Size(&wgiCount);
            if (wgiCount > 0) view->GetAt(0, &pad);
        }
        if (!pad) Sleep(20);
    }

    rep.Line("Windows.Gaming.Input Gamepads.Size = %u", wgiCount);
    if (!pad) {
        rep.Line("Windows.Gaming.Input returned 0 gamepads (expected when console window lacks foreground focus).");
        if (roUninit) RoUninitialize();
        return;
    }

    auto pulseWgiTrigger = [&](double lt, double rt) {
        ABI::Windows::Gaming::Input::GamepadVibration vib{};
        vib.LeftTrigger = lt;
        vib.RightTrigger = rt;
        pad->put_Vibration(vib);
        Sleep(500);
        ABI::Windows::Gaming::Input::GamepadVibration off{};
        pad->put_Vibration(off);
    };

    auto runLt = [&]() { pulseWgiTrigger(0.65, 0.0); };
    runLt();
    if (!AskAnswer(rep, "Xbox WGI LeftTrigger impulse rumble", runLt)) {
        ABI::Windows::Gaming::Input::GamepadVibration off{};
        pad->put_Vibration(off);
        if (roUninit) RoUninitialize();
        return;
    }

    auto runRt = [&]() { pulseWgiTrigger(0.0, 0.65); };
    runRt();
    AskAnswer(rep, "Xbox WGI RightTrigger impulse rumble", runRt);

    ABI::Windows::Gaming::Input::GamepadVibration off{};
    pad->put_Vibration(off);
    if (roUninit) RoUninitialize();
}

void RunDualSenseTest(ReportWriter& rep, bool speakerOnly = false) {
    const bool bt = g_ds.IsBluetooth();
    // Wait up to 350 ms for the first extended input report so battery is known.
    InputReport in{};
    bool gotInput = false;
    for (int i = 0; i < 35; ++i) {
        if (g_ds.LatestInput(in)) { gotInput = true; break; }
        Sleep(10);
    }

    const char* chargeStr = in.battery.Full() ? "full" : (in.battery.Charging() ? "charging" : "discharging");
    if (gotInput) {
        rep.Line("=== DualSense (%04X:%04X) : %s, battery %u%% (%s) ===",
                 kVendorSony, g_ds.ProductId(), bt ? "wireless" : "cable",
                 static_cast<unsigned>(in.battery.percent), chargeStr);
    } else {
        rep.Line("=== DualSense (%04X:%04X) : %s, battery pending ===",
                 kVendorSony, g_ds.ProductId(), bt ? "wireless" : "cable");
    }

    auto playCableSpeakerStep = [&](WasapiHaptics& wasapi) -> bool {
        auto runSpeaker = [&]() {
            InputReport live{};
            const bool headphones = g_ds.LatestInput(live) && live.headphones;
            OutputState on{};
            if (headphones) {
                on.flags0 = kFlag0HeadphoneVol | kFlag0AudioControl;
                on.headphoneVolume = 0x50;
                on.audioFlags = 0x00;
            } else {
                on.flags0 = kFlag0SpeakerVol | kFlag0AudioControl;
                on.flags1 = kFlag1AudioControl2;
                on.speakerVolume = 0x64;
                on.audioFlags = 0x30;
                on.audioControl2 = 0x02;
            }
            g_ds.SetState(on);
            Sleep(25);
            wasapi.PlaySpeakerTone440();
            OutputState off{};
            off.flags0 = kFlag0AudioControl;
            off.audioFlags = 0x00;
            g_ds.SetState(off);
        };
        runSpeaker();
        return AskAnswer(rep, "speaker: quiet 440 Hz tone (1 s, ch0/1)", runSpeaker, true);
    };

    if (speakerOnly) {
        if (bt) {
            rep.Line("speaker: use pad_test_wireless.exe for a wireless controller");
            return;
        }
        WasapiHaptics wasapi{};
        if (!wasapi.FindPadFourChannelEndpoint()) {
            rep.Line("speaker: no 4-channel DualSense WASAPI endpoint found");
            return;
        }
        playCableSpeakerStep(wasapi);
        return;
    }

    auto stopMotorsAndTriggers = [&]() {
        OutputState s{};
        s.flags0 = kFlag0CompatRumble | kFlag0HapticsSelect | kFlag0RightTrigger | kFlag0LeftTrigger;
        s.flags2 = kFlag2CompatRumbleNew;
        s.rightTrigger = TriggerOff();
        s.leftTrigger = TriggerOff();
        g_ds.SetState(s);
    };

    // 1. Rumble left and right motor
    auto rumbleLeft = [&]() {
        OutputState s{};
        s.flags0 = kFlag0CompatRumble | kFlag0HapticsSelect;
        s.flags2 = kFlag2CompatRumbleNew;
        s.motorLeft = 180;
        g_ds.SetState(s);
        Sleep(500);
        stopMotorsAndTriggers();
    };
    rumbleLeft();
    if (!AskAnswer(rep, "Rumble: left motor (strong)", rumbleLeft)) return;

    auto rumbleRight = [&]() {
        OutputState s{};
        s.flags0 = kFlag0CompatRumble | kFlag0HapticsSelect;
        s.flags2 = kFlag2CompatRumbleNew;
        s.motorRight = 180;
        g_ds.SetState(s);
        Sleep(500);
        stopMotorsAndTriggers();
    };
    rumbleRight();
    if (!AskAnswer(rep, "Rumble: right motor (light)", rumbleRight)) return;

    // 2. Light bar red
    auto lightRed = [&]() {
        OutputState s{};
        s.flags1 = kFlag1LightBar;
        s.flags2 = kFlag2LightBarSetup;
        s.lightBarSetup = 0x02;
        s.red = 255; s.green = 0; s.blue = 0;
        g_ds.SetState(s);
    };
    lightRed();
    if (!AskAnswer(rep, "Light bar: red", lightRed)) return;

    // 3. Each trigger effect left and right
    struct TrigStep { const char* name; TriggerEffect eff; };
    const TrigStep steps[] = {
        { "constant resistance (start 1, str 6)", TriggerConstant(1, 6) },
        { "section resistance (zones 2..5, str 7)", TriggerSection(2, 5, 7) },
        { "weapon click (zones 3..6, str 8)", TriggerWeapon(3, 6, 8) },
        { "vibration (start 1, str 6, 45 Hz)", TriggerVibration(1, 9, 6, 45) },
        { "off (mode 0x05)", TriggerOff() },
    };

    for (int side = 0; side < 2; ++side) {
        const bool isLeft = (side == 0);
        for (const auto& st : steps) {
            char label[96]{};
            std::snprintf(label, sizeof(label), "Trigger %s: %s", isLeft ? "L2" : "R2", st.name);
            auto applyTrig = [&]() {
                OutputState s{};
                s.flags0 = kFlag0RightTrigger | kFlag0LeftTrigger;
                s.leftTrigger = isLeft ? st.eff : TriggerOff();
                s.rightTrigger = isLeft ? TriggerOff() : st.eff;
                g_ds.SetState(s);
            };
            applyTrig();
            std::printf("  (Pull %s now to feel effect)\n", isLeft ? "L2" : "R2");
            if (!AskAnswer(rep, label, applyTrig)) return;
        }
    }
    stopMotorsAndTriggers();

    // 4. Haptics generator (cable only: WASAPI 4-ch channels 3 & 4)
    WasapiHaptics wasapi{};
    bool haveWasapi = false;
    if (!bt) {
        haveWasapi = wasapi.FindPadFourChannelEndpoint();
        if (haveWasapi) {
            rep.Line("Cable haptics audio device: found 4-channel endpoint \"%ls\" (default device untouched)",
                     wasapi.friendlyName.c_str());
        } else {
            rep.Line("Cable haptics audio device: no 4-channel DualSense WASAPI endpoint found; skipping cable haptics");
        }
    } else {
        rep.Line("Wireless haptics and speaker: use pad_test_wireless.exe");
    }

    if (haveWasapi) {
        const HapticKind kinds[] = {
            HapticKind::LandingLight, HapticKind::LandingMedium, HapticKind::LandingHard,
            HapticKind::Slide, HapticKind::WallRun, HapticKind::LedgeTick, HapticKind::TrainRumble
        };
        for (HapticKind k : kinds) {
            char label[96]{};
            std::snprintf(label, sizeof(label), "Haptics (WASAPI ch3/4): %s", HapticName(k));
            auto playOne = [&]() { wasapi.PlayWaveform(k, 0.90f); };
            playOne();
            if (!AskAnswer(rep, label, playOne)) return;
        }
    }

    if (haveWasapi) {
        if (!playCableSpeakerStep(wasapi)) return;
    }

    // 5. Touchpad live view
    std::printf("\nTouchpad live view (touch with 1 or 2 fingers, click pad, press mute; press any key to finish view):\n");
    while (!_kbhit()) {
        InputReport live{};
        if (g_ds.LatestInput(live)) {
            std::printf("\r  T0:%s(%4u,%4u)  T1:%s(%4u,%4u)  click:%d  mute:%d  bat:%3u%%   ",
                        live.touch[0].active ? "ON " : "off", live.touch[0].x, live.touch[0].y,
                        live.touch[1].active ? "ON " : "off", live.touch[1].x, live.touch[1].y,
                        int(live.touchpadClick), int(live.muteButton), unsigned(live.battery.percent));
            std::fflush(stdout);
        }
        Sleep(16);
    }
    (void)_getch();
    std::printf("\n");
    AskAnswer(rep, "Touchpad live view (2 fingers, click, mute)", []() {});
}

} // namespace

int main(int argc, char** argv) {
    SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);
    std::atexit(AtExitCleanup);
    (void)CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    bool wantXbox = false;
    bool forceNoPad = false;
    bool speakerOnly = false;
    for (int i = 1; i < argc; ++i) {
        if (_stricmp(argv[i], "x") == 0 || _stricmp(argv[i], "--xbox") == 0) wantXbox = true;
        if (_stricmp(argv[i], "--no-pad") == 0) forceNoPad = true;
        if (_stricmp(argv[i], "speaker") == 0 || _stricmp(argv[i], "--speaker") == 0) speakerOnly = true;
    }

    if (forceNoPad) {
        std::printf("no pad connected\n");
        CoUninitialize();
        return 0;
    }

    io::ControllerOptions opts{};
    opts.log = &PrintLog;
    g_ds.Start(opts);

    // Give the background I/O thread up to 200 ms to complete its initial device scan.
    for (int i = 0; i < 20 && !g_ds.IsConnected(); ++i) Sleep(10);

    const bool haveDs = g_ds.IsConnected();
    const int xboxSlot = g_xi.FirstConnectedSlot();

    if (!haveDs && xboxSlot < 0) {
        std::printf("no pad connected\n");
        g_ds.Close();
        CoUninitialize();
        return 0;
    }

    ReportWriter rep("pad_test.txt");
    if (wantXbox) {
        if (xboxSlot < 0) {
            rep.Line("no Xbox pad connected");
        } else {
            RunXboxTest(rep, xboxSlot);
        }
    } else if (haveDs) {
        RunDualSenseTest(rep, speakerOnly);
        if (xboxSlot >= 0) {
            std::printf("\nXbox pad also detected in slot %d. Press 'x' within 3 s to test Xbox pad too, or any other key to finish: ", xboxSlot);
            std::fflush(stdout);
            for (int i = 0; i < 30 && !_kbhit(); ++i) Sleep(100);
            if (_kbhit()) {
                const int c = _getch();
                std::printf("%c\n", (c >= 32 && c < 127) ? c : '?');
                if (c == 'x' || c == 'X') RunXboxTest(rep, xboxSlot);
            } else {
                std::printf("\n");
            }
        }
    } else if (xboxSlot >= 0) {
        std::printf("No DualSense connected; Xbox pad found in slot %d. Press 'x' to test Xbox pad, or any other key to exit: ", xboxSlot);
        std::fflush(stdout);
        const int c = _getch();
        std::printf("%c\n", (c >= 32 && c < 127) ? c : '?');
        if (c == 'x' || c == 'X') RunXboxTest(rep, xboxSlot);
    }

    // 6. Everything off at the end.
    if (g_ds.IsConnected()) {
        g_ds.SetState(MakeGoodbyeState());
        Sleep(25);
    }
    g_ds.Close();
    g_xi.StopAll();
    rep.Line("=== All effects off, clean goodbye sent ===");
    CoUninitialize();
    return 0;
}
