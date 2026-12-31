#pragma once
#include "viewport.h"
#include "slow_frames.h"
#include <atomic>
#include <cstdint>
#include <windows.h>

struct IDirect3DDevice9;
struct IDirect3DSurface9;
namespace pace { struct Picture; }

namespace ub {
namespace city {
// One snapshot for the menu. Only the preparation worker parses output.
struct Progress {
    enum Phase { Idle, Starting, Preparing, Current, Ready, Missing, Disk, Failed, Busy, Refused } phase = Idle;
    uint16_t current = 0, total = 0;
    bool operator==(const Progress&) const = default;
    const wchar_t* Text(wchar_t (&buf)[96]) const;  // city_status.h
};
static_assert(std::atomic<Progress>::is_always_lock_free);
}

// Exactly one instance owned by the core. Use direct storage while linked
// together. Only this accessor needs a pointer when a part becomes a DLL.
struct SharedState {
    HANDLE threadStarted{};                         // set on DLL_THREAD_ATTACH
    std::atomic<DWORD> frontCame{}, frontLeft{};    // GetTickCount, zero until observed by Smooth
    const void* paceTimes{};
    float shownFov{};                               // the picture's horizontal angle in degrees when it differs from the game's own, else 0
    bool vsync{};
    unsigned presents{}, cityMirrorFrame = ~0u;     // render thread only
    double glideClock{};                            // game seconds, advanced by Glide
    std::atomic<float> pictureDelta{};              // zero selects live WorldInfo outside fixed steps
    std::atomic<city::Progress> cityProgress{};
    std::atomic<bool> citySaved{};                  // startup and successful saves only
    // Providers install these in Early, before the first device can be created.
    void (*newDevice)(IDirect3DDevice9*){};
    bool (*wantsShots)(){};
    bool (*wantsCounter)(){};
    void (*saveShot)(IDirect3DDevice9*, IDirect3DSurface9*){};
    void (*drawCounter)(IDirect3DDevice9*, IDirect3DSurface9*){};
    void (*onPresent)(IDirect3DDevice9*, bool after){};

    volatile LONG active = -1;                       // slot that drives the player
    volatile LONG padLast{}, unplug{};               // prompt signals from XInput
    viewport::InputKey_t originalKey{};
    viewport::InputAxis_t originalAxis{};

    slow::Costs frameCosts{};                       // game thread, cleared at the next tick
    slow::PresentTimes presentTimes{};
    slow::Watch watch{};
    std::atomic<unsigned> visibilityUs{};             // render thread
    std::atomic<unsigned> particleUs{};               // PhysX emitter updates
    std::atomic<unsigned> collisionUs{};             // effects workers

    // Test hooks and observations. Empty slots have no consumer.
    double fixedStep{};
    bool blockInput{}, padPlays{}, inStep{};           // padPlays: a script holds the simulated pad, only its events pass
#ifdef UB_RELEASE
    static constexpr bool traceSteps = false, captureCharacters = false;
#else
    bool traceSteps{}, captureCharacters{};
#endif
    bool (*testPad)(void*){};
    void (*mouseTaken)(long){};
    void (*onWorldPicture)(float stamp, bool turned){};
    void (*onPicture)(const pace::Picture&){};
    float physicsStart{}, physicsWait{};
    int smallPictures = 1;
    void (*onEffect)(int kind, bool end){};
    void (*shadowWatch)(void*, void*, unsigned){};
    double shadowSpent[2]{};
};
extern SharedState g_shared;
inline SharedState& Shared() { return g_shared; }
inline bool Blocked(int pad) { return g_shared.blockInput && !(pad && g_shared.padPlays); }
} // namespace ub
