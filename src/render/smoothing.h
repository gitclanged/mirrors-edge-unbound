#pragma once
#include "fsr3_api.h"

namespace ub {
// EdgeSmoothing values are persistent. Reserve a value for each future
// provider, even when the machine cannot offer it.
enum class Smoothing { Off=0, Smaa=1, Fsr31=3, Fsr4=4, Dlss=5, Xess=6 };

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
        default: return false;
    }
}

// Written once during early module initialization, before any D3D calls.
extern bool fsrActive;
} // namespace ub
