#pragma once
#include <cstdint>

struct IDirect3DDevice9;
struct IDirect3DTexture9;

namespace ub {
// Borrowed until the callback returns. See docs/dev/TEMPORAL_AA.md, Contract.
struct TemporalInputs {
    std::uint32_t version = 1;
    std::uint32_t bytes = sizeof(TemporalInputs);
    IDirect3DDevice9* device = nullptr;
    IDirect3DTexture9* sceneColor = nullptr; // linear RGBA16F
    IDirect3DTexture9* depth = nullptr;      // R32F, forward, near 0, infinity 1
    IDirect3DTexture9* motion = nullptr;     // RG16F, previous - current, no jitter
    IDirect3DTexture9* reactive = nullptr;   // L8, red channel
    IDirect3DTexture9* composition = nullptr;// L8, red channel
    IDirect3DTexture9* output = nullptr;     // distinct RGBA16F, preserve alpha
    std::uint32_t renderWidth = 0, renderHeight = 0;
    std::uint32_t outputWidth = 0, outputHeight = 0;
    float jitterX = 0, jitterY = 0;        // render pixels, right and down
    float verticalFov = 0;                 // radians
    float nearPlane = 0;                   // game units
    float elapsedMs = 0;
    std::uint32_t reset = 1;
};
static_assert(sizeof(void*) != 4 || sizeof(TemporalInputs) == 76);

// Producer and consumer run on the same render thread.
inline thread_local unsigned temporalPhases = 16;
inline void (*temporalFailure)(const char*) = nullptr;

// Assign once during startup. Record work in this picture, before group 5.
// Only suppress the spatial pass for a completed temporal picture.
inline thread_local std::uint32_t temporalResolvedPresent = ~0u;
inline bool (*temporalResolve)(const TemporalInputs&) = nullptr;
inline void (*temporalOutputSize)(std::uint32_t renderWidth, std::uint32_t renderHeight,
                                  std::uint32_t& outputWidth, std::uint32_t& outputHeight) = nullptr;
} // namespace ub
