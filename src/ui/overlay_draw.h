// Point-sample a cached straight-alpha sRGB layer before the usual HDR paper-white map.
#pragma once
#include "overlay_style.h"

namespace panel::game {
struct Layer {
    IDirect3DTexture9* texture{};
    IDirect3DVertexDeclaration9* layout{};
    bool Create(IDirect3DDevice9* d, int w, int h, IDirect3DSurface9** surface) {
        const D3DVERTEXELEMENT9 elements[] = {
            {0,0,D3DDECLTYPE_FLOAT4,0,D3DDECLUSAGE_POSITIONT,0},
            {0,16,D3DDECLTYPE_FLOAT2,0,D3DDECLUSAGE_TEXCOORD,0}, D3DDECL_END()
        };
        return SUCCEEDED(d->CreateVertexDeclaration(elements,&layout)) &&
               SUCCEEDED(d->CreateTexture(w,h,1,0,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&texture,nullptr)) &&
               SUCCEEDED(texture->GetSurfaceLevel(0,surface));
    }
    void Release() {
        if (texture) texture->Release();
        if (layout) layout->Release();
        layout = nullptr;
        texture = nullptr;
    }

    bool Draw(IDirect3DDevice9* d, IDirect3DSurface9* picture, RECT dest) const {
        // Save live values each frame. Ask only for the states the quad needs and
        // skip redundant calls when the target, viewport or shaders already match.
        struct Render { D3DRENDERSTATETYPE key; DWORD value, old{}; } render[] = {
            {D3DRS_ZENABLE,FALSE}, {D3DRS_ZWRITEENABLE,FALSE}, {D3DRS_STENCILENABLE,FALSE},
            {D3DRS_ALPHATESTENABLE,FALSE}, {D3DRS_FOGENABLE,FALSE}, {D3DRS_SCISSORTESTENABLE,FALSE},
            {D3DRS_SEPARATEALPHABLENDENABLE,FALSE}, {D3DRS_SRGBWRITEENABLE,FALSE}, {D3DRS_LIGHTING,FALSE},
            {D3DRS_CLIPPLANEENABLE,0}, {D3DRS_CULLMODE,D3DCULL_NONE}, {D3DRS_FILLMODE,D3DFILL_SOLID},
            {D3DRS_COLORWRITEENABLE,7}, {D3DRS_ALPHABLENDENABLE,TRUE}, {D3DRS_BLENDOP,D3DBLENDOP_ADD},
            {D3DRS_SRCBLEND,D3DBLEND_SRCALPHA}, {D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA}
        };
        struct Sampler { D3DSAMPLERSTATETYPE key; DWORD value, old{}; } sampler[] = {
            {D3DSAMP_MINFILTER,D3DTEXF_POINT}, {D3DSAMP_MAGFILTER,D3DTEXF_POINT},
            {D3DSAMP_MIPFILTER,D3DTEXF_NONE}, {D3DSAMP_SRGBTEXTURE,FALSE}
        };
        struct Stage { DWORD unit; D3DTEXTURESTAGESTATETYPE key; DWORD value, old{}; } stage[] = {
            {0,D3DTSS_COLOROP,D3DTOP_SELECTARG1}, {0,D3DTSS_COLORARG1,D3DTA_TEXTURE},
            {0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1}, {0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE},
            {0,D3DTSS_TEXCOORDINDEX,0}, {0,D3DTSS_TEXTURETRANSFORMFLAGS,D3DTTFF_DISABLE},
            {1,D3DTSS_COLOROP,D3DTOP_DISABLE}
        };
        for (auto& s : render) if (FAILED(d->GetRenderState(s.key,&s.old))) return false;
        for (auto& s : sampler) if (FAILED(d->GetSamplerState(0,s.key,&s.old))) return false;
        for (auto& s : stage) if (FAILED(d->GetTextureStageState(s.unit,s.key,&s.old))) return false;
        auto states = [&](bool restore) {
            for (auto s : render) if (s.old != s.value) d->SetRenderState(s.key,restore ? s.old : s.value);
            for (auto s : sampler) if (s.old != s.value) d->SetSamplerState(0,s.key,restore ? s.old : s.value);
            for (auto s : stage) if (s.old != s.value) d->SetTextureStageState(s.unit,s.key,restore ? s.old : s.value);
        };
        IDirect3DSurface9* old{};
        IDirect3DBaseTexture9* image{};
        IDirect3DPixelShader9* ps{};
        IDirect3DVertexShader9* vs{};
        IDirect3DVertexDeclaration9* decl{};
        IDirect3DVertexBuffer9* buffer{};
        UINT offset{}, stride{};
        D3DVIEWPORT9 viewport{};
        D3DSURFACE_DESC q{};
        RECT scissor{};
        bool ok = SUCCEEDED(picture->GetDesc(&q)) && SUCCEEDED(d->GetViewport(&viewport)) &&
            SUCCEEDED(d->GetRenderTarget(0,&old)) && (old == picture || SUCCEEDED(d->GetScissorRect(&scissor))) &&
            SUCCEEDED(d->GetPixelShader(&ps)) && SUCCEEDED(d->GetVertexShader(&vs)) &&
            SUCCEEDED(d->GetVertexDeclaration(&decl)) && SUCCEEDED(d->GetTexture(0,&image)) &&
            SUCCEEDED(d->GetStreamSource(0,&buffer,&offset,&stride)) && SUCCEEDED(d->BeginScene());
        if (ok) {
            bool changed = old != picture;
            ok = !changed || SUCCEEDED(d->SetRenderTarget(0,picture));
            if (ok) {
                D3DVIEWPORT9 vp{0,0,q.Width,q.Height,0,1};
                bool resize = changed || viewport.X || viewport.Y || viewport.Width != q.Width ||
                              viewport.Height != q.Height || viewport.MinZ != 0 || viewport.MaxZ != 1;
                if (resize) d->SetViewport(&vp);
                if (ps) d->SetPixelShader(nullptr);
                if (vs) d->SetVertexShader(nullptr);
                d->SetTexture(0,texture);
                states(false);
                struct V { float x,y,z,w,u,v; };
                float l = dest.left-.5f, t = dest.top-.5f, r = dest.right-.5f, b = dest.bottom-.5f;
                V vertices[] = {{l,t,0,1,0,0},{r,t,0,1,1,0},{l,b,0,1,0,1},{r,b,0,1,1,1}};
                ok = SUCCEEDED(d->SetVertexDeclaration(layout)) &&
                     SUCCEEDED(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,vertices,sizeof(V)));
                states(true);
                if (buffer || offset || stride) d->SetStreamSource(0,buffer,offset,stride); // DrawPrimitiveUP clears stream zero
                d->SetVertexDeclaration(decl);
                d->SetTexture(0,image);
                if (vs) d->SetVertexShader(vs);
                if (ps) d->SetPixelShader(ps);
                if (changed) {
                    d->SetRenderTarget(0,old);
                    d->SetScissorRect(&scissor);
                }
                if (resize) d->SetViewport(&viewport);
            }
            if (FAILED(d->EndScene())) ok = false;
        }
        if (buffer) buffer->Release();
        if (decl) decl->Release();
        if (vs) vs->Release();
        if (ps) ps->Release();
        if (image) image->Release();
        if (old) old->Release();
        return ok;
    }
};
} // namespace panel::game
