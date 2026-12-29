// SMAA 1x Pass 1: Local-contrast-adapted luma edge detection (ps_3_0).
// Detects left (r) and top (g) luminance discontinuities while rejecting flat areas,
// low-amplitude texture noise, and dominated secondary edges (preserving text & fine detail).
// Writes nothing where none of the four neighbours differs: the target is cleared, and the mask (see smooth_edges.cpp) keeps the later passes out.
// A pixel whose right or lower neighbour has the edge passes with 0, because the last pass blends on both sides of an edge.

sampler2D s_color : register(s0);

float4 c_texel   : register(c0); // xy = (1/texW, 1/texH), zw = unused
float4 c_uvClamp : register(c1); // xy = minUV, zw = maxUV
float4 c_params  : register(c2); // x = threshold (0.08), y = localContrastFactor (2.0), zw = unused

float Luma(float3 c) {
    return dot(c, float3(0.2126f, 0.7152f, 0.0722f));
}

// Level 0 by name: with tex2D the compiler may not branch, and every pixel would pay for all 7 reads.
float3 At(float2 uv) { return tex2Dlod(s_color, float4(uv, 0.0f, 0.0f)).rgb; }

float4 main(float2 uv : TEXCOORD0) : COLOR0 {
    float2 t = c_texel.xy;

    float lC  = Luma(At(uv));
    float lL  = Luma(At(clamp(uv + float2(-t.x,  0.0f), c_uvClamp.xy, c_uvClamp.zw)));
    float lT  = Luma(At(clamp(uv + float2( 0.0f, -t.y), c_uvClamp.xy, c_uvClamp.zw)));
    float lR  = Luma(At(clamp(uv + float2( t.x,  0.0f), c_uvClamp.xy, c_uvClamp.zw)));
    float lB  = Luma(At(clamp(uv + float2( 0.0f,  t.y), c_uvClamp.xy, c_uvClamp.zw)));

    float dL = abs(lC - lL);
    float dT = abs(lC - lT);
    float dR = abs(lC - lR);
    float dB = abs(lC - lB);
    float maxDelta = max(max(dL, dT), max(dR, dB));

    float thresh = c_params.x;
    clip(maxDelta - thresh);
    float eL = step(thresh, dL);
    float eT = step(thresh, dT);

    [branch]
    if (eL + eT == 0.0f) {
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }

    float lL2 = Luma(At(clamp(uv + float2(-2.0f * t.x, 0.0f), c_uvClamp.xy, c_uvClamp.zw)));
    float lT2 = Luma(At(clamp(uv + float2(0.0f, -2.0f * t.y), c_uvClamp.xy, c_uvClamp.zw)));

    float dL2 = abs(lL - lL2);
    float dT2 = abs(lT - lT2);

    // Local Contrast Adaptation: ignore weaker edges next to a much stronger local edge.
    float maxLocalL = max(maxDelta, dL2);
    float maxLocalT = max(maxDelta, dT2);

    float lca = c_params.y;
    eL *= step(maxLocalL, lca * dL);
    eT *= step(maxLocalT, lca * dT);

    return float4(eL, eT, 0.0f, 0.0f);
}
