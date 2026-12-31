#include "../core/paths.h"
#include "../core/script.h"
#include "radio.h"
#include "big_waves.h"
#include <KnownFolders.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <spatialaudioclient.h>
#include <shlobj.h>
#include <wrl/client.h>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "uuid.lib")

namespace sound {
using Microsoft::WRL::ComPtr;
using ub::At;
using ub::paths::Path;

// ALC_SOFT_output_mode has no 7.1.4 token. Leave the channel count from
// sound.conf in effect only for that bed. Never force a second binaural mix.
enum Mode { Automatic, Spatial, Height, Mono=0x1500, Stereo=0x19AE, Hrtf=0x19B2,
            Quad=0x1503, Five=0x1504, Six=0x1505, Seven=0x1506, Any=0x19AD };
constexpr unsigned heightBed = AudioObjectType_FrontLeft | AudioObjectType_FrontRight |
    AudioObjectType_FrontCenter | AudioObjectType_LowFrequency | AudioObjectType_SideLeft |
    AudioObjectType_SideRight | AudioObjectType_BackLeft | AudioObjectType_BackRight |
    AudioObjectType_TopFrontLeft | AudioObjectType_TopFrontRight |
    AudioObjectType_TopBackLeft | AudioObjectType_TopBackRight;

Mode Choose(unsigned channels, unsigned form, unsigned mask, unsigned objects = 0) {
    // Spatial renderers can expose static beds even without dynamic objects.
    if ((mask & heightBed) == heightBed || objects) return Spatial;
    if (form == Headphones || form == Headset) return Hrtf;
    switch (channels) {
    case 1: return Mono;
    case 2: return Stereo;
    case 4: return Quad;
    case 6: return Five;
    case 7: return Six;
    case 8: return Seven;
    case 12: return Height;
    default: return Automatic;
    }
}

Mode Endpoint() {
    // Match the role used by OpenAL Soft's default WASAPI device.
    ComPtr<IMMDeviceEnumerator> devices;
    ComPtr<IMMDevice> endpoint;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&devices))) ||
        FAILED(devices->GetDefaultAudioEndpoint(eRender, eMultimedia, &endpoint))) return Automatic;
    ComPtr<ISpatialAudioClient> spatial;
    AudioObjectType mask{};
    UINT32 objects = 0;
    if (SUCCEEDED(endpoint->Activate(__uuidof(ISpatialAudioClient), CLSCTX_ALL, nullptr, &spatial))) {
        if (FAILED(spatial->GetNativeStaticObjectTypeMask(&mask))) mask = {};
        if (FAILED(spatial->GetMaxDynamicObjectCount(&objects))) objects = 0;
    }
    ComPtr<IPropertyStore> store;
    unsigned form = UnknownFormFactor;
    PROPVARIANT value{};
    if (SUCCEEDED(endpoint->OpenPropertyStore(STGM_READ, &store)) &&
        SUCCEEDED(store->GetValue(PKEY_AudioEndpoint_FormFactor, &value)) && value.vt == VT_UI4)
        form = value.ulVal;
    PropVariantClear(&value);
    ComPtr<IAudioClient> client;
    WAVEFORMATEX* format = nullptr;
    unsigned channels = 0;
    if (SUCCEEDED(endpoint->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client)) &&
        SUCCEEDED(client->GetMixFormat(&format))) {
        channels = format->nChannels;
        CoTaskMemFree(format);
    }
    return Choose(channels, form, mask, objects);
}
Mode DefaultMode() {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Mode mode = Endpoint();
    if (SUCCEEDED(hr)) CoUninitialize();
    return mode;
}

const char* configSource;
bool OwnConfig(Path& config) {
    configSource = "user ALSOFT_CONF takes priority";
    wchar_t env[2]{};
    if (GetEnvironmentVariableW(L"ALSOFT_CONF", env, 2) > 0) return false;
    configSource = "user alsoft.ini takes priority";
    Path path;
    if (ub::paths::Beside(path, nullptr, L"alsoft.ini") && GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES)
        return false;
    PWSTR roaming = nullptr;
    configSource = "library defaults (AppData unavailable)";
    if (FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, KF_FLAG_DONT_UNEXPAND, nullptr, &roaming)))
        return false;
    bool custom = _snwprintf_s(path, _TRUNCATE, L"%ls\\alsoft.ini", roaming) < 0 ||
                  GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
    CoTaskMemFree(roaming);
    if (custom) {
        configSource = "user alsoft.ini takes priority";
        return false;
    }
    configSource = "library defaults (sound.conf unavailable)";
    return ub::paths::Beside(config, ub::Self(), L"unbound\\sound.conf") &&
           GetFileAttributesW(config) != INVALID_FILE_ATTRIBUTES;
}

// Only the OpenAL ABI is used. Keep the library replaceable and unlinked.
using Device = void*;
using Context = void*;
using Bool = char;
struct Api {
    Device (*open)(const char*);
    Bool (*close)(Device);
    Context (*create)(Device, const int*);
    void (*destroy)(Context);
    Bool (*current)(Context);
    void (*get)(Device, int, int, int*);
    Bool (*has)(Device, const char*);
    Bool (*extension)(const char*);
    void (*enable)(int);
    void (*disable)(int);
    void (*source)(unsigned, int, int);
    Bool (*isSource)(unsigned);
    void (*sourceState)(unsigned, int, int*);
    void (*sourceStop)(unsigned);
    Bool (*reopen)(Device, const char*, const int*);
    void (*clock)(Device, int, int, long long*);
    using Event = void(*)(int, int, Device, int, const char*, void*);
    void (*callback)(Event, void*);
    Bool (*control)(int, const int*, Bool);
} al;
Device device;
Context context;
void* owner;
bool managed, leaked, holdSupported, holding;
unsigned disconnectTicks;
HANDLE timer;
DWORD shutdownWaitMs = 2000;
std::atomic_bool changed, stopping;
Mode (*queryMode)() = DefaultMode;

template<class T> T Proc(HMODULE library, const char* name) {
    auto address = GetProcAddress(library, name);
    T result;
    static_assert(sizeof result == sizeof address);
    memcpy(&result, &address, sizeof result);
    return result;
}
struct Attributes {
    // Output mode, max auxiliary sends, stereo sources. Use the endpoint rate.
    int values[7] = {0x19AC, Any, 0x20003, 4, 0x1011, 4, 0};
    explicit Attributes(Mode m) {
        if (m != Spatial && m != Height && m != Automatic) values[1] = m;
    }
};
int Get(int key) {
    int n = 0;
    al.get(device, key, 1, &n);
    return n;
}
void Report(Mode requested) {
    const int mode = Get(0x19AC);
    const char* layout = mode == Hrtf ? "headphones HRTF" : mode == Stereo ? "stereo" :
        mode == Mono ? "mono" : mode == Quad ? "quad" : mode == Five ? "5.1" :
        mode == Six ? "6.1" : mode == Seven ? "7.1" :
        requested == Spatial && mode == Any ? "Windows spatial 7.1.4 requested" :
        requested == Height && mode == Any ? "7.1.4" : "custom";
    long long ns = 0;
    if (al.clock && al.has(device, "ALC_SOFT_device_clock")) al.clock(device, 0x1601, 1, &ns);
    ub::Log("Sound: OpenAL Soft, %s, %d Hz, EFX %d sends, latency %.2f ms, %s", layout,
            Get(0x1007), Get(0x20003), double(ns)*1e-6, managed ? "automatic" : configSource);
}

constexpr int defaultChanged = 0x19D6;
void Event(int event, int type, Device, int, const char*, void*) {
    if (event == defaultChanged && type == 0x19D4) changed = true;
}
std::atomic_flag busy;
void StepFollow() {
    if (stopping.load(std::memory_order_acquire)) return;
    const bool notified = changed.exchange(false);
    const bool connected = Get(0x313) != 0;
    if (!notified && connected && disconnectTicks == 0) return;
    bool counted = false;
    if (!notified && disconnectTicks >= 8) {
        ++disconnectTicks;
        counted = true;
        if (((disconnectTicks - 8) % 4) != 0) return;
    }
    if (stopping.load(std::memory_order_acquire)) return;
    Mode mode = managed ? queryMode() : Automatic;
    if (stopping.load(std::memory_order_acquire)) return;
    Attributes attrs(mode);
    if (al.reopen(device, nullptr, attrs.values) && Get(0x313)) {
        disconnectTicks = 0;
        if (holdSupported && !holding) {
            al.disable(0x19AB);
            holding = true;
        }
        if (!stopping.load(std::memory_order_acquire)) Report(mode);
    } else {
        if (!counted) ++disconnectTicks;
        // The old output may still play while the new default refuses us.
        if (disconnectTicks >= 8 && holdSupported && holding && !Get(0x313)) {
            al.enable(0x19AB);
            holding = false;
            for (unsigned id = 1; id <= 256; ++id) {
                if (stopping.load(std::memory_order_acquire)) break;
                if (!al.isSource(id)) continue;
                int state = 0;
                al.sourceState(id, 0x1010, &state);
                if (state == 0x1012) al.sourceStop(id);
            }
        }
    }
}
void CALLBACK Follow(void*, BOOLEAN) {
    if (stopping.load(std::memory_order_acquire) || busy.test_and_set()) return;
    // No COM, device I/O or waiting in the input, rendering or notification callbacks.
    StepFollow();
    busy.clear();
}

bool Open(HMODULE library, Mode mode) {
    if (!library) return false;
    auto lookup = Proc<void*(*)(Device, const char*)>(library, "alcGetProcAddress");
    al.open = Proc<decltype(al.open)>(library, "alcOpenDevice");
    al.close = Proc<decltype(al.close)>(library, "alcCloseDevice");
    al.create = Proc<decltype(al.create)>(library, "alcCreateContext");
    al.destroy = Proc<decltype(al.destroy)>(library, "alcDestroyContext");
    al.current = Proc<decltype(al.current)>(library, "alcMakeContextCurrent");
    al.get = Proc<decltype(al.get)>(library, "alcGetIntegerv");
    al.has = Proc<decltype(al.has)>(library, "alcIsExtensionPresent");
    al.extension = Proc<decltype(al.extension)>(library, "alIsExtensionPresent");
    al.enable = Proc<decltype(al.enable)>(library, "alEnable");
    al.disable = Proc<decltype(al.disable)>(library, "alDisable");
    al.source = Proc<decltype(al.source)>(library, "alSourcei");
    al.isSource = Proc<decltype(al.isSource)>(library, "alIsSource");
    al.sourceState = Proc<decltype(al.sourceState)>(library, "alGetSourcei");
    al.sourceStop = Proc<decltype(al.sourceStop)>(library, "alSourceStop");
    if (!lookup || !al.open || !al.close || !al.create || !al.destroy || !al.current ||
        !al.get || !al.has || !al.extension || !al.enable || !al.disable || !al.source ||
        !al.isSource || !al.sourceState || !al.sourceStop) return false;
    device = al.open(nullptr);
    if (!device) return false;
    al.reopen = (decltype(al.reopen))lookup(device, "alcReopenDeviceSOFT");
    al.clock = (decltype(al.clock))lookup(device, "alcGetInteger64vSOFT");
    al.callback = (decltype(al.callback))lookup(nullptr, "alcEventCallbackSOFT");
    al.control = (decltype(al.control))lookup(nullptr, "alcEventControlSOFT");
    Attributes attrs(mode);
    if (al.reopen && al.callback && al.control && al.has(device, "ALC_EXT_EFX") && al.has(device, "ALC_SOFT_output_mode"))
        context = al.create(device, attrs.values);
    if (context && Get(0x20003) >= 2 && Get(0x313) && al.current(context)) {
        holdSupported = al.extension("AL_SOFTX_hold_on_disconnect") != 0;
        if (holdSupported) al.disable(0x19AB);
        holding = holdSupported;
        disconnectTicks = 0;
        return true;
    }
    if (context) al.destroy(context);
    al.close(device);
    device = context = nullptr;
    holdSupported = holding = false;
    disconnectTicks = 0;
    return false;
}

using Loader = HMODULE(*)(const wchar_t*);
Loader originalLoad = (Loader)0x10EE580;
HMODULE soft;
Mode selected;
bool (*loadOwnDll)(HMODULE& out, Mode& sel, bool& man) = nullptr;
HMODULE Load(const wchar_t* name) {
    if (soft || owner || timer || leaked) return originalLoad(name);
    if (loadOwnDll) {
        if (loadOwnDll(soft, selected, managed)) return soft;
        soft = nullptr;
        managed = false;
        return originalLoad(name);
    }
    Path dll, config;
    if (ub::paths::Beside(dll, ub::Self(), L"unbound\\OpenAL32.dll")) {
        selected = queryMode();
        managed = OwnConfig(config) && SetEnvironmentVariableW(L"ALSOFT_CONF", config);
        if (!managed) selected = Automatic;
        soft = LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        bool ok = Open(soft, selected);
        if (managed) SetEnvironmentVariableW(L"ALSOFT_CONF", nullptr);
        if (ok) return soft;
        if (soft) FreeLibrary(soft);
        soft = nullptr;
        managed = false;
    }
    ub::Log("Sound: OpenAL Soft unavailable or device/EFX failed, using original");
    return originalLoad(name);
}

// Transfer the checked device and context exactly once. UE binds its API a
// second time for EFX. It owns the handles and performs normal teardown.
Device TakeDevice(const char*) { return device; }
Context TakeContext(Device, const int*) { return context; }
void HookRadio(HMODULE);
uintptr_t validAddr = 0x200E444;
auto originalBind = (void(__thiscall*)(void*, int))0x10D7BB0;
void __fastcall Bind(void* self, void*, int extensions) {
    originalBind(self, extensions);
    if (!soft || leaked || (owner && self != owner) || (self && At<HMODULE>(self, 0x1C8) != soft)) return;
    auto& valid = ub::Global<int>(validAddr);
    if (!valid || !ub::HookSlot(0x200E320, 0, (uintptr_t)al.open, (void*)TakeDevice, nullptr, "sound device") ||
        !ub::HookSlot(0x200E33C, 0, (uintptr_t)al.create, (void*)TakeContext, nullptr, "sound context")) {
        al.current(nullptr);
        al.destroy(context);
        al.close(device);
        device = context = nullptr;
        holdSupported = holding = false;
        disconnectTicks = 0;
        FreeLibrary(soft);
        soft = nullptr;
        owner = nullptr;
        ub::Log("Sound: incompatible OpenAL bindings, using original");
        auto& library = At<HMODULE>(self, 0x1C8);
        library = originalLoad(L"OpenAL32.dll");
        valid = library != nullptr;
        if (valid) originalBind(self, extensions);
        return;
    }
    owner = self;
    stopping.store(false, std::memory_order_release);
    disconnectTicks = 0;
    // The engine allocates at most 64. Preserve custom budgets and disabled audio.
    auto& voices = At<int>(self, 0x40);
    if (voices == 32) voices = 64;
    Report(selected);
    HookRadio(soft);
    changed = false;
    al.callback(Event, nullptr);
    if (!al.control(1, &defaultChanged, 1))
        ub::Log("Sound: default output notifications unavailable");
    if (!timer && !CreateTimerQueueTimer(&timer, nullptr, Follow, nullptr, 250, 250, WT_EXECUTEDEFAULT))
        ub::Log("Sound: could not watch for output changes");
}

// UE's reverb fades can exceed AL_EFFECTSLOT_GAIN's [0, 1] range.
// Rejected updates leave the previous gain in effect and set AL_INVALID_VALUE.
float SlotGain(float gain) { return gain < 0 ? 0 : gain > 1 ? 1 : gain; }
void (*slotFloat)(unsigned, int, float);
void SlotFloat(unsigned slot, int key, float value) {
    slotFloat(slot, key, key == 2 ? SlotGain(value) : value);
}
void (*effectFloat)(unsigned, int, float);
void (*effectInt)(unsigned, int, int*);
void EffectFloat(unsigned effect, int key, float value) {
    // Parameter 7 is the second mid-band frequency on the equalizer, but
    // reflections gain on a reverb. Only the former has a 1-8 kHz range.
    if (key == 7 && (value < 1000 || value > 8000)) {
        int type = 0;
        effectInt(effect, 0x8001, &type);
        if (type == 12) value = value < 1000 ? 1000.f : 8000.f;
    }
    effectFloat(effect, key, value);
}
void EffectFunctions(HMODULE library) {
    auto lookup = Proc<void*(*)(const char*)>(library, "alGetProcAddress");
    if (!lookup) {
        slotFloat = effectFloat = nullptr;
        effectInt = nullptr;
        return;
    }
    slotFloat = (decltype(slotFloat))lookup("alAuxiliaryEffectSlotf");
    effectFloat = (decltype(effectFloat))lookup("alEffectf");
    effectInt = (decltype(effectInt))lookup("alGetEffecti");
}

void (*bufferData)(unsigned, int, const void*, int, int);
int (*getError)();
void (*getSourcei)(unsigned, int, int*);
void (*getSourcef)(unsigned, int, float*);
void (*bufferStorage)(unsigned, int, const void*, int, int, unsigned);
void* (*mapBuffer)(unsigned, int, int, unsigned);
void (*unmapBuffer)(unsigned);
bool radioAl, radioHooked, startingRadio, radioLayout;
void (*bufferStatic)(unsigned, int, void*, int, int);
void (*deleteBuffers)(int, const unsigned*);
BigWaves waves;
void* startingWave;                                          // the wave whose source is being started, else null
void* soundWaveClass;
void FreeWave(void* data) {                                   // GMalloc->Free, as the game would have done
    if (void* heap = ub::Global<void*>(0x2018708)) ((void(__thiscall*)(void*, void*))ub::VT(heap, 0xC))(heap, data);
}
void DeleteBuffers(int n, const unsigned* ids) {
    deleteBuffers(n, ids);
    if (getError) { if (const int e = getError()) { ub::Log("Sound: a buffer could not be deleted (%x)", e); return; } }
    for (int i = 0; ids && i < n; ++i) waves.Deleted(ids[i], ub::Now());
}
RadioVoice radioVoice;
unsigned radioBuffers[2];
double lastRadioPoll = -1.0;
void* audioComponentClass;
// A null block cancels queued audio on a pause, stop or source change.
bool (*radio)(const short*, unsigned, unsigned, unsigned, float, unsigned);
unsigned radioLine;
bool chatter, paused;
#ifndef UB_RELEASE
bool firstPoll, firstSend;
#endif
uintptr_t namesAddr = 0x204E7D8;
int dialogueRadioIndex = -1, dialogueAiIndex = -1;

struct Name { int index, number; };
struct Label { char text[64]; };

Label NameText(Name n) {
    Label l{};
    char* entry = (n.index >= 0 && n.index < ub::Global<int>(namesAddr + 4))
                      ? ub::Global<char**>(namesAddr)[n.index]
                      : nullptr;
    if (!entry) return {"?"};
    int len = 0;
    for (auto w = reinterpret_cast<const wchar_t*>(entry + 0x10); *w && len < 52; ++w)
        l.text[len++] = static_cast<char>(*w);
    if (n.number) sprintf_s(l.text + len, sizeof l.text - len, "_%d", n.number - 1);
    return l;
}

bool InGroup(const void* cue, int& index, const wchar_t* name) {
    const Name group = At<Name>(cue, 0x3C);
    if (group.number != 0 || group.index < 0) return false;
    if (index >= 0) return group.index == index;
    if (group.index >= ub::Global<int>(namesAddr + 4)) return false;
    char* entry = ub::Global<char**>(namesAddr)[group.index];
    if (!entry || _wcsicmp(reinterpret_cast<const wchar_t*>(entry + 0x10), name)) return false;
    index = group.index;
    return true;
}

bool IsPoliceRadio(const void* cue) {
    if (!InGroup(cue, dialogueAiIndex, L"DialogueAI")) return false;
    constexpr char prefix[] = "A_VO_AI_Radio";
    return !_strnicmp(NameText(At<Name>(cue, 0x2C)).text, prefix, sizeof prefix - 1);
}

void CancelRadio() {
    if (radioVoice.source && radio) radio(nullptr, 0, 0, 0, 0, radioLine);
}

// Controller only: the game's copy of a radio line is silent in the main mix while the pad plays it.
// AL_MAX_GAIN of that one source goes to 0 and back to 1. AL_GAIN keeps the game's value, so Post still
// reads the true loudness. OpenAL Soft 1.25.2 clamps the gain of the direct path and of every reverb send
// to [min(AL_MIN_GAIN, AL_MAX_GAIN), AL_MAX_GAIN], placed or not, mono or stereo (alu.cpp CalcNonAttnVoiceParams
// and CalcAttnVoiceParams). The game sets neither limit, so 1 is its own value.
constexpr float kChatter = .7f;                                // police calls stay below the voice that talks to Faith
constexpr int maxGain = 0x100E;
void (*sourcef)(unsigned, int, float);
int (*radioRoute)();     // Controller.RadioRoute: 0 not taken, 1 Both, 2 Controller only
unsigned quietSource;    // the source whose main copy is silent now
bool padTook, fellBack;  // the pad took the last block of this line; this line went back to the main mix

void Unmute() {
    if (!quietSource) return;
    if (sourcef && getError) {
        getError();
        sourcef(quietSource, maxGain, 1.f);
        getError();
    }
#ifndef UB_RELEASE
    ub::Log("radio %u: main mix again on source %u", radioLine, quietSource);
#endif
    quietSource = 0;
}
void Mute(unsigned source) {
    if (!source || quietSource == source || !sourcef || !getError) return;
    Unmute();
    getError();
    sourcef(source, maxGain, 0.f);
    if (!getError()) quietSource = source;
#ifndef UB_RELEASE
    ub::Log("radio %u: controller only, main mix silent on source %u: %d", radioLine, source, quietSource == source);
#endif
}
// Decide after every block. Silence the main copy only while the pad really takes this line.
void Route() {
    if (!quietSource && !radioVoice.source) return;
    const bool only = padTook && radioRoute && radioRoute() == 2;
    if (!only) {
        if (quietSource && radioVoice.source) fellBack = true; // stays in the main mix to the end of the line
        Unmute();
    } else if (radioVoice.source && !fellBack) {
        Mute(radioVoice.source);
    }
}

void EndRadio(bool cancel = true) {
    if (cancel) {
        CancelRadio();
        Unmute(); // the pad lost the rest of this line
    }
    radioBuffers[0] = radioBuffers[1] = 0;
    radioVoice.End();
}

bool SoundRadio() {
    return soft != nullptr && !leaked && radioHooked && radioLayout;
}

void BufferData(unsigned buffer, int format, const void* data, int size, int rate) {
    const unsigned ch = format == 0x1101 ? 1u : format == 0x1103 ? 2u : 0u;
    const bool activeStream = radioVoice.source != 0 && radioVoice.streaming &&
                              buffer != 0 && (buffer == radioBuffers[0] || buffer == radioBuffers[1]);
    if ((startingRadio || activeStream) && ch && data && size > 0 && rate > 0) {
        if (startingRadio && !radioVoice.source)
            radioVoice.Begin(1, ch, static_cast<unsigned>(rate), true, ub::Now());
        if (radioVoice.channels == ch && radioVoice.rate == unsigned(rate))
            radioVoice.Append(static_cast<const short*>(data), size_t(size) / (ch * sizeof(short)));
    }
    // A piece of music, decoded and about to be thrown away by the game: play it from where it is.
    if (ch == 2 && startingWave && !startingRadio && !activeStream && bufferStatic && deleteBuffers &&
        waves.Take(buffer, data, size, &At<WaveArray>(startingWave, 0xCC), [&] {
            getError();
            bufferStatic(buffer, format, const_cast<void*>(data), size, rate);
            return !getError();
        })) return;
    // The first upload inside Start can also be a cached, non-streaming
    // wave. Keep it readable for the next time the same line plays.
    if (!activeStream && ch && bufferStorage) {
        getError();
        bufferStorage(buffer, format, data, size, rate, 1u | 4u);
        if (!getError()) return;
    }
    bufferData(buffer, format, data, size, rate);
}

bool RadioFunctions(HMODULE library) {
    bufferData = nullptr;
    getError = nullptr;
    getSourcei = nullptr;
    getSourcef = nullptr;
    bufferStorage = nullptr;
    mapBuffer = nullptr;
    unmapBuffer = nullptr;
    sourcef = nullptr;
    bufferStatic = nullptr;
    radioAl = false;
    if (!library || !al.extension || !al.extension("AL_SOFTX_map_buffer")) return false;
    auto lookup = Proc<void*(*)(const char*)>(library, "alGetProcAddress");
    bufferData = Proc<decltype(bufferData)>(library, "alBufferData");
    getError = Proc<decltype(getError)>(library, "alGetError");
    getSourcei = Proc<decltype(getSourcei)>(library, "alGetSourcei");
    getSourcef = Proc<decltype(getSourcef)>(library, "alGetSourcef");
    if (!lookup || !bufferData || !getError || !getSourcei || !getSourcef) return false;
    bufferStorage = (decltype(bufferStorage))lookup("alBufferStorageSOFT");
    sourcef = Proc<decltype(sourcef)>(library, "alSourcef");
    mapBuffer = (decltype(mapBuffer))lookup("alMapBufferSOFT");
    unmapBuffer = (decltype(unmapBuffer))lookup("alUnmapBufferSOFT");
    radioAl = bufferStorage && mapBuffer && unmapBuffer;
    if (!radioAl) bufferStorage = nullptr, mapBuffer = nullptr, unmapBuffer = nullptr;
    if (radioAl && al.extension("AL_EXT_STATIC_BUFFER")) bufferStatic = (decltype(bufferStatic))lookup("alBufferDataStatic");
    return radioAl;
}

void HookRadio(HMODULE library) {
    RadioFunctions(library);
    radioHooked = radioAl &&
                  ub::HookSlot(0x200E360, 0, (uintptr_t)bufferData, (void*)BufferData, nullptr, "sound buffer");
    // Without news of the end of a buffer its memory could never be freed: then the game keeps its copy.
    auto remove = Proc<decltype(deleteBuffers)>(library, "alDeleteBuffers");
    deleteBuffers = remove;
    if (!radioHooked || !remove || !ub::HookSlot(0x200E368, 0, (uintptr_t)remove, (void*)DeleteBuffers, nullptr, "sound buffers")) bufferStatic = nullptr;
#ifndef UB_RELEASE
    ub::Log("radio: OpenAL map=%d buffer hook=%d", radioAl, radioHooked);
#endif
}

void __fastcall BindEffects(void* self, void*, int extensions) {
    originalBind(self, extensions);
    if (!soft || leaked || !owner || self != owner) return;
    HookRadio(soft);
    EffectFunctions(soft);
    if (slotFloat)
        ub::HookSlot(0x200E26C, 0, (uintptr_t)slotFloat, (void*)SlotFloat, nullptr, "sound reverb gain");
    if (effectFloat && effectInt)
        ub::HookSlot(0x200E2C4, 0, (uintptr_t)effectFloat, (void*)EffectFloat, nullptr, "sound equalizer");
}

void (__thiscall* shutdown)(void*);
void __fastcall Shutdown(void* self, void*) {
    const bool ours = soft && !leaked && (owner ? self == owner : (self && At<HMODULE>(self, 0x1C8) == soft));
    if (ours) {
        EndRadio();
        radioHooked = radioAl = startingRadio = false;
        stopping.store(true, std::memory_order_release);
        if (al.callback) al.callback(nullptr, nullptr);
        bool clean = true;
        if (timer) {
            HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (DeleteTimerQueueTimer(nullptr, timer, done)) {
                timer = nullptr;
            } else if (GetLastError() == ERROR_IO_PENDING && done) {
                timer = nullptr;
                DWORD index = 0;
                if (CoWaitForMultipleHandles(0, shutdownWaitMs, 1, &done, &index) != S_OK)
                    clean = false;
            } else {
                DeleteTimerQueueTimer(nullptr, timer, nullptr);
                timer = nullptr;
                clean = false;
            }
            if (done && clean) CloseHandle(done);
        }
        owner = nullptr;
        if (clean) {
            soft = nullptr;
            context = device = nullptr;
            stopping.store(false, std::memory_order_release);
            disconnectTicks = 0;
            holding = holdSupported = false;
        } else {
            leaked = true;
            if (self) {
                At<Device>(self, 0x1C0) = nullptr;
                At<Context>(self, 0x1C4) = nullptr;
                At<HMODULE>(self, 0x1C8) = nullptr;
            }
            ub::Log("Sound: output watcher did not stop in time, leaving library loaded");
        }
    }
    if (shutdown) shutdown(self);
    if (ours && !leaked) waves.All(FreeWave);                 // device and library are closed, nothing reads any more
}

// OpenAL normally leaves stereo beds unpositioned. Only override this for
// explicitly placed stereo waves. Restore AUTO when UE recycles a source.
int Spatialize(int channels, bool placed) { return channels == 2 && placed ? 1 : 2; }

bool Send(const short* pcm, unsigned frames, unsigned ch, unsigned r, float g) {
    const bool accepted = radio && radio(pcm, frames, ch, r, g, radioLine);
    padTook = accepted;
#ifndef UB_RELEASE
    if (firstSend) {
        ub::Log("radio %u: PCM frames=%u Hz=%u accepted=%d", radioLine, frames, r, accepted);
        firstSend = false;
    }
#endif
    return accepted;
}
// Inside Start, before the game plays the source: give the pad the first 60 ms now and decide from its answer
// whether the main copy is silent, so that nobody hears the first syllable twice or not at all.
void Prime() {
    float gain = 1.f, pitch = 1.f;
    getError();
    getSourcef(radioVoice.source, 0x100A, &gain);
    getSourcef(radioVoice.source, 0x1003, &pitch);
    if (getError()) return;
    gain = std::clamp(gain, 0.f, 1.f) * (chatter ? kChatter : 1.f);
    if (!(pitch >= .4f && pitch <= 2.f)) pitch = 1.f;
    if (!(gain > 0)) return;
    radioVoice.Step(ub::Now(), true, gain, Send, pitch);
    Route();
}
int (__thiscall* start)(void*, void*);
int __fastcall Start(void* self, void*, void* wave) {
    ub::slow::Scope step(ub::Shared().watch.game, "sound start");
    if (!soft) return start(self, wave);
    const unsigned reused = self ? At<unsigned>(self, 0x2C) : 0;
    if (quietSource && reused == quietSource) Unmute(); // before any other sound starts on it
    if (radioVoice.source && reused == radioVoice.source)
        EndRadio();

    bool wantRadio = false, police = false;
    if (radioHooked && radioLayout && wave) {
        void* component = At<void*>(wave, 0x08);
        if (component && !ub::IsA(component, audioComponentClass)) {
            radioLayout = false;
            ub::Log("SKIP radio: unknown voice layout");
        } else if (component) {
            auto cue = At<void*>(component, 0x58);
            const bool dialogue = cue && InGroup(cue, dialogueRadioIndex, L"DialogueRadio");
            police = cue && !dialogue && IsPoliceRadio(cue);
            if (dialogue || police) {
                // One speaker. Never interrupt the player's line for a police call.
                const int loop = At<int>(wave, 0x1C);
                const bool occupied = police && radioVoice.source && !chatter;
                wantRadio = !loop && radio && !occupied;
#ifndef UB_RELEASE
                ub::Log("radio: cue=%s group=%s placed=%d loop=%d action=%s",
                        NameText(At<Name>(cue, 0x2C)).text, NameText(At<Name>(cue, 0x3C)).text,
                        At<int>(wave, 0x3C), loop, !radio ? "no service" : loop ? "loop" : occupied ? "busy" : "capture");
#endif
            }
        }
    }

    if (wantRadio) {
        EndRadio();
        ++radioLine;
        chatter = police;
        paused = false;
        padTook = fellBack = false;
        startingRadio = true;
    }
    void* data = wave ? At<void*>(wave, 0x00) : nullptr;
    startingWave = data && soundWaveClass && ub::IsA(data, soundWaveClass) ? data : nullptr;
#ifndef UB_RELEASE
    const double began = ub::Now();
#endif
    const int ok = start(self, wave);
    startingWave = nullptr;
#ifndef UB_RELEASE
    if (const double took = ub::Now() - began; took > .0003) {                // a start that shows in the picture's time
        auto component = wave ? At<void*>(wave, 0x08) : nullptr;
        auto cue = component && ub::IsA(component, audioComponentClass) ? At<void*>(component, 0x58) : nullptr;
        auto b = self ? At<void*>(self, 0x34) : nullptr;
        ub::Log("sound: start took %.2f ms, cue=%s streaming=%d bytes=%d channels=%d Hz=%d", took * 1000,
                cue ? NameText(At<Name>(cue, 0x2C)).text : "?", b ? At<int>(b, 0x04) : -1, b ? At<int>(b, 0x28) : 0, b ? At<int>(b, 0x2C) : 0, b ? At<int>(b, 0x30) : 0);
    }
#endif
    startingRadio = false;
    if (!ok) {
        if (wantRadio) {
#ifndef UB_RELEASE
            ub::Log("radio %u: source init failed", radioLine);
#endif
            EndRadio();
        }
        return ok;
    }

    auto buffer = At<void*>(self, 0x34);
    const unsigned srcId = At<unsigned>(self, 0x2C);
    if (buffer) al.source(srcId, 0x1214, Spatialize(At<int>(buffer, 0x2C), At<int>(wave, 0x3C) != 0));
    if (!wantRadio) return ok;

    const bool streaming = buffer && At<int>(buffer, 0x04) != 0;
    const unsigned buf0 = buffer ? At<unsigned>(buffer, 0x08) : 0;
    const int bytes = buffer ? At<int>(buffer, 0x28) : 0;
    const unsigned ch = buffer ? At<unsigned>(buffer, 0x2C) : 0;
    const unsigned rate = buffer ? At<unsigned>(buffer, 0x30) : 0;
    const bool uploaded = radioVoice.source != 0;
    int error = 0;
    if (srcId && (ch == 1 || ch == 2) && rate >= 8000 && rate <= 96000) {
        if (uploaded && radioVoice.channels == ch && radioVoice.rate == rate) {
            radioVoice.source = srcId;
            radioVoice.streaming = streaming;
        } else {
            radioVoice.Begin(srcId, ch, rate, streaming, ub::Now());
        }
        if (streaming) {
            radioBuffers[0] = buf0;
            radioBuffers[1] = At<unsigned>(buffer, 0x0C);
        } else if (radioVoice.pcm.empty() && buf0 && bytes > 0 && mapBuffer && unmapBuffer) {
            getError(); // Other AL calls share the context's error flag.
            void* mapped = mapBuffer(buf0, 0, bytes, 1u | 4u);
            error = getError();
            if (mapped) {
                if (!error) radioVoice.Append(static_cast<const short*>(mapped), size_t(bytes) / (ch * sizeof(short)));
                unmapBuffer(buf0);
                getError();
            }
        }
    } else radioVoice.End();

#ifndef UB_RELEASE
    firstPoll = firstSend = true;
    ub::Log("radio %u: source=%u buffer=%u path=%s channels=%u Hz=%u frames=%u AL=%x",
            radioLine, srcId, buf0, streaming ? "stream" : uploaded ? "upload" : "map",
            ch, rate, ch ? unsigned(radioVoice.pcm.size() / ch) : 0, error);
#endif
    if (!radioVoice.source || (!streaming && radioVoice.pcm.empty())) EndRadio();
    else Prime();
    lastRadioPoll = -1.0;
    return ok;
}

bool soundEnabled = true;

void Ready() {
    if (!soundEnabled) return;
    radio = reinterpret_cast<decltype(radio)>(ub::Want("Controller.Radio"));
    radioRoute = reinterpret_cast<decltype(radioRoute)>(ub::Want("Controller.RadioRoute"));
    audioComponentClass = ub::FindObject("Class", "Engine.AudioComponent");
    soundWaveClass = ub::FindObject("Class", "Engine.SoundNodeWave");
    void* cueClass = ub::FindObject("Class", "Engine.SoundCue");
    radioLayout = audioComponentClass && cueClass &&
                  ub::FieldOffset(audioComponentClass, "SoundCue") == 0x58 &&
                  ub::FieldOffset(cueClass, "SoundGroup") == 0x3C;
    if (!radioLayout) ub::Log("SKIP radio: unknown voice layout");
#ifndef UB_RELEASE
    ub::Log("radio: layout=%d controller service=%d", radioLayout, radio != nullptr);
#endif
}

void Post(float) {
    waves.Step(ub::Now(), FreeWave);
    if (!radioVoice.source && !quietSource) return;
    const double now = ub::Now();
    if (lastRadioPoll >= 0.0 && now >= lastRadioPoll && now - lastRadioPoll < 0.005) return;
    lastRadioPoll = now;
    int state = 0x1014;
    if (!radioVoice.source) {
        // The pad plays the last 60 ms of a line whose main copy is silent. Keep it so until the source stops.
        getError();
        getSourcei(quietSource, 0x1010, &state);
        if (getError() || (state != 0x1012 && state != 0x1013)) Unmute();
        else Route();
        return;
    }
    getError();
    getSourcei(radioVoice.source, 0x1010, &state);
    const int error = getError();
    if (error || state == 0x1014) {
#ifndef UB_RELEASE
        ub::Log("radio %u: stopped state=%x AL=%x", radioLine, state, error);
#endif
        EndRadio();
        return;
    }
    float gain = 1.f, pitch = 1.f;
    getSourcef(radioVoice.source, 0x100A, &gain);
    getSourcef(radioVoice.source, 0x1003, &pitch);
    if (const int queryError = getError()) {
#ifndef UB_RELEASE
        ub::Log("radio %u: gain/pitch query failed AL=%x", radioLine, queryError);
#endif
        EndRadio();
        return;
    }
    gain = std::clamp(gain, 0.f, 1.f) * (chatter ? kChatter : 1.f);
    if (!(pitch >= .4f && pitch <= 2.f)) pitch = 1.f;
    const bool silent = state != 0x1012 || !(gain > 0);
    if (silent && !paused) {
        CancelRadio();
        radioVoice.DiscardLead();
    }
#ifndef UB_RELEASE
    if (firstPoll || paused != silent)
        ub::Log("radio %u: state=%x gain=%.4f pitch=%.3f", radioLine, state, gain, pitch);
    firstPoll = false;
    if (paused && !silent) firstSend = true;
#endif
    paused = silent;
    const bool keep = radioVoice.Step(now, state == 0x1012, gain,
        [&](const short* pcm, unsigned frames, unsigned ch, unsigned r, float g) {
            return !silent && Send(pcm, frames, ch, r, g);
        }, pitch);
    Route();
    if (!keep) EndRadio(false); // The speaker still has the last 60 ms to play.
}

bool Early() {
    if (!ub::Offer("Sound.Radio", (void*)SoundRadio)) return false;
    if (!ub::CfgBool("Sound", "Spatial", true)) {
        soundEnabled = false;
        ub::Log("Sound: original");
        return true;
    }
    soundEnabled = true;
    // Install the load redirect last. All earlier hooks pass through without it.
    return ub::HookFn(0x10D6E20, (void*)Shutdown, (void**)&shutdown,
                      "\x53\x56\x8B\xF1\x8B\x06\x8B\x90\x1C\x01\x00\x00", 12, "sound shutdown") &&
           ub::HookFn(0x10DB0E0, (void*)Start, (void**)&start,
                      "\x56\x8B\xF1\x8B\x46\x04\x57\x8B\x7C\x24\x0C", 11, "sound source") &&
           ub::PatchCall(0x10DBEBC, 0x10D7BB0, (void*)BindEffects, "sound effects") &&
           ub::PatchCall(0x10D95D0, 0x10D7BB0, (void*)Bind, "sound bindings") &&
           ub::PatchCall(0x10D95B5, 0x10EE580, (void*)Load, "sound library");
}
UB_MODULE(sound, "Sound", Early, Ready, nullptr, Post);
}
