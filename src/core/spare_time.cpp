// Time the game thread spends on nothing. docs/dev/PARALLEL_GAME.md has the measurements and what was looked at and left out.
//
//  1. HeldKeysOnly: every frame, between reading the input and using it, the game asks Windows for the state of each of its ~104 known keys, to
//     find keys that were released behind its back. It can only act on keys it holds as pressed, so only those are asked.
//  2. SoundRate: the sound update at the stock 62 Hz, at once when a sound starts or the game is paused or resumed.
#include "core.h"
#include <algorithm>
#include <cstring>

namespace spare {

// Same average rate for any frame rate above it, every frame below it. No turns are made up for after a long frame.
struct Beat {
    double next = 0;
    bool Due(double now, bool force) {
        if (!force && now + 1e-7 < next && next - now <= ub::kStockDt) return false;    // further ahead than one step: the clock is not ours
        next = force || next + ub::kStockDt < now ? now + ub::kStockDt : next + ub::kStockDt;    // what is left over counts for the next turn
        return true;
    }
};

} // namespace spare

namespace {
int g_every = 1000;                                                 // frames until the next line in the log, ten times as many each time
unsigned g_frames;

// ---- 1. FWindowsViewport::ProcessInput, the loop over all 256 keys at 0x41FBC0. EBX = viewport, EDX and [ESP+0Ch] = key, KeyStates at +7Ch.
// Without a pressed KeyStates entry both ways through the loop end without doing anything. ECX and ESI are loaded anew by the code we go back to.
uintptr_t g_askKey = 0x41FBC9, g_keysDone = 0x41FD48;
unsigned g_asked, g_loops;
__declspec(naked) void HeldKeys() {
    __asm {
    again:
        cmp dword ptr [ebx + edx * 4 + 7Ch], 0
        jne held
        add edx, 1
        cmp edx, 100h
        mov [esp + 0Ch], edx
        jb again
        add g_loops, 1
        jmp dword ptr [g_keysDone]
    held:
        add g_asked, 1
        mov ecx, [ebx + 54h]
        mov esi, [ecx + 98h]
        jmp dword ptr [g_askKey]
    }
}

// ---- 2. ALAudioDevice::Update (vtable slot 0x120). Fades, delays and finished sounds go by the time since the last update, which it measures itself.
// The one thing it counts in updates: a source that could not be heard for 60 of them is given up. That is one second again.
using SoundFn = void(__fastcall*)(void*, void*, int);
SoundFn oSound; spare::Beat g_sound; bool g_newSound; int g_running = -1; void* g_soundWorld; unsigned g_soundRuns, g_soundNew;
void __fastcall Sound(void* device, void* edx, int running) {
    void* world = ub::Global<void*>(0x1FFBCA4);
    const bool now = g_newSound || running != g_running || world != g_soundWorld;
    if (!g_sound.Due(ub::Now(), now)) return;
    g_soundNew += g_newSound; ++g_soundRuns; g_newSound = false; g_running = running; g_soundWorld = world;
    oSound(device, edx, running);
}
int __fastcall AddSound(void* list, void* edx, void** component) {  // started or started again
    g_newSound = true;
    return ((int(__fastcall*)(void*, void*, void**))0xB69000)(list, edx, component);
}

bool g_keysOn, g_soundOn;
bool Early() {
    if (ub::CfgBool("SpareTime", "HeldKeysOnly", true)) {
        uint8_t jump[9] = { 0xE9, 0, 0, 0, 0, 0x90, 0x90, 0x90, 0x90 };
        const uintptr_t rel = (uintptr_t)HeldKeys - (0x41FBC0 + 5); memcpy(jump + 1, &rel, sizeof rel);
        g_keysOn = ub::PatchBytes(0x41FBC0, jump, "\x8B\x4B\x54\x8B\xB1\x98\x00\x00\x00", 9, "held keys");
    }
    if (ub::CfgBool("SpareTime", "SoundRate", false)) {
        // Without both ways to start a sound it would come late, so they go first.
        g_soundOn = ub::PatchCall(0xB6A2F7, 0xB69000, (void*)AddSound, "sound started") && ub::PatchCall(0xB6A198, 0xB69000, (void*)AddSound, "sound added")
                 && ub::HookSlot(0x1CC32D8, 0x120, 0x10D6F30, (void*)Sound, (void**)&oSound, "sound rate");
    }
    ub::Log("spare time: held keys only %d, sound rate %d", g_keysOn, g_soundOn);
    return true;
}
void Count(float) {
    if (++g_frames < (unsigned)g_every) return;
    const float n = (float)g_frames;
    if (g_keysOn) ub::Log("spare time: %.1f of 256 keys not skipped per frame in %u frames (most of those are unknown to the game and cost nothing)", g_loops ? (float)g_asked / g_loops : 0, g_loops);
    if (g_soundOn) ub::Log("spare time: %u sound updates in %.0f frames, %u of them early for a new sound", g_soundRuns, n, g_soundNew);
    g_frames = g_asked = g_loops = g_soundRuns = g_soundNew = 0;
    if (g_every < 100000) g_every *= 10;
}
} // namespace
UB_MODULE(spareTime, "SpareTime", Early, nullptr, nullptr, Count);
