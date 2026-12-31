#pragma once

// Included after fsr3_api.h in the loader and d3d9_fsr_api.h in DXVK.
// A separate query leaves the built-in FSR 3.1 pass and its ABI untouched.
MIDL_INTERFACE("71609a21-5377-44ea-a23a-75aad7826612")
IUbUpscale : public IUbFsr {
    // S_FALSE while the helper checks this adapter. Bit n is EdgeSmoothing n.
    virtual HRESULT STDMETHODCALLTYPE Methods(uint32_t* mask) = 0;
    // One size per instance. A reset gets a fresh instance and shared images.
    virtual HRESULT STDMETHODCALLTYPE Start(uint32_t method, uint32_t scaleTenThousandths) = 0;
};
