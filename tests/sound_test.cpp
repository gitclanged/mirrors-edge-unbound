// link: user32.lib
// Optional integration test. Run tests/sound_wave.py after test.bat with
// UNBOUND_OPENAL set. Use only the file backend, in a fresh child per mix.
#include "../src/sound/sound.cpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdarg>
#include <map>
#include <string>
#include <vector>

namespace {
double fakeNow = 1.0;
void* fakeAudioComponentClass = reinterpret_cast<void*>(0xA001);
void* fakeSoundCueClass = reinterpret_cast<void*>(0xA002);
bool (*fakeWantRadio)(const short*, unsigned, unsigned, unsigned, float, unsigned) = nullptr;
HMODULE fakeSelfModule = nullptr;
std::vector<std::string> logLines;
}

namespace ub {
HMODULE Self() { return fakeSelfModule; }
void Log(const char* fmt, ...) {
    char buf[512]{};
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof buf, fmt, args);
    va_end(args);
    logLines.emplace_back(buf);
    puts(buf);
}
double Now() { return fakeNow; }
void* Want(const char* name) {
    if (name && std::strcmp(name, "Controller.Radio") == 0) return reinterpret_cast<void*>(fakeWantRadio);
    return nullptr;
}
void* FindObject(const char* cls, const char* path) {
    if (!cls || !path || std::strcmp(cls, "Class") != 0) return nullptr;
    if (std::strcmp(path, "Engine.AudioComponent") == 0) return fakeAudioComponentClass;
    if (std::strcmp(path, "Engine.SoundCue") == 0) return fakeSoundCueClass;
    return nullptr;
}
int FieldOffset(void* s, const char* name) {
    if (s == fakeAudioComponentClass && std::strcmp(name, "SoundCue") == 0) return 0x58;
    if (s == fakeSoundCueClass && std::strcmp(name, "SoundGroup") == 0) return 0x3C;
    return -1;
}
bool IsA(const void* obj, const void* cls) {
    if (!obj || !cls) return false;
    return At<void*>(obj, 0x34) == cls;
}
}

void Wave(const wchar_t* dll, const wchar_t* config, sound::Mode mode) {
    using namespace sound;
    assert(SetEnvironmentVariableW(L"ALSOFT_DRIVERS", L"wave"));
    assert(SetEnvironmentVariableW(L"ALSOFT_CONF", config));
    HMODULE lib = LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    assert(lib);
    managed = true;
    assert(Open(lib, mode));
    assert(SetEnvironmentVariableW(L"ALSOFT_CONF", nullptr));
    assert(!GetEnvironmentVariableW(L"ALSOFT_CONF", nullptr, 0));
    Report(mode);
    assert(Get(0x19AC) == (mode == Spatial ? Any : mode));
    assert(Get(0x199A) == 1); // ALC_OUTPUT_LIMITER_SOFT, also for float output
    assert(al.callback && al.control && al.reopen);
    auto gen = Proc<void(*)(int, unsigned*)>(lib, "alGenSources");
    auto buffers = Proc<void(*)(int, unsigned*)>(lib, "alGenBuffers");
    auto data = Proc<void(*)(unsigned, int, const void*, int, int)>(lib, "alBufferData");
    auto position = Proc<void(*)(unsigned, int, float, float, float)>(lib, "alSource3f");
    auto play = Proc<void(*)(unsigned)>(lib, "alSourcePlay");
    auto error = Proc<int(*)()>(lib, "alGetError");
    auto effects = Proc<void(*)(int, unsigned*)>(lib, "alGenEffects");
    auto slots = Proc<void(*)(int, unsigned*)>(lib, "alGenAuxiliaryEffectSlots");
    auto effect = Proc<void(*)(unsigned, int, int)>(lib, "alEffecti");
    auto attach = Proc<void(*)(unsigned, int, int)>(lib, "alAuxiliaryEffectSloti");
    auto send = Proc<void(*)(unsigned, int, int, int, int)>(lib, "alSource3i");
    assert(gen && buffers && data && position && play && error && effects && slots && effect && attach && send);
    unsigned source[64], buffer, fx[2], slot[8];
    gen(64, source);
    buffers(1, &buffer);
    effects(2, fx);
    slots(8, slot);
    effect(fx[0], 0x8001, 1);
    effect(fx[1], 0x8001, 12);
    EffectFunctions(lib);
    auto read = Proc<void(*)(unsigned, int, float*)>(lib, "alGetEffectf");
    if (!read) read = (decltype(read))Proc<void*(*)(const char*)>(lib, "alGetProcAddress")("alGetEffectf");
    assert(slotFloat && effectInt && effectFloat && read);
    float value = 0;
    const float frequencies[] = {350.f, 2400.f, 12000.f};
    for (float hz : frequencies) {
        EffectFloat(fx[1], 7, hz);
        read(fx[1], 7, &value);
        assert(!error() && value == (hz == 350 ? 1000 : hz == 12000 ? 8000 : 2400));
    }
    EffectFloat(fx[0], 7, .25f);
    read(fx[0], 7, &value);
    assert(!error() && value == .25f);
    SlotFloat(slot[0], 2, 1.55f);
    assert(!error());
    attach(slot[0], 1, fx[0]);
    attach(slot[1], 1, fx[1]);
    short signal[2400];
    unsigned seed = 123;
    for (auto& s : signal) {
        seed = seed * 1664525 + 1013904223;
        s = short(int(seed >> 18) - 8192);
    }
    data(buffer, 0x1101, signal, sizeof signal, 48000);
    al.source(source[0], 0x1009, buffer);
    assert(!error());
    struct Point { float x,y,z; };
    const Point scene[] = {{-1,0,0},{1,0,0},{0,0,-1},{0,0,1},{0,1,0},{0,0,-1}};
    // The wave writer runs on a mixer thread. Scheduling stalls on a busy
    // builder must not cause a second play to cut the first burst short.
    assert(al.clock && al.has(device, "ALC_SOFT_device_clock"));
    auto waitForMix = [](int ms) {
        long long begin = 0, now = 0;
        al.clock(device, 0x1600, 1, &begin);
        do {
            Sleep(5);
            al.clock(device, 0x1600, 1, &now);
        } while (now - begin < ms * 1000000LL);
    };
    waitForMix(100);
    int n = 0;
    for (auto p : scene) {
        position(source[0], 0x1004, p.x, p.y, p.z);
        if (++n == 6) send(source[0], 0x20006, slot[0], 0, 0);
        play(source[0]);
        assert(!error());
        waitForMix(200);
    }
    waitForMix(450);
    // A seventh, deliberately excessive burst tests the float output limiter.
    auto playTogether = Proc<void(*)(int, const unsigned*)>(lib, "alSourcePlayv");
    assert(playTogether);
    for (unsigned i = 1; i < 64; ++i) {
        al.source(source[i], 0x1009, buffer);
        position(source[i], 0x1004, -1, 0, 0);
    }
    playTogether(63, source + 1);
    assert(!error());
    waitForMix(200);
    assert(al.current(nullptr));
    al.destroy(context);
    assert(al.close(device));
    FreeLibrary(lib);
}

namespace {

struct FakeBuffer {
    std::vector<unsigned char> bytes;
    bool immutable = false;
    bool mapped = false;
    unsigned flags = 0;
};

struct FakeAl {
    std::map<unsigned, FakeBuffer> buffers;
    int lastError = 0;
    bool failStorage = false;
    bool hasMapExt = true;
    unsigned bufferDataCalls = 0;
    unsigned bufferStorageCalls = 0;
    unsigned mapCalls = 0;
    unsigned unmapCalls = 0;
    int sourceState = 0x1012;
    float sourceGain = 0.8f;
} fakeAl;

void FakeSourcei(unsigned, int, int) {}
sound::Bool FakeExtension(const char* ext) {
    return (fakeAl.hasMapExt && ext && std::strcmp(ext, "AL_SOFTX_map_buffer") == 0) ? 1 : 0;
}
int FakeGetError() {
    int e = fakeAl.lastError;
    fakeAl.lastError = 0;
    return e;
}
void FakeBufferData(unsigned id, int, const void* data, int size, int) {
    ++fakeAl.bufferDataCalls;
    auto& b = fakeAl.buffers[id];
    b.immutable = false;
    const auto* p = static_cast<const unsigned char*>(data);
    b.bytes.assign(p, p + (size > 0 ? size : 0));
}
void FakeBufferStorage(unsigned id, int, const void* data, int size, int, unsigned flags) {
    ++fakeAl.bufferStorageCalls;
    if (fakeAl.failStorage) {
        fakeAl.lastError = 0xA004;
        return;
    }
    auto& b = fakeAl.buffers[id];
    b.immutable = true;
    b.flags = flags;
    const auto* p = static_cast<const unsigned char*>(data);
    b.bytes.assign(p, p + (size > 0 ? size : 0));
}
void* FakeMapBuffer(unsigned id, int offset, int length, unsigned access) {
    ++fakeAl.mapCalls;
    auto it = fakeAl.buffers.find(id);
    if (it == fakeAl.buffers.end() || !it->second.immutable || (access & (1u | 4u)) != (1u | 4u) ||
        offset < 0 || length <= 0 || static_cast<size_t>(offset + length) > it->second.bytes.size()) {
        fakeAl.lastError = 0xA003;
        return nullptr;
    }
    it->second.mapped = true;
    return it->second.bytes.data() + offset;
}
void FakeUnmapBuffer(unsigned id) {
    ++fakeAl.unmapCalls;
    auto it = fakeAl.buffers.find(id);
    if (it == fakeAl.buffers.end() || !it->second.mapped) {
        fakeAl.lastError = 0xA003;
        return;
    }
    it->second.mapped = false;
}
void FakeGetSourcei(unsigned, int pname, int* val) {
    if (pname == 0x1010 && val) *val = fakeAl.sourceState;
}
void FakeGetSourcef(unsigned, int pname, float* val) {
    if (pname == 0x100A && val) *val = fakeAl.sourceGain;
}

std::vector<short> receivedPcm;
unsigned cuts;
float lastReceivedGain = 0.0f;
unsigned lastReceivedRate = 0;
unsigned lastReceivedChannels = 0;

bool CollectRadio(const short* pcm, unsigned frames, unsigned ch, unsigned rate, float gain, unsigned) {
    if (!pcm) { ++cuts; return false; }
    lastReceivedGain = gain;
    lastReceivedRate = rate;
    lastReceivedChannels = ch;
    receivedPcm.insert(receivedPcm.end(), pcm, pcm + frames * ch);
    return true;
}

struct FakeNameEntry {
    char pad[0x10]{};
    wchar_t text[32]{};
};

struct FakeStartAction {
    void* attachBuffer = nullptr;
    unsigned streamBuf0 = 0;
    unsigned streamBuf1 = 0;
    const short* block0 = nullptr;
    const short* block1 = nullptr;
    int blockBytes = 0;
    int streamFormat = 0x1101;
    int streamRate = 44100;
} startAction;

int __fastcall FakeOrigStart(void* self, void*, void*) {
    if (startAction.attachBuffer) {
        ub::At<void*>(self, 0x34) = startAction.attachBuffer;
    }
    if (startAction.streamBuf0 && startAction.block0) {
        sound::BufferData(startAction.streamBuf0, startAction.streamFormat, startAction.block0,
                          startAction.blockBytes, startAction.streamRate);
    }
    if (startAction.streamBuf1 && startAction.block1) {
        sound::BufferData(startAction.streamBuf1, startAction.streamFormat, startAction.block1,
                          startAction.blockBytes, startAction.streamRate);
    }
    return 1;
}

void InstallFakeRadioAl(bool withExtension) {
    using namespace sound;
    soft = reinterpret_cast<HMODULE>(1);
    al.source = FakeSourcei;
    al.extension = FakeExtension;
    fakeAl.hasMapExt = withExtension;
    bufferData = FakeBufferData;
    getError = FakeGetError;
    getSourcei = FakeGetSourcei;
    getSourcef = FakeGetSourcef;
    if (withExtension && al.extension("AL_SOFTX_map_buffer")) {
        bufferStorage = FakeBufferStorage;
        mapBuffer = FakeMapBuffer;
        unmapBuffer = FakeUnmapBuffer;
        radioAl = true;
        radioHooked = true;
    } else {
        bufferStorage = nullptr;
        mapBuffer = nullptr;
        unmapBuffer = nullptr;
        radioAl = false;
        radioHooked = false;
    }
}

void TestRadioIntegration() {
    using namespace sound;

    // Fake UE FName table at namesAddr.
    FakeNameEntry nEffects{}, nRadio{}, nCueWhole{}, nCueStream{};
    wcscpy_s(nEffects.text, L"Effects");
    wcscpy_s(nRadio.text, L"dialogueradio"); // mixed case to verify case-insensitive match
    wcscpy_s(nCueWhole.text, L"VO_Merc_01");
    wcscpy_s(nCueStream.text, L"VO_Merc_Stream");
    FakeNameEntry ai{}, chatterCue{}, startCue{}, shout{};
    wcscpy_s(ai.text, L"DialogueAI");
    wcscpy_s(chatterCue.text, L"a_vo_ai_radioChatter_01");
    wcscpy_s(startCue.text, L"A_VO_AI_Radio_Start_1_Cue");
    wcscpy_s(shout.text, L"A_VO_AI1_SWAT_15_Cue");
    char* table[] = {
        reinterpret_cast<char*>(&nEffects),
        reinterpret_cast<char*>(&nRadio),
        reinterpret_cast<char*>(&nCueWhole),
        reinterpret_cast<char*>(&nCueStream),
        reinterpret_cast<char*>(&ai), reinterpret_cast<char*>(&chatterCue),
        reinterpret_cast<char*>(&startCue), reinterpret_cast<char*>(&shout),
    };
    struct {
        char** data;
        int count;
    } fakeNames{ table, int(_countof(table)) };
    namesAddr = reinterpret_cast<uintptr_t>(&fakeNames);
    dialogueRadioIndex = -1;

    // Mock start trampoline (32-bit __thiscall matches __fastcall with dummy edx).
    auto origStartPtr = &FakeOrigStart;
    std::memcpy(&start, &origStartPtr, sizeof(start));

    fakeWantRadio = CollectRadio;
    soundEnabled = true;
    Ready();
    assert(radioLayout);

    // Fake engine objects: SoundCue, AudioComponent, WaveInstance, Source, Buffer.
    unsigned char cueNormal[0x50]{}, cueRadioWhole[0x50]{}, cueRadioStream[0x50]{};
    ub::At<Name>(cueNormal, 0x2C) = {0, 0};
    ub::At<Name>(cueNormal, 0x3C) = {0, 0}; // Effects
    ub::At<Name>(cueRadioWhole, 0x2C) = {2, 0};
    ub::At<Name>(cueRadioWhole, 0x3C) = {1, 0}; // DialogueRadio
    ub::At<Name>(cueRadioStream, 0x2C) = {3, 0};
    ub::At<Name>(cueRadioStream, 0x3C) = {1, 0}; // DialogueRadio

    unsigned char compNormal[0x70]{}, compRadioWhole[0x70]{}, compRadioStream[0x70]{};
    ub::At<void*>(compNormal, 0x34) = fakeAudioComponentClass;
    ub::At<void*>(compNormal, 0x58) = cueNormal;
    ub::At<void*>(compRadioWhole, 0x34) = fakeAudioComponentClass;
    ub::At<void*>(compRadioWhole, 0x58) = cueRadioWhole;
    ub::At<void*>(compRadioStream, 0x34) = fakeAudioComponentClass;
    ub::At<void*>(compRadioStream, 0x58) = cueRadioStream;

    unsigned char waveNormal[0x50]{}, waveRadioWhole[0x50]{}, waveRadioLoop[0x50]{}, waveRadioStream[0x50]{};
    ub::At<void*>(waveNormal, 0x08) = compNormal;
    ub::At<void*>(waveRadioWhole, 0x08) = compRadioWhole;
    ub::At<void*>(waveRadioLoop, 0x08) = compRadioWhole;
    ub::At<int>(waveRadioLoop, 0x1C) = 1; // looping
    ub::At<void*>(waveRadioStream, 0x08) = compRadioStream;

    std::vector<short> wholeSamples(4410); // 100 ms @ 44.1 kHz
    for (size_t i = 0; i < wholeSamples.size(); ++i) wholeSamples[i] = static_cast<short>(i + 1);

    // 1) Missing extension: no radio service, BufferData uses alBufferData, Start stores nothing.
    fakeAl = {};
    InstallFakeRadioAl(false);
    assert(!SoundRadio());
    BufferData(10, 0x1101, wholeSamples.data(), static_cast<int>(wholeSamples.size() * 2), 44100);
    assert(fakeAl.bufferStorageCalls == 0 && fakeAl.bufferDataCalls == 1);

    unsigned char alBufWhole[0x40]{};
    ub::At<int>(alBufWhole, 0x04) = 0;
    ub::At<unsigned>(alBufWhole, 0x08) = 10;
    ub::At<int>(alBufWhole, 0x28) = static_cast<int>(wholeSamples.size() * 2);
    ub::At<unsigned>(alBufWhole, 0x2C) = 1;
    ub::At<unsigned>(alBufWhole, 0x30) = 44100;

    unsigned char srcObj[0x40]{};
    ub::At<unsigned>(srcObj, 0x2C) = 77;
    startAction = {};
    startAction.attachBuffer = alBufWhole;
    Start(srcObj, nullptr, waveRadioWhole);
    assert(radioVoice.source == 0 && radioVoice.pcm.empty());

    // 2) Extension present: b) BufferData uses alBufferStorageSOFT for 0x1101/0x1103, falls back on error, skips 8-bit.
    fakeAl = {};
    InstallFakeRadioAl(true);
    assert(SoundRadio());

    BufferData(11, 0x1101, wholeSamples.data(), static_cast<int>(wholeSamples.size() * 2), 44100);
    assert(fakeAl.bufferStorageCalls == 1 && fakeAl.bufferDataCalls == 0);
    assert(fakeAl.buffers[11].immutable && fakeAl.buffers[11].flags == (1u | 4u));
    assert(FakeGetError() == 0);

    // Error fallback on alBufferStorageSOFT leaves error state clean and calls alBufferData.
    fakeAl.failStorage = true;
    BufferData(12, 0x1103, wholeSamples.data(), static_cast<int>(wholeSamples.size() * 2), 44100);
    assert(fakeAl.bufferStorageCalls == 2 && fakeAl.bufferDataCalls == 1);
    assert(!fakeAl.buffers[12].immutable);
    assert(FakeGetError() == 0);
    fakeAl.failStorage = false;

    // Non-16-bit format goes straight to alBufferData.
    unsigned char eightBit[64]{};
    BufferData(13, 0x1100, eightBit, sizeof eightBit, 22050);
    assert(fakeAl.bufferStorageCalls == 2 && fakeAl.bufferDataCalls == 2);

    // 3) Normal voices (and looping radio voices) store nothing in RadioVoice.
    ub::At<unsigned>(alBufWhole, 0x08) = 11;
    receivedPcm.clear();
    Start(srcObj, nullptr, waveNormal);
    assert(radioVoice.source == 0 && radioVoice.pcm.empty() && radioVoice.pcm.capacity() == 0);
    Post(0.016f);
    assert(receivedPcm.empty());

    Start(srcObj, nullptr, waveRadioLoop);
    assert(radioVoice.source == 0 && radioVoice.pcm.empty());

    // 4) Whole voice playback (c & e): map/copy/unmap, 5 ms gate, volume clamping, complete delivery.
    fakeNow = 10.0;
    fakeAl.sourceState = 0x1012;
    fakeAl.sourceGain = 1.5f; // must clamp to 1.0
    const unsigned mapsBefore = fakeAl.mapCalls;
    Start(srcObj, nullptr, waveRadioWhole);
    assert(fakeAl.mapCalls == mapsBefore + 1 && fakeAl.unmapCalls == mapsBefore + 1);
    assert(!fakeAl.buffers[11].mapped);
    assert(radioVoice.source == 77 && radioVoice.pcm.size() == wholeSamples.size());
    assert(dialogueRadioIndex == 1); // cached index!

    Post(0.016f);
    assert(!receivedPcm.empty());
    assert(std::fabs(lastReceivedGain - 1.0f) < 1e-6f);
    const size_t afterFirst = receivedPcm.size();

    // Under 5 ms: throttled.
    fakeNow += 0.002;
    Post(0.002f);
    assert(receivedPcm.size() == afterFirst);

    // Advance until complete.
    fakeAl.sourceGain = 0.4f;
    for (int i = 0; i < 30 && radioVoice.source != 0; ++i) {
        fakeNow += 0.010;
        Post(0.010f);
    }
    assert(radioVoice.source == 0 && radioVoice.pcm.capacity() == 0);
    assert(receivedPcm == wholeSamples);
    assert(std::fabs(lastReceivedGain - 0.4f) < 1e-6f);

    // Fallback buffer (12, not immutable): map fails cleanly, error cleared, no crash.
    ub::At<unsigned>(alBufWhole, 0x08) = 12;
    Start(srcObj, nullptr, waveRadioWhole);
    assert(radioVoice.source == 0 && FakeGetError() == 0);

    // Lazy static upload happens inside Start. Its original PCM and the
    // next playback from the cached buffer must both be readable.
    ub::At<unsigned>(alBufWhole, 0x08) = 15;
    startAction.streamBuf0 = 15;
    startAction.block0 = wholeSamples.data();
    startAction.streamFormat = 0x1101;
    startAction.blockBytes = int(wholeSamples.size() * 2);
    startAction.streamRate = 44100;
    Start(srcObj, nullptr, waveRadioWhole);
    assert(!radioVoice.streaming && radioVoice.pcm == wholeSamples);
    startAction.streamBuf0 = 0;
    fakeAl.lastError = 0xA003;
    Start(srcObj, nullptr, waveRadioWhole);
    assert(radioVoice.pcm == wholeSamples && !FakeGetError());
    fakeAl.lastError = 0xA004;
    Post(.016f);
    assert(radioVoice.source == 77 && radioVoice.fed > 0);
    const unsigned previousCuts = cuts;
    fakeAl.sourceState = 0x1013;
    fakeNow += .01;
    Post(.01f);
    assert(cuts == previousCuts + 1 && radioVoice.fed == size_t(radioVoice.played));
    receivedPcm.clear();
    fakeNow += 2;
    Post(.01f);
    assert(cuts == previousCuts + 1 && receivedPcm.empty());
    fakeAl.sourceState = 0x1012;
    fakeNow += .01;
    Post(.01f);
    assert(!receivedPcm.empty() && receivedPcm.front() == wholeSamples.front());
    fakeAl.sourceGain = 0.f;
    fakeNow += .01;
    Post(.01f);
    assert(cuts == previousCuts + 2);
    fakeAl.sourceGain = .4f;

    // 5) Second voice on the same source ends the running radio voice immediately.
    ub::At<unsigned>(alBufWhole, 0x08) = 11;
    receivedPcm.clear();
    fakeNow = 20.0;
    Start(srcObj, nullptr, waveRadioWhole);
    assert(radioVoice.source == 77);
    Post(0.016f);
    const size_t partial = receivedPcm.size();
    assert(partial > 0 && partial < wholeSamples.size());

    Start(srcObj, nullptr, waveNormal); // reuses source 77!
    assert(radioVoice.source == 0 && radioVoice.pcm.capacity() == 0);
    fakeNow += 0.050;
    Post(0.050f);
    assert(receivedPcm.size() == partial);

    // 6) Streaming radio voice: initial two blocks inside Start + third block while playing + stop.
    std::vector<short> streamSamples(6000);
    for (size_t i = 0; i < streamSamples.size(); ++i) streamSamples[i] = static_cast<short>(1000 + i);
    unsigned char alBufStream[0x40]{};
    ub::At<int>(alBufStream, 0x04) = 1; // streaming
    ub::At<unsigned>(alBufStream, 0x08) = 201;
    ub::At<unsigned>(alBufStream, 0x0C) = 202;
    ub::At<int>(alBufStream, 0x28) = 4000;
    ub::At<unsigned>(alBufStream, 0x2C) = 1;
    ub::At<unsigned>(alBufStream, 0x30) = 20000;

    startAction = {};
    startAction.attachBuffer = alBufStream;
    startAction.streamBuf0 = 201;
    startAction.streamBuf1 = 202;
    startAction.block0 = streamSamples.data();
    startAction.block1 = streamSamples.data() + 2000;
    startAction.blockBytes = 4000; // 2000 frames each
    startAction.streamFormat = 0x1101;
    startAction.streamRate = 20000;

    receivedPcm.clear();
    fakeNow = 30.0;
    const unsigned storageBeforeStream = fakeAl.bufferStorageCalls;
    ub::At<unsigned>(srcObj, 0x2C) = 88;
    Start(srcObj, nullptr, waveRadioStream);
    assert(fakeAl.bufferStorageCalls == storageBeforeStream + 2); // May still be a static upload until Start returns.
    assert(radioVoice.source == 88 && radioVoice.streaming);

    for (int i = 0; i < 15; ++i) {
        fakeNow += 0.015;
        Post(0.015f);
    }
    // Feed third streaming block into buffer 201 while playing.
    BufferData(201, 0x1101, streamSamples.data() + 4000, 4000, 20000);
    for (int i = 0; i < 30; ++i) {
        fakeNow += 0.015;
        Post(0.015f);
    }
    assert(receivedPcm == streamSamples);

    // Source stops -> End.
    fakeAl.sourceState = 0x1014;
    fakeNow += 0.010;
    Post(0.010f);
    assert(radioVoice.source == 0 && radioVoice.pcm.capacity() == 0);

    // Only the named radio versions of DialogueAI qualify. A simultaneous
    // police call must not replace a player's voice on a different source.
    ub::At<Name>(cueNormal, 0x3C) = {4, 0};
    ub::At<Name>(cueNormal, 0x2C) = {7, 0};
    assert(!IsPoliceRadio(cueNormal));
    ub::At<Name>(cueNormal, 0x2C) = {6, 0};
    assert(IsPoliceRadio(cueNormal));
    ub::At<Name>(cueNormal, 0x2C) = {5, 0};
    assert(IsPoliceRadio(cueNormal));
    ub::At<Name>(cueNormal, 0x3C) = {0, 0};
    assert(!IsPoliceRadio(cueNormal));
    ub::At<Name>(cueNormal, 0x3C) = {4, 0};
    ub::At<int>(waveNormal, 0x3C) = 1;
    startAction = {};
    startAction.attachBuffer = alBufWhole;
    fakeAl.sourceState = 0x1012;
    fakeAl.sourceGain = .75f;
    Start(srcObj, nullptr, waveRadioWhole);
    ub::At<unsigned>(srcObj, 0x2C) = 99;
    Start(srcObj, nullptr, waveNormal);
    assert(radioVoice.source == 88 && !chatter);
    EndRadio();
    Start(srcObj, nullptr, waveNormal);
    assert(radioVoice.source == 99 && chatter);
    Post(.016f);
    assert(std::fabs(lastReceivedGain - .75f * kChatter) < .0001f);
    ub::At<unsigned>(srcObj, 0x2C) = 88;
    Start(srcObj, nullptr, waveRadioWhole);
    assert(radioVoice.source == 88 && !chatter);
    EndRadio();

    // Clean state for optional Wave() integration test.
    soft = nullptr;
    radioHooked = radioAl = false;
}

// ---- H5: Controller only. The main copy of a radio line is silent (AL_MAX_GAIN 0) only while the pad takes it.
std::map<unsigned, float> maxGainOf;  // what alSourcef(AL_MAX_GAIN) left on each source; missing = 1
unsigned gainWrites;                  // alSourcef(AL_GAIN) calls by us: there must be none
int fakeRoute = 2;                    // Controller.RadioRoute
bool padRefuses;
float MaxGain(unsigned source) { auto it = maxGainOf.find(source); return it == maxGainOf.end() ? 1.f : it->second; }
void FakeSourcef(unsigned source, int key, float value) {
    if (key == 0x100E) maxGainOf[source] = value;
    if (key == 0x100A) ++gainWrites;
}
int FakeRoute() { return fakeRoute; }
bool PadRadio(const short* pcm, unsigned frames, unsigned ch, unsigned rate, float gain, unsigned line) {
    if (pcm && padRefuses) return false;
    return CollectRadio(pcm, frames, ch, rate, gain, line);
}
float limitAtStart = -1; // AL_MAX_GAIN of the source at the moment the game's own start ran
int __fastcall LimitStart(void* self, void* edx, void* wave) {
    limitAtStart = MaxGain(ub::At<unsigned>(self, 0x2C));
    return FakeOrigStart(self, edx, wave);
}

void TestControllerOnly() {
    using namespace sound;
    FakeNameEntry nEffects{}, nRadio{}, nCue{}, nAi{}, nChatter{};
    wcscpy_s(nEffects.text, L"Effects");
    wcscpy_s(nRadio.text, L"DialogueRadio");
    wcscpy_s(nCue.text, L"VO_Merc_01");
    wcscpy_s(nAi.text, L"DialogueAI");
    wcscpy_s(nChatter.text, L"A_VO_AI_RadioChatter_01");
    char* table[] = { reinterpret_cast<char*>(&nEffects), reinterpret_cast<char*>(&nRadio), reinterpret_cast<char*>(&nCue),
                      reinterpret_cast<char*>(&nAi), reinterpret_cast<char*>(&nChatter) };
    struct { char** data; int count; } names{ table, int(_countof(table)) };
    namesAddr = reinterpret_cast<uintptr_t>(&names);
    dialogueRadioIndex = dialogueAiIndex = -1;
    auto startPtr = &LimitStart;
    std::memcpy(&start, &startPtr, sizeof start);

    unsigned char cueLine[0x50]{}, cuePolice[0x50]{}, cueOther[0x50]{};
    ub::At<Name>(cueLine, 0x2C) = {2, 0};
    ub::At<Name>(cueLine, 0x3C) = {1, 0};
    ub::At<Name>(cuePolice, 0x2C) = {4, 0};
    ub::At<Name>(cuePolice, 0x3C) = {3, 0};
    ub::At<Name>(cueOther, 0x2C) = {2, 0};
    ub::At<Name>(cueOther, 0x3C) = {0, 0};
    unsigned char compLine[0x70]{}, compPolice[0x70]{}, compOther[0x70]{};
    for (auto [comp, cue] : { std::pair{compLine, cueLine}, {compPolice, cuePolice}, {compOther, cueOther} }) {
        ub::At<void*>(comp, 0x34) = fakeAudioComponentClass;
        ub::At<void*>(comp, 0x58) = cue;
    }
    unsigned char waveLine[0x50]{}, wavePolice[0x50]{}, waveOther[0x50]{};
    ub::At<void*>(waveLine, 0x08) = compLine;
    ub::At<void*>(wavePolice, 0x08) = compPolice;
    ub::At<void*>(waveOther, 0x08) = compOther;
    ub::At<int>(waveLine, 0x3C) = 1; // placed: AL_MAX_GAIN works the same placed or not

    std::vector<short> pcm(22050); // half a second at 44.1 kHz
    for (size_t i = 0; i < pcm.size(); ++i) pcm[i] = short(1 + i % 3000);
    fakeAl = {};
    InstallFakeRadioAl(true);
    sourcef = FakeSourcef;
    radioLayout = true;
    radio = PadRadio;
    radioRoute = FakeRoute;
    BufferData(31, 0x1101, pcm.data(), int(pcm.size() * 2), 44100);
    unsigned char buffer[0x40]{};
    ub::At<unsigned>(buffer, 0x08) = 31;
    ub::At<int>(buffer, 0x28) = int(pcm.size() * 2);
    ub::At<unsigned>(buffer, 0x2C) = 1;
    ub::At<unsigned>(buffer, 0x30) = 44100;
    unsigned char source[0x40]{};
    startAction = {};
    startAction.attachBuffer = buffer;
    fakeAl.sourceState = 0x1012;
    fakeAl.sourceGain = .405f;
    auto begin = [&](unsigned id, void* wave) {
        ub::At<unsigned>(source, 0x2C) = id;
        receivedPcm.clear();
        return Start(source, nullptr, wave);
    };
    auto step = [&](double seconds) { fakeNow += seconds; Post(float(seconds)); };
    auto reset = [&] { EndRadio(); maxGainOf.clear(); fakeRoute = 2; padRefuses = false; fakeAl.sourceState = 0x1012; };
    fakeNow = 100;

    // The pad takes the line: silent in the main mix before the game plays it, AL_GAIN untouched, PCM delivered.
    begin(40, waveLine);
    assert(MaxGain(40) == 0.f && quietSource == 40 && !receivedPcm.empty() && gainWrites == 0);
    step(.016);
    assert(MaxGain(40) == 0.f && std::fabs(lastReceivedGain - .405f) < 1e-6f);
    // b) Another sound starts on the same source: the limit is back at 1 before the game's own start runs.
    begin(40, waveOther);
    assert(limitAtStart == 1.f && MaxGain(40) == 1.f && !quietSource);
    reset();

    // a) No pad, Xbox pad leading, pad gone, speaker off, volume 0 (route 0) and Both (route 1): always heard.
    for (int route : {0, 1}) {
        fakeRoute = route;
        begin(41, waveLine);
        for (int i = 0; i < 20; ++i) step(.01);
        assert(MaxGain(41) == 1.f && !quietSource);
        reset();
    }
    // a) A refused block: the main mix keeps the line.
    padRefuses = true;
    begin(42, waveLine);
    step(.01);
    assert(MaxGain(42) == 1.f && !quietSource);
    reset();
    // a) No route service (old controller module or input off), or no radio capture at all.
    radioRoute = nullptr;
    begin(43, waveLine);
    assert(MaxGain(43) == 1.f);
    radioRoute = FakeRoute;
    reset();
    radioHooked = false;
    begin(44, waveLine);
    assert(MaxGain(44) == 1.f && !radioVoice.source);
    radioHooked = true;
    reset();

    // a) The pad disappears in the middle: back in the main mix at the next poll (5 ms of game time),
    // and it stays there until the line ends even when the pad answers again.
    begin(45, waveLine);
    step(.01);
    assert(MaxGain(45) == 0.f);
    fakeRoute = 0;
    step(.006);
    assert(MaxGain(45) == 1.f && !quietSource && fellBack);
    fakeRoute = 2;
    step(.01);
    assert(MaxGain(45) == 1.f);
    reset();
    // a) A block refused in the middle (the worker dropped the pad): back at once.
    begin(46, waveLine);
    step(.01);
    assert(MaxGain(46) == 0.f);
    padRefuses = true;
    step(.03);
    assert(MaxGain(46) == 1.f);
    reset();

    // a) Busy: a police call while the player's line runs is never captured, so never silent.
    begin(47, waveLine);
    assert(MaxGain(47) == 0.f);
    begin(48, wavePolice);
    assert(MaxGain(48) == 1.f && radioVoice.source == 47 && MaxGain(47) == 0.f);
    reset();
    // d) Police chatter that the pad takes is silent in the main mix too (no doubled voice), below a call for Faith.
    begin(49, wavePolice);
    assert(MaxGain(49) == 0.f && chatter && std::fabs(lastReceivedGain - .405f * kChatter) < 1e-5f);
    // A call for Faith ends the chatter: its main copy is heard again, the new line is silent.
    begin(50, waveLine);
    assert(MaxGain(49) == 1.f && MaxGain(50) == 0.f);
    reset();

    // b) Live changes of the setting: Controller only -> Both or Off gives the main copy back at the next poll,
    // Both -> Controller only silences it while the pad plays.
    fakeRoute = 1;
    begin(51, waveLine);
    assert(MaxGain(51) == 1.f);
    fakeRoute = 2;
    step(.01);
    assert(MaxGain(51) == 0.f);
    fakeRoute = 1;
    step(.01);
    assert(MaxGain(51) == 1.f);
    reset();
    begin(52, waveLine);
    fakeRoute = 0;
    step(.01);
    assert(MaxGain(52) == 1.f);
    reset();

    // A pause keeps the main copy silent (nothing plays there anyway); a resume sends again.
    begin(53, waveLine);
    fakeAl.sourceState = 0x1013;
    step(.01);
    assert(MaxGain(53) == 0.f);
    fakeAl.sourceState = 0x1012;
    step(.01);
    assert(MaxGain(53) == 0.f && !receivedPcm.empty());
    // b) Stop or level change (the game stops every source): back at 1.
    fakeAl.sourceState = 0x1014;
    step(.01);
    assert(MaxGain(53) == 1.f && !quietSource && !radioVoice.source);
    reset();

    // The whole line was handed over: the main copy stays silent while the pad plays the last 60 ms,
    // then the stop gives it back. Also the source going back to its initial state.
    begin(54, waveLine);
    for (int i = 0; i < 80 && radioVoice.source; ++i) step(.01);
    assert(!radioVoice.source && quietSource == 54 && MaxGain(54) == 0.f && receivedPcm == pcm);
    step(.01);
    assert(MaxGain(54) == 0.f);
    fakeRoute = 0; // pad gone while its last 60 ms play
    step(.01);
    assert(MaxGain(54) == 1.f);
    fakeRoute = 2;
    begin(55, waveLine);
    for (int i = 0; i < 80 && radioVoice.source; ++i) step(.01);
    assert(quietSource == 55);
    fakeAl.sourceState = 0x1011;
    step(.01);
    assert(MaxGain(55) == 1.f && !quietSource);
    reset();

    // b) Shutdown ends the radio first: every limit back at 1 while the context still lives.
    begin(56, waveLine);
    for (int i = 0; i < 80 && radioVoice.source; ++i) step(.01);
    assert(quietSource == 56);
    EndRadio(); // the first thing Shutdown does for our device
    assert(MaxGain(56) == 1.f && !quietSource);
    begin(57, waveLine);
    assert(MaxGain(57) == 0.f);
    EndRadio();
    assert(MaxGain(57) == 1.f);
    assert(gainWrites == 0);
    reset();

    radioRoute = nullptr;
    sourcef = nullptr;
    radio = nullptr;
    soft = nullptr;
    radioHooked = radioAl = false;
}

// ---- R7 tests: owner lifecycle, STA/timeout Shutdown, disconnect >2s backoff, and OwnConfig/ALSOFT_CONF

struct LifecycleMock {
    int connected = 1;
    int reopenOk = 1;
    unsigned getCalls = 0;
    unsigned reopenCalls = 0;
    unsigned queryModeCalls = 0;
    unsigned enableCalls = 0;
    unsigned disableCalls = 0;
    int lastEnabled = 0;
    int lastDisabled = 0;
    std::map<unsigned, int> sources;
    std::map<unsigned, unsigned> stopCounts;
    unsigned totalStops = 0;
    unsigned origLoadCalls = 0;
    unsigned origBindCalls = 0;
    unsigned origShutdownCalls = 0;
    unsigned callbackNullCalls = 0;
    HANDLE callbackEntered = nullptr;
    HANDLE unblockCallback = nullptr;
    HWND staWindow = nullptr;
    bool staDelivered = false;
} lm;

void FakeAlcGet(sound::Device, int key, int, int* out) {
    ++lm.getCalls;
    if (!out) return;
    if (key == 0x313) *out = lm.connected;
    else if (key == 0x19AC) *out = sound::Stereo;
    else if (key == 0x1007) *out = 48000;
    else if (key == 0x20003) *out = 4;
    else *out = 0;
}
sound::Bool FakeAlcHas(sound::Device, const char*) { return 0; }
void FakeAlEnable(int cap) { ++lm.enableCalls; lm.lastEnabled = cap; }
void FakeAlDisable(int cap) { ++lm.disableCalls; lm.lastDisabled = cap; }
sound::Bool FakeAlIsSource(unsigned id) { return lm.sources.find(id) != lm.sources.end() ? 1 : 0; }
void FakeAlSourceState(unsigned id, int pname, int* val) {
    if (pname == 0x1010 && val) {
        auto it = lm.sources.find(id);
        *val = (it != lm.sources.end()) ? it->second : 0;
    }
}
void FakeAlSourceStop(unsigned id) {
    ++lm.totalStops;
    ++lm.stopCounts[id];
    auto it = lm.sources.find(id);
    if (it != lm.sources.end()) it->second = 0x1014;
}
sound::Bool FakeAlcReopen(sound::Device, const char*, const int*) {
    ++lm.reopenCalls;
    if (lm.callbackEntered) SetEvent(lm.callbackEntered);
    if (lm.staWindow) {
        // Synchronous cross-thread SendMessage simulates an STA COM call marshaled to the main thread.
        SendMessageW(lm.staWindow, WM_USER + 7, 0, 0);
    }
    if (lm.unblockCallback) WaitForSingleObject(lm.unblockCallback, 5000);
    if (lm.reopenOk) lm.connected = 1;
    return lm.reopenOk ? 1 : 0;
}
void FakeAlcCallback(sound::Api::Event fn, void*) {
    if (!fn) ++lm.callbackNullCalls;
}
sound::Bool FakeAlcControl(int, const int*, sound::Bool) { return 1; }
sound::Mode FakeQueryMode() {
    ++lm.queryModeCalls;
    return sound::Automatic; // e.g., 10-channel interface
}
HMODULE FakeOriginalLoad(const wchar_t*) {
    ++lm.origLoadCalls;
    return reinterpret_cast<HMODULE>(0x2222);
}
void __fastcall FakeOriginalBind(void*, void*, int) { ++lm.origBindCalls; }
void __fastcall FakeOrigShutdown(void*, void*) { ++lm.origShutdownCalls; }

LRESULT CALLBACK StaTestWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_USER + 7) {
        lm.staDelivered = true;
        return 1;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void SetupMockAlPointers() {
    using namespace sound;
    al.open = [](const char*) -> Device { return reinterpret_cast<Device>(0xD001); };
    al.create = [](Device, const int*) -> Context { return reinterpret_cast<Context>(0xC001); };
    al.current = [](Context) -> Bool { return 1; };
    al.destroy = [](Context) {};
    al.close = [](Device) -> Bool { return 1; };
    al.get = FakeAlcGet;
    al.has = FakeAlcHas;
    al.extension = FakeExtension;
    al.enable = FakeAlEnable;
    al.disable = FakeAlDisable;
    al.source = FakeSourcei;
    al.isSource = FakeAlIsSource;
    al.sourceState = FakeAlSourceState;
    al.sourceStop = FakeAlSourceStop;
    al.reopen = FakeAlcReopen;
    al.clock = nullptr;
    al.callback = FakeAlcCallback;
    al.control = FakeAlcControl;
}

void TestR7Repairs() {
    using namespace sound;

    // 1d) OwnConfig: empty ALSOFT_CONF must NOT block our sound.conf; non-empty ALSOFT_CONF wins;
    // unusual channel count (Automatic) still enables managed mode.
    wchar_t exePath[MAX_PATH]{};
    assert(GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0);
    // Point ub::Self() at the current test executable module and place a temporary unbound\sound.conf beside it.
    fakeSelfModule = GetModuleHandleW(nullptr);
    Path confDir{}, confFile{}, localIni{};
    assert(ub::paths::Beside(confDir, fakeSelfModule, L"unbound"));
    CreateDirectoryW(confDir, nullptr);
    assert(ub::paths::Beside(confFile, fakeSelfModule, L"unbound\\sound.conf"));
    const bool hadConf = GetFileAttributesW(confFile) != INVALID_FILE_ATTRIBUTES;
    if (!hadConf) {
        HANDLE h = CreateFileW(confFile, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        assert(h != INVALID_HANDLE_VALUE);
        CloseHandle(h);
    }
    // Check there is no user alsoft.ini interfering in AppData or beside exe; only assert true when clean.
    bool hasUserIni = ub::paths::Beside(localIni, nullptr, L"alsoft.ini") &&
                      GetFileAttributesW(localIni) != INVALID_FILE_ATTRIBUTES;
    PWSTR roaming = nullptr;
    if (!hasUserIni && SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, KF_FLAG_DONT_UNEXPAND, nullptr, &roaming))) {
        Path roamIni{};
        if (_snwprintf_s(roamIni, _TRUNCATE, L"%ls\\alsoft.ini", roaming) >= 0 &&
            GetFileAttributesW(roamIni) != INVALID_FILE_ATTRIBUTES) {
            hasUserIni = true;
        }
        CoTaskMemFree(roaming);
    }

    Path resolved{};
    assert(SetEnvironmentVariableW(L"ALSOFT_CONF", L"C:\\custom\\alsoft.ini"));
    assert(!OwnConfig(resolved));
    assert(std::strcmp(configSource, "user ALSOFT_CONF takes priority") == 0);

    // Empty ALSOFT_CONF="" must NOT block OwnConfig or report ALSOFT_CONF takes priority!
    assert(SetEnvironmentVariableW(L"ALSOFT_CONF", L""));
    const bool emptyRes = OwnConfig(resolved);
    assert(std::strcmp(configSource, "user ALSOFT_CONF takes priority") != 0);
    if (!hasUserIni) {
        assert(emptyRes);
    }
    SetEnvironmentVariableW(L"ALSOFT_CONF", nullptr);
    if (!hadConf) DeleteFileW(confFile);
    fakeSelfModule = nullptr;

    // 1c) Disconnect > ~2 s enables 0x19AB, backs off to 1 s (every 4 ticks), and re-disables 0x19AB on reopen;
    // also checks stopping flag before slow calls.
    lm = {};
    SetupMockAlPointers();
    device = reinterpret_cast<Device>(0xD001);
    context = reinterpret_cast<Context>(0xC001);
    managed = true;
    queryMode = FakeQueryMode;
    holdSupported = true;
    holding = true;
    disconnectTicks = 0;
    changed = false;
    stopping = false;

    // Connected and not notified: zero slow calls.
    lm.connected = 1;
    StepFollow();
    assert(lm.queryModeCalls == 0 && lm.reopenCalls == 0);

    // Short outage (1 s = 4 ticks): device recovers before 2 s, nothing is stopped.
    lm.sources[3] = 0x1012;  // playing
    lm.sources[17] = 0x1013; // paused
    lm.connected = 0;
    lm.reopenOk = 0;
    for (int t = 1; t <= 4; ++t) {
        StepFollow();
        assert(lm.totalStops == 0 && lm.enableCalls == 0 && holding);
    }
    lm.reopenOk = 1;
    StepFollow(); // recovers at 1.25 s
    assert(lm.connected == 1 && disconnectTicks == 0 && lm.totalStops == 0 && holding);

    // Reset counts for >2 s outage check.
    lm.reopenCalls = 0;
    lm.queryModeCalls = 0;
    lm.disableCalls = 0;

    // Disconnected for 8 ticks (2.0 s): retries each tick 1..8, enables 0x19AB on tick 8 and stops playing sources once.
    lm.connected = 0;
    lm.reopenOk = 0;
    for (int t = 1; t <= 7; ++t) {
        StepFollow();
        assert(lm.reopenCalls == static_cast<unsigned>(t));
        assert(lm.enableCalls == 0 && holding && lm.totalStops == 0);
    }
    StepFollow(); // tick 8 (2.0 s)
    assert(lm.reopenCalls == 8);
    assert(lm.enableCalls == 1 && lm.lastEnabled == 0x19AB && !holding);
    assert(lm.totalStops == 1 && lm.stopCounts[3] == 1 && lm.sources[3] == 0x1014);
    assert(lm.stopCounts[17] == 0 && lm.sources[17] == 0x1013); // paused left alone

    // Even if another source were somehow playing later in the same outage, do it only once per outage.
    lm.sources[9] = 0x1012;

    // Ticks 9, 10, 11 (2.25..2.75 s): backed off (no queryMode or reopen).
    for (int t = 9; t <= 11; ++t) {
        StepFollow();
        assert(lm.reopenCalls == 8 && lm.queryModeCalls == 8 && lm.totalStops == 1);
    }
    // Tick 12 (3.0 s): retries once at the 1-second mark; still same outage so no second source-stop sweep.
    StepFollow();
    assert(lm.reopenCalls == 9 && lm.queryModeCalls == 9 && lm.totalStops == 1);

    // Stopping flag prevents any slow call even when disconnected/notified.
    stopping = true;
    changed = true;
    StepFollow();
    assert(lm.reopenCalls == 9 && lm.queryModeCalls == 9);
    stopping = false;

    // Reconnect succeeds: turns hold back on (alDisable(0x19AB)) and resets backoff.
    lm.reopenOk = 1;
    changed = true;
    StepFollow();
    assert(lm.reopenCalls == 10 && lm.connected == 1);
    assert(lm.disableCalls == 1 && lm.lastDisabled == 0x19AB && holding && disconnectTicks == 0);

    // 1a) Second device start while first is alive uses originalLoad, leaves owner/timer/radio intact;
    // Bind, BindEffects and Shutdown ignore non-owner and end radio only when owner shuts down.
    lm = {};
    SetupMockAlPointers();
    originalLoad = FakeOriginalLoad;
    auto bindPtr = &FakeOriginalBind;
    std::memcpy(&originalBind, &bindPtr, sizeof originalBind);
    auto shutPtr = &FakeOrigShutdown;
    std::memcpy(&shutdown, &shutPtr, sizeof shutdown);
    int fakeValid = 1;
    validAddr = reinterpret_cast<uintptr_t>(&fakeValid);
    loadOwnDll = [](HMODULE& out, Mode& sel, bool& man) -> bool {
        out = reinterpret_cast<HMODULE>(0x1111);
        sel = Automatic; // unusual channel count still managed!
        man = true;
        device = reinterpret_cast<Device>(0xD001);
        context = reinterpret_cast<Context>(0xC001);
        return true;
    };

    soft = nullptr;
    owner = nullptr;
    timer = nullptr;
    leaked = false;

    HMODULE firstLib = Load(L"OpenAL32.dll");
    assert(firstLib == reinterpret_cast<HMODULE>(0x1111) && lm.origLoadCalls == 0 && managed);

    unsigned char dev1[0x200]{}, dev2[0x200]{};
    ub::At<int>(dev1, 0x40) = 32;
    ub::At<Device>(dev1, 0x1C0) = device;
    ub::At<Context>(dev1, 0x1C4) = context;
    ub::At<HMODULE>(dev1, 0x1C8) = firstLib;

    Bind(dev1, nullptr, 0);
    assert(owner == dev1 && ub::At<int>(dev1, 0x40) == 64 && timer != nullptr);
    const HANDLE firstTimer = timer;

    // Activate a radio voice on owner device.
    InstallFakeRadioAl(true);
    soft = firstLib;
    radioLayout = true;
    radioVoice.Begin(55, 1, 44100, true, 1.0);
    assert(SoundRadio() && radioVoice.source == 55);

    // Second start while first is alive -> loads original, does not touch owner, timer, or radio.
    HMODULE secondLib = Load(L"OpenAL32.dll");
    assert(secondLib == reinterpret_cast<HMODULE>(0x2222) && lm.origLoadCalls == 1);
    assert(soft == firstLib && owner == dev1 && timer == firstTimer);

    ub::At<int>(dev2, 0x40) = 32;
    ub::At<HMODULE>(dev2, 0x1C8) = secondLib;
    Bind(dev2, nullptr, 0);
    assert(ub::At<int>(dev2, 0x40) == 32); // untouched for non-owner
    BindEffects(dev2, nullptr, 0);
    Shutdown(dev2, nullptr);
    assert(owner == dev1 && soft == firstLib && timer == firstTimer);
    assert(radioVoice.source == 55 && SoundRadio()); // radio survived non-owner Shutdown!

    // 1b) STA COM/message pump during Shutdown wait: worker marshals SendMessage to STA main thread while Shutdown waits.
    HRESULT coHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    WNDCLASSW wc{};
    wc.lpfnWndProc = StaTestWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"UbSoundStaTestWnd";
    RegisterClassW(&wc);
    HWND hwnd = CreateWindowW(wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    assert(hwnd != nullptr);

    lm.callbackEntered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    lm.staWindow = hwnd;
    lm.connected = 0;
    lm.reopenOk = 1;
    changed = true;
    // Wait until the 250 ms timer enters FakeAlcReopen (which then blocks in SendMessageW to this STA thread!).
    assert(WaitForSingleObject(lm.callbackEntered, 2000) == WAIT_OBJECT_0);
    shutdownWaitMs = 2000;
    Shutdown(dev1, nullptr); // Must NOT deadlock: CoWaitForMultipleHandles dispatches SendMessageW!
    assert(lm.staDelivered);
    assert(owner == nullptr && soft == nullptr && timer == nullptr && !leaked);
    assert(radioVoice.source == 0 && !SoundRadio()); // radio ended when owner shut down

    CloseHandle(lm.callbackEntered);
    lm.callbackEntered = nullptr;
    lm.staWindow = nullptr;
    DestroyWindow(hwnd);

    // 1b) Timeout path: if callback hangs past limit, leave library/context/device loaded, log once, block future Load.
    HMODULE thirdLib = Load(L"OpenAL32.dll");
    assert(thirdLib == reinterpret_cast<HMODULE>(0x1111));
    unsigned char dev3[0x200]{};
    ub::At<Device>(dev3, 0x1C0) = device;
    ub::At<Context>(dev3, 0x1C4) = context;
    ub::At<HMODULE>(dev3, 0x1C8) = thirdLib;
    Bind(dev3, nullptr, 0);
    assert(owner == dev3 && timer != nullptr);

    lm.callbackEntered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    lm.unblockCallback = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    lm.connected = 0;
    lm.reopenOk = 0;
    // Allow Follow to enter FakeAlcReopen and hang on unblockCallback.
    stopping = false;
    changed = true;
    assert(WaitForSingleObject(lm.callbackEntered, 2000) == WAIT_OBJECT_0);

    logLines.clear();
    shutdownWaitMs = 40; // short timeout for unit test
    Shutdown(dev3, nullptr);
    assert(leaked);
    assert(soft == thirdLib && device != nullptr && context != nullptr);
    // dev3 handles were detached so UE's Teardown cannot FreeLibrary or close context/device under the hung callback.
    assert(ub::At<Device>(dev3, 0x1C0) == nullptr);
    assert(ub::At<Context>(dev3, 0x1C4) == nullptr);
    assert(ub::At<HMODULE>(dev3, 0x1C8) == nullptr);
    assert(!SoundRadio());
    assert(logLines.size() == 1 && logLines[0].find("leaving library loaded") != std::string::npos);

    // Subsequent Load while leaked must fall back to originalLoad.
    const unsigned origBefore = lm.origLoadCalls;
    assert(Load(L"OpenAL32.dll") == reinterpret_cast<HMODULE>(0x2222) && lm.origLoadCalls == origBefore + 1);

    // Unblock the worker thread cleanly before resetting test globals.
    SetEvent(lm.unblockCallback);
    Sleep(30);
    CloseHandle(lm.callbackEntered);
    CloseHandle(lm.unblockCallback);
    lm.callbackEntered = lm.unblockCallback = nullptr;
    if (SUCCEEDED(coHr)) CoUninitialize();

    // Restore clean state for optional Wave() integration test.
    loadOwnDll = nullptr;
    queryMode = DefaultMode;
    shutdownWaitMs = 2000;
    leaked = false;
    soft = nullptr;
    device = context = nullptr;
    owner = nullptr;
    stopping = false;
    holdSupported = holding = false;
    disconnectTicks = 0;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    using namespace sound;
    // The height bed takes precedence even on a stereo headset. A disabled
    // provider or a stereo-only object mask must not suppress headphone cues.
    assert(Choose(2, Headphones, heightBed) == Spatial);
    assert(Choose(8, Speakers, heightBed) == Spatial);
    assert(Choose(2, Headphones, 0, 12) == Spatial);
    assert(Choose(2, Headphones, 0) == Hrtf);
    assert(Choose(2, Headset, AudioObjectType_FrontLeft) == Hrtf);
    assert(Choose(2, Speakers, 0) == Stereo);
    assert(Choose(1, Speakers, 0) == Mono);
    assert(Choose(4, Speakers, 0) == Quad);
    assert(Choose(6, Speakers, 0) == Five);
    assert(Choose(7, Speakers, 0) == Six);
    assert(Choose(8, Speakers, 0) == Seven);
    assert(Choose(12, Speakers, 0) == Height);
    assert(Choose(0, UnknownFormFactor, 0) == Automatic);
    assert(Attributes(Spatial).values[1] == Any);
    assert(Attributes(Hrtf).values[1] == Hrtf);
    assert(Attributes(Seven).values[1] == Seven);
    assert(Attributes(Automatic).values[1] == Any);
    assert(Attributes(Spatial).values[3] >= 2);
    assert(Spatialize(2, true) == 1);
    assert(Spatialize(1, true) == 2);
    assert(Spatialize(2, false) == 2);
    assert(Spatialize(6, true) == 2);
    assert(SlotGain(-.1f) == 0);
    assert(SlotGain(.35f) == .35f);
    assert(SlotGain(1.55f) == 1);
    assert(!Open(nullptr, Automatic));
    TestRadioIntegration();
    TestControllerOnly();
    TestR7Repairs();
    if (argc == 4) Wave(argv[1], argv[2], Mode(_wtoi(argv[3])));
    puts("Sound routing, source reuse and missing library passed");
}
