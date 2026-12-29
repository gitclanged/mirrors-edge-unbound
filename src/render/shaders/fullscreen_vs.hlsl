// Shared full-screen triangle vertex shader (vs_3_0) for D3D9 post-process passes.
// Shifts clip-space position by (-1/dstW, +1/dstH) so D3D9 integer pixel centers (i, j)
// interpolate exact texel-center UVs (i + 0.5)/dstW and exact pixel-center NDC [-1, 1].

float4 c_invDstSize : register(c0); // xy = (1/dstW, 1/dstH), z = clip Z (0 default), w = unused
float4 c_uvRect     : register(c1); // xy = uvMin, zw = uvSize

struct VSIn {
    float2 pos : POSITION0; // (-1, 1), (3, 1), (-1, -3)
    float2 uv  : TEXCOORD0; // ( 0, 0), (2, 0), ( 0,  2)
};

struct VSOut {
    float4 pos : POSITION0;
    float2 uv  : TEXCOORD0;
    float2 ndc : TEXCOORD1;
};

VSOut main(VSIn v) {
    VSOut o;
    o.pos = float4(v.pos.x - c_invDstSize.x, v.pos.y + c_invDstSize.y, c_invDstSize.z, 1.0f);
    o.uv  = v.uv * c_uvRect.zw + c_uvRect.xy;
    o.ndc = v.pos;
    return o;
}
