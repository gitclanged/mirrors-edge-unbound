#pragma once
#include "controller.h"
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <cfgmgr32.h>
#include <roapi.h>
#include <windows.gaming.input.h>
#include <wrl/client.h>
#include <atomic>
#include <type_traits>
#include <utility>

#pragma comment(lib, "cfgmgr32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "runtimeobject.lib")

namespace ub::controller {
using Microsoft::WRL::ComPtr;

inline GUID DeviceContainer(const wchar_t* path) {
    // DEVPKEY_Device_InstanceId and DEVPKEY_Device_ContainerId share the
    // property sets and IDs of their PKEY counterparts.
    const DEVPROPKEY instance{ PKEY_Device_InstanceId.fmtid, PKEY_Device_InstanceId.pid };
    const DEVPROPKEY container{ PKEY_Device_ContainerId.fmtid, PKEY_Device_ContainerId.pid };
    DEVPROPTYPE type{};
    wchar_t id[MAX_DEVICE_ID_LEN]{};
    ULONG size = sizeof id;
    DEVINST node{};
    GUID value{};
    if (CM_Get_Device_Interface_PropertyW(path, &instance, &type, reinterpret_cast<BYTE*>(id), &size, 0) != CR_SUCCESS ||
        type != DEVPROP_TYPE_STRING || CM_Locate_DevNodeW(&node, id, CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) return {};
    size = sizeof value;
    if (CM_Get_DevNode_PropertyW(node, &container, &type, reinterpret_cast<BYTE*>(&value), &size, 0) != CR_SUCCESS ||
        type != DEVPROP_TYPE_GUID) return {};
    return value;
}


// Radio volume: 100 % is 5 times the level of the first version (+14 dB), chosen by ear on a real pad. Every digital stage before the
// limiter may exceed full scale; only the limiter decides what reaches the pad.
constexpr float kRadioLevel = 5;
constexpr int kRadioVolumeMax = 200;
constexpr float kSpeakerCeiling = .89f;   // about -1 dB, room for the Opus coder of the wireless stream
constexpr float kHeadphoneCeiling = .5f;  // at the ear never more than half of full scale
constexpr float kHeadphoneShare = .25f;

// Peak limiter with 1.5 ms look-ahead. The gain for a sample is the box average, over the look-ahead, of the
// running minimum of the gain every sample needs. Each term of that average covers the sample, so no output
// can pass the ceiling and the gain never moves by a step. It returns within about 80 ms after a peak.
struct Limiter {
    static constexpr unsigned most = 384;
    float delay[most]{}, need[most]{}, hold[most]{};
    unsigned size{}, at{}, rate{}, pending{};
    float gain = 1, release{};
    void Reset() { *this = {}; }
    float Gain() const { return gain; }
    float Next(float x, float ceiling, unsigned sampleRate) {
        if (sampleRate != rate || !size) {
            Reset();
            rate = sampleRate;
            size = std::clamp(unsigned(sampleRate * .0015), 2u, most);
            release = 1 - std::exp(-1.f / (.08f * float(sampleRate)));
            std::fill(need, need + size, 1.f);
            std::fill(hold, hold + size, 1.f);
        }
        const float magnitude = std::fabs(x);
        need[at] = magnitude > ceiling ? ceiling / magnitude : 1.f;
        float least = 1;
        for (unsigned i = 0; i < size; ++i) least = std::min(least, need[i]);
        hold[at] = least;
        float sum = 0;
        for (unsigned i = 0; i < size; ++i) sum += hold[i];
        const float box = sum / float(size);
        gain = box < gain ? box : gain + (box - gain) * release;
        delay[at] = x;
        at = (at + 1) % size;
        const float out = delay[at] * gain; // the sample from size - 1 calls ago
        pending = x != 0 ? size - 1 : pending ? pending - 1 : 0; // calls until x has come out
        return std::clamp(out, -ceiling, ceiling); // never reached, see above; guards rounding only
    }
};

// One decoded radio producer, one audio consumer. The game's voice plays normally unless the sound module
// silences that one source while the pad takes it (Controller only).
// A small speaker needs an even voice: up to 8 dB more for quiet words, 3:1 above, then the level and the limiter.
class Radio {
    static constexpr unsigned capacity = 65536;
    struct Sample { float mono, gain; unsigned rate, line; };
    Sample samples[capacity];           // written before it is read
    std::atomic<unsigned> written{}, read{}, discard{};
    std::atomic<unsigned> tail{};
    unsigned noticed{}, playingLine{}, started{};
    double phase{};
    float peak{}, level = -1, ceiling = kSpeakerCeiling;
    Limiter limiter;
    void Restart() {
        phase = peak = 0;
        playingLine = started = 0;
        limiter.Reset();
        tail = 0;
    }
    float Target() const {
        const int percent = std::clamp(volume.load(std::memory_order_relaxed), 0, kRadioVolumeMax);
        return kRadioLevel * float(percent) / 100.f *
               (headphones.load(std::memory_order_relaxed) ? kHeadphoneShare : 1.f);
    }
public:
    __declspec(noinline) Radio() { volume = 100; }                      // run at start: MSVC would otherwise store the finished object, 1 MB, in the file
    std::atomic<bool> headphones{}; // at the ear a quarter is enough
    std::atomic<int> volume;        // percent, [Input] ControllerVolume
    bool Push(const short* pcm, unsigned frames, unsigned channels, unsigned rate, float gain, unsigned line = 1) {
        if (!pcm || !frames || frames > capacity || (channels != 1 && channels != 2) ||
            rate < 3200 || rate > 192000 || !(gain > 0.f && gain <= 1.f)) return false;
        const unsigned w = written.load();
        if (w - read.load() > capacity - frames) return false;
        const float scale = 1 / (32768.f * channels);
        for (unsigned i = 0; i < frames; ++i) {
            int value = pcm[i * channels];
            if (channels == 2) value += pcm[i * channels + 1];
            samples[(w + i) % capacity] = { scale * value, gain, rate, line };
        }
        written.store(w + frames);
        return true;
    }
    // Producer marks a cut. Only the consumer may move the read cursor.
    void Discard() { discard.store(written.load()); }
    void Clear() {
        noticed = discard.load();
        read.store(written.load());
        Restart();
    }
    unsigned TakeStart() { return std::exchange(started, 0u); }
    bool Empty() const { return read.load() == written.load() && !tail.load(std::memory_order_relaxed); }
    float Next(unsigned rate) {
        unsigned r = read.load(std::memory_order_relaxed);
        const unsigned w = written.load();
        const unsigned cut = discard.load();
        if (cut != noticed && cut - r <= w - r) {
            read.store(r = noticed = cut);
            Restart();
        }
        // Changes of the volume or the headphones glide over about 20 ms instead of jumping.
        const float target = Target();
        if (level < 0) level = target;
        level += (target - level) * std::min(1.f, 50.f / float(rate));
        const float wanted = headphones.load(std::memory_order_relaxed) ? kHeadphoneCeiling : kSpeakerCeiling;
        ceiling = wanted < ceiling ? wanted : ceiling + (wanted - ceiling) * std::min(1.f, 50.f / float(rate)); // ears first
        const unsigned available = w - r;
        if (!available) {
            if (!tail.load(std::memory_order_relaxed)) return 0;
            const float out = limiter.Next(0, ceiling, rate); // let the last 1.5 ms out
            tail = limiter.pending;
            return out;
        }
        const Sample& s = samples[r % capacity];
        if (s.line != playingLine) started = playingLine = s.line;
        float value = s.mono;
        if (available > 1) value += float(phase) * (samples[(r + 1) % capacity].mono - value);
        phase += double(s.rate) / rate;
        const unsigned used = std::min(unsigned(phase), available);
        phase = used == available ? 0 : phase - used;
        if (used) read.store(r + used);
        // Rises at once and falls within .15 s, so that no sample gets past it. 3:1 above .2.
        peak = std::max(std::fabs(value), peak - peak / (.15f * rate));
        const float even = value * (peak > .2f ? .855f * std::cbrt(peak) / peak : 2.5f);
        const float out = limiter.Next(s.gain * level * even, ceiling, rate);
        tail = limiter.pending;
        return out;
    }
    float LimiterGain() const { return limiter.Gain(); }
};

template<class Sample>
inline void FillAudio(Sample* out, unsigned frames, unsigned rate, double start, const Frame& state,
                      uint32_t base, Radio* radio) {
    auto encode = [](float v) {
        if constexpr (std::is_same_v<Sample, float>) return v;
        else return short(v * 32767);
    };
    for (unsigned i = 0; i < frames; ++i, out += 4) {
        const auto v = Audio(state, start + double(i) / rate, base);
        out[0] = out[1] = encode(radio ? radio->Next(rate) : 0.f);
        out[2] = encode(v.left);
        out[3] = encode(v.right);
    }
}

struct Cable {
    ComPtr<IAudioClient> client;
    ComPtr<IAudioRenderClient> render;
    bool floating{}, started{};
    unsigned rate{}, capacity{};
    void Close() {
        if (started) client->Stop();
        started = false;
        render.Reset();
        client.Reset();
    }
    static bool Matches(IMMDevice* endpoint, const GUID& container) {
        ComPtr<IPropertyStore> properties;
        if (FAILED(endpoint->OpenPropertyStore(STGM_READ, &properties))) return false;
        PROPVARIANT v{};
        const bool match = SUCCEEDED(properties->GetValue(PKEY_Device_ContainerId, &v)) &&
                           v.vt == VT_CLSID && v.puuid && *v.puuid == container;
        PropVariantClear(&v);
        return match;
    }
    bool Open(const GUID& container) {
        if (container == GUID_NULL) return false;
        ComPtr<IMMDeviceEnumerator> devices;
        ComPtr<IMMDeviceCollection> endpoints;
        UINT count{};
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))) ||
            FAILED(devices->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &endpoints)) ||
            FAILED(endpoints->GetCount(&count))) return false;
        for (unsigned i = 0; i < count; ++i) {
            ComPtr<IMMDevice> endpoint;
            ComPtr<IAudioClient> candidate;
            WAVEFORMATEX* mix{};
            if (FAILED(endpoints->Item(i, &endpoint)) || !Matches(endpoint.Get(), container) ||
                FAILED(endpoint->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &candidate)) ||
                FAILED(candidate->GetMixFormat(&mix)) || !mix) continue;
            const auto* ext = reinterpret_cast<WAVEFORMATEXTENSIBLE*>(mix);
            const bool extended = mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
                                  mix->cbSize >= sizeof(*ext) - sizeof(*mix);
            floating = mix->wBitsPerSample == 32 && (mix->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
                        (extended && ext->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT));
            const bool pcm = mix->wBitsPerSample == 16 && (mix->wFormatTag == WAVE_FORMAT_PCM ||
                             (extended && ext->SubFormat == KSDATAFORMAT_SUBTYPE_PCM));
            rate = mix->nSamplesPerSec;
            bool ok = mix->nChannels == 4 && rate >= 32000 && rate <= 192000 &&
                      mix->nBlockAlign == (floating ? 16 : 8) && (pcm || floating) &&
                      SUCCEEDED(candidate->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 250000, 0, mix, nullptr));
            CoTaskMemFree(mix);
            if (ok && SUCCEEDED(candidate->GetBufferSize(&capacity)) && capacity &&
                SUCCEEDED(candidate->GetService(IID_PPV_ARGS(&render)))) {
                client = candidate;
                return true;
            }
        }
        return false;
    }
    bool Pump(const Frame& frame, double now, uint32_t base, Radio* radio) {
        unsigned queued{};
        if (FAILED(client->GetCurrentPadding(&queued))) return false;
        if (queued >= capacity) return true;
        const unsigned count = capacity - queued;
        BYTE* data{};
        if (FAILED(render->GetBuffer(count, &data))) return false;
        // Render the elapsed interval. Starting a buffer in the future
        // would skip an entire 20 ms footstep in a 25 ms shared buffer.
        if (!started || std::fabs(cursor - now) > .1) cursor = now - double(count) / rate;
        if (floating) FillAudio(reinterpret_cast<float*>(data), count, rate, cursor, frame, base, radio);
        else FillAudio(reinterpret_cast<short*>(data), count, rate, cursor, frame, base, radio);
        cursor += double(count) / rate;
        if (FAILED(render->ReleaseBuffer(count, 0))) return false;
        if (!started) started = SUCCEEDED(client->Start());
        return started;
    }
    double cursor{};
};

namespace wgi = ABI::Windows::Gaming::Input;
struct Xbox {
    ComPtr<wgi::IGamepadStatics> api;
    ComPtr<wgi::IGamepad> pad;
    wgi::GamepadVibration last{};

    void Close() {
        if (pad) pad->put_Vibration({});
        last = {};
        pad.Reset();
    }
    bool Open() {
        if (!api) {
            HSTRING name{};
            const auto& id = RuntimeClass_Windows_Gaming_Input_Gamepad;
            if (FAILED(WindowsCreateString(id, _countof(id) - 1, &name))) return false;
            HRESULT hr = RoGetActivationFactory(name, IID_PPV_ARGS(&api));
            WindowsDeleteString(name);
            if (FAILED(hr)) return false;
        }
        // XInput supplies a unique physical Microsoft slot. Do not guess at
        // the correspondence when more than one WGI controller is visible.
        ComPtr<ABI::Windows::Foundation::Collections::IVectorView<wgi::Gamepad*>> view;
        unsigned n{};
        return SUCCEEDED(api->get_Gamepads(&view)) && view && SUCCEEDED(view->get_Size(&n)) &&
               n == 1 && SUCCEEDED(view->GetAt(0, &pad)) && pad;
    }
    bool Send(const Mix& m, uint32_t base) {
        wgi::GamepadVibration v{};
        v.LeftMotor = double(base & 65535) / 65535;
        v.RightMotor = double(base >> 16) / 65535;
        v.LeftTrigger = m.leftTrigger;
        v.RightTrigger = m.rightTrigger;
        if (std::memcmp(&last, &v, sizeof v) == 0) return true;
        if (FAILED(pad->put_Vibration(v))) return false;
        last = v;
        return true;
    }
};
} // namespace ub::controller
