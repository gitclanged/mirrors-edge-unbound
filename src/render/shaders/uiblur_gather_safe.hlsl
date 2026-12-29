// NaN-safe replacement for 4-tap TdUIBlurGatherPixelShader when FilterColor is FP16 (A16B16G16R16F).
// Stock TdUIBlurGather divides by AvgAlpha without guarding AvgAlpha == 0, which produced 0 on
// UNORM FilterColor but can emit NaN on FP16 targets.

sampler2D SceneColorTexture : register(s0);

void Accum(float2 uv, inout float3 avgScene, inout float3 avgBloom, inout float avgAlpha) {
    float4 s = tex2D(SceneColorTexture, uv);
    if (s.a > 0.0) {
        avgScene += s.rgb * s.a;
        avgAlpha += s.a;
        avgBloom += any(s.rgb > 1.0) ? (s.rgb * s.a) : 0.0;
    }
}

float4 main(float4 OffsetUVs0 : TEXCOORD0, float4 OffsetUVs1 : TEXCOORD1) : COLOR0 {
    float3 avgScene = 0.0;
    float3 avgBloom = 0.0;
    float  avgAlpha = 0.0;

    Accum(OffsetUVs0.xy, avgScene, avgBloom, avgAlpha);
    Accum(OffsetUVs0.wz, avgScene, avgBloom, avgAlpha);
    Accum(OffsetUVs1.xy, avgScene, avgBloom, avgAlpha);
    Accum(OffsetUVs1.wz, avgScene, avgBloom, avgAlpha);

    float3 rgb = (avgAlpha > 1e-6) ? ((avgScene + avgBloom) / avgAlpha) : 0.0;
    return float4(rgb, avgAlpha * 0.25);
}
