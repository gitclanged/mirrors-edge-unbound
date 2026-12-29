// Native D3D9 fallback dithering shader for TdMotionBlur when writing directly to an 8-bit back buffer.
// Matches shipping TdMotionBlur pixel shader (RefShaderCache-PC-D3D-SM3.upk @ 0x6a04b8a) plus
// spatial triangular IGN dithering (+-1 step of 8-bit output).

float4 MotionPacked               : register(c0);
float4 RenderTargetClampParameter : register(c2);
float4 UbDitherParams             : register(c16); // x = strength / 255.0

sampler2D SceneColorTexture       : register(s0);

float2 ClampUV(float2 uv) {
    uv.x = clamp(uv.x, RenderTargetClampParameter.x, RenderTargetClampParameter.z);
    uv.y = clamp(uv.y, RenderTargetClampParameter.y, RenderTargetClampParameter.w);
    return uv;
}

float4 main(float4 ScreenPosition : TEXCOORD0, float2 vPos : VPOS) : COLOR0 {
    float2 dstVec = (-0.5 + float2(1.0 - ScreenPosition.y, ScreenPosition.x)) * 2.0;
    dstVec.y = -dstVec.y;

    float2 screenUV = ScreenPosition.zw;
    float  dist     = max(length(dstVec), 1e-6);
    dstVec          = dstVec / dist;
    dist            = clamp(exp2(0.1 * log2(dist)) - 0.95, 0.0, 0.07);

    float  amount   = dist * MotionPacked.x;
    float  offset   = dstVec.x * amount * 0.125;

    float3 sum    = 0.0;
    float2 uv     = screenUV;
    float  weight = 1.0;
    [unroll]
    for (int k = 0; k < 8; ++k) {
        sum    += tex2D(SceneColorTexture, ClampUV(uv)).rgb * weight;
        uv     += offset;
        weight -= 0.125;
    }

    float3 outRgb = sum * 0.222222;
    if (UbDitherParams.x > 0.0) {
        float  u    = frac(52.9829189 * frac(dot(vPos, float2(0.06711056, 0.00583715))));
        float  orig = u * 2.0 - 1.0;
        float  tri  = (orig >= 0.0 ? 1.0 : -1.0) * (1.0 - sqrt(max(1.0 - abs(orig), 0.0)));
        float3 mask = step(1e-6, outRgb) * step(outRgb, 1.0 - 1e-6);
        outRgb      = saturate(outRgb + tri * UbDitherParams.x * mask);
    }

    return float4(outRgb, 1.0);
}
