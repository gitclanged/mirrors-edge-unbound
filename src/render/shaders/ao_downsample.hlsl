// Half-resolution linear depth gather from exact 24-bit INTZ hardware depth buffer.
// Outputs single-channel R32F (4 B/px vs G32R32F 8 B/px) and eliminates all 4 FP16 SceneColor reads.
// Uses the exact same closer-median filter as ao_downsample.hlsl so thin poles do not bloat
// onto backgrounds while flat walls keep full 24-bit precision (zero shadow bands).

sampler2D s_depth : register(s0); // exact INTZ scene depth buffer

float4 c_srcTexel : register(c0); // xy = (0.5/bufW, 0.5/bufH), zw = unused
float4 c_uvClamp  : register(c1); // xy = minUV, zw = maxUV
float4 c_depth    : register(c2); // distance = x / (rawZ - y); x < 0, monotonic increasing in rawZ

float4 main(float2 uv : TEXCOORD0) : COLOR0 {
    float2 o = c_srcTexel.xy;
    float2 uv0 = clamp(uv + float2(-o.x, -o.y), c_uvClamp.xy, c_uvClamp.zw);
    float2 uv1 = clamp(uv + float2( o.x, -o.y), c_uvClamp.xy, c_uvClamp.zw);
    float2 uv2 = clamp(uv + float2(-o.x,  o.y), c_uvClamp.xy, c_uvClamp.zw);
    float2 uv3 = clamp(uv + float2( o.x,  o.y), c_uvClamp.xy, c_uvClamp.zw);

    // Since linear depth = depthA / min(rawZ - depthB, -1e-7) with depthA < 0 is monotonically
    // non-decreasing in rawZ, sorting raw hardware depths picks the exact same middle two samples
    // while cutting reciprocals in half (2 instead of 4).
    float r0 = tex2D(s_depth, uv0).r;
    float r1 = tex2D(s_depth, uv1).r;
    float r2 = tex2D(s_depth, uv2).r;
    float r3 = tex2D(s_depth, uv3).r;

    float lo01 = min(r0, r1), hi01 = max(r0, r1);
    float lo23 = min(r2, r3), hi23 = max(r2, r3);
    float rMidLo = max(lo01, lo23);
    float rMidHi = min(hi01, hi23);

    float midLo = c_depth.x / min(rMidLo - c_depth.y, -1e-7f);
    float midHi = c_depth.x / min(rMidHi - c_depth.y, -1e-7f);

    float depth = (abs(midHi - midLo) < 0.05f * max(midLo, 1.0f)) ? 0.5f * (midLo + midHi) : midHi;
    return float4(depth, 0.0f, 0.0f, 1.0f);
}
