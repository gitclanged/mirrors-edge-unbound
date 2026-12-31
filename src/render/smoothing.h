#pragma once
#include "fsr3_api.h"
#include "../../tools/upscale/upscale_api.h"

namespace ub {
// EdgeSmoothing values are persistent. Reserve a value for each future
// provider, even when the machine cannot offer it.
enum class Smoothing { Off=0, Smaa=1, Fsr31=3, Fsr4=4, Dlss=5, Xess=6 };

// Only the graphics menu asks for discovery. Never wait for the answer.
inline HRESULT UpscaleMethods(IDirect3DDevice9* device, uint32_t& mask) {
    mask = 0;
    IUbUpscale* query = nullptr;
    if (!device || FAILED(device->QueryInterface(__uuidof(IUbUpscale),
        reinterpret_cast<void**>(&query))) || !query) return E_NOINTERFACE;
    const HRESULT result = query->Methods(&mask);
    query->Release();
    if (result != S_OK) mask = 0;
    return result;
}

inline bool CanSmooth(Smoothing method, IDirect3DDevice9* device) {
    switch (method) {
        case Smoothing::Off:
        case Smoothing::Smaa: return true;
        case Smoothing::Fsr31: {
            IUnknown* query = nullptr;
            if (!device || FAILED(device->QueryInterface(__uuidof(IUbFsrSupport),
                reinterpret_cast<void**>(&query))) || !query) return false;
            query->Release();
            return true;
        }
        case Smoothing::Fsr4:
        case Smoothing::Dlss:
        case Smoothing::Xess: {
            uint32_t methods;
            return UpscaleMethods(device,methods)==S_OK && (methods & (1u << unsigned(method)));
        }
        default: return false;
    }
}

// Written once during early module initialization, before any D3D calls.
extern bool fsrActive;
} // namespace ub
