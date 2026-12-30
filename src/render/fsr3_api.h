#pragma once

#include <cstdint>
#include <d3d9.h>

// Private, local x86 ABI. All texture references are borrowed for Resolve only.
// Pixel axes are right and down. Motion is unjittered previous - current.
// Capability-only query. Does not create an upscaler or allocate any targets.
MIDL_INTERFACE("ce0ed143-255c-42fb-ae64-6e64f9c9108a")
IUbFsrSupport : public IUnknown {};

constexpr uint32_t UbFsrVersion = 1;
struct UbFsrFrame {
    uint32_t version = UbFsrVersion, bytes = sizeof(UbFsrFrame);
    IDirect3DTexture9* color = nullptr;
    IDirect3DTexture9* depth = nullptr;
    IDirect3DTexture9* motion = nullptr;
    IDirect3DTexture9* reactive = nullptr;
    IDirect3DTexture9* composition = nullptr;
    IDirect3DTexture9* output = nullptr;
    uint32_t width = 0, height = 0, outputWidth = 0, outputHeight = 0;
    float jitterX = 0, jitterY = 0, fovY = 0, nearPlane = 0, elapsedMs = 0;
    uint32_t reset = 1;
};
struct UbFsrInfo {
    uint32_t version = UbFsrVersion, bytes = sizeof(UbFsrInfo);
    uint32_t width = 0, height = 0, outputWidth = 0, outputHeight = 0;
    uint32_t phases = 0, fp16 = 0, memoryKiB = 0;
    uint32_t frames = 0, gpuSamples = 0, gpuUs = 0, recordUs = 0;
};
static_assert(sizeof(void*) != 4 || sizeof(UbFsrFrame) == 72);
static_assert(sizeof(UbFsrInfo) == 52);

MIDL_INTERFACE("8a78d2a9-a09f-42ec-afd8-26af164db473")
IUbFsr : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetInfo(UbFsrInfo* info) = 0;
    virtual HRESULT STDMETHODCALLTYPE Resolve(const UbFsrFrame* frame) = 0;
};
