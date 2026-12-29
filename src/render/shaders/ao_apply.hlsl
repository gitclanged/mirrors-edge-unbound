// Full-resolution edge-aware bilateral upsample & multiplicative blend onto DefaultColor.
//   - Paired with hardware Early-Z (Z <= maxDist) on the bound scene depth to cull sky & >60m before the shader
//   - One filtered read of the half-res result first. Open walls and floors are 1 there: discarded without a depth read or a write
//   - The two depth bytes are a plain sum, so the same read also returns the mean depth of the four pixels it lies between. Where that is the depth
//     of this pixel, the surface goes on evenly and the filtered value is the answer. Only at outlines the four are read and judged one by one.

sampler2D s_depth  : register(s0); // exact 24-bit INTZ depth (4 B/px vs SceneColor 8 B/px)
sampler2D s_aoHalf : register(s1); // half-res A8R8G8B8 filtered (ao, cs, depthHi8, depthLo8); linear

float4 c_half     : register(c0); // xy = 1 / half-res texture size, z = aoStrength
float4 c_clamp    : register(c1); // first and last half-res pixel centre
float4 c_scene    : register(c2); // depth uv = half-res pixel * xy + zw
float4 c_depth    : register(c3); // xy = (depthA, depthB), z = maxDist, w = maxDist / 255

static const float EVEN = 0.1f;   // in units of the depth filter

float4 Half(float2 px) { return tex2Dlod(s_aoHalf, float4(px * c_half.xy, 0.0f, 0.0f)); }

float4 main(float2 px : TEXCOORD0) : COLOR0 {
    float4 mean = Half(px);
    [branch]
    if (min(mean.r, mean.g) > 0.9999f) {
        discard;
        return 1.0f;
    }

    float rawZ = tex2Dlod(s_depth, float4(px * c_scene.xy + c_scene.zw, 0.0f, 0.0f)).r;
    float zFull = c_depth.x / min(rawZ - c_depth.y, -1e-7f);
    float invSigma = 1.0f / max(6.0f, 0.02f * zFull);

    [branch]
    if (abs(dot(mean.ba, c_depth.zw) - zFull) * invSigma > EVEN) {
        float2 base = floor(px - 0.5f), f = px - 0.5f - base;
        float2 lo = clamp(base + 0.5f, c_clamp.xy, c_clamp.zw), hi = clamp(base + 1.5f, c_clamp.xy, c_clamp.zw);
        float4 s00 = Half(lo), s10 = Half(float2(hi.x, lo.y)), s01 = Half(float2(lo.x, hi.y)), s11 = Half(hi);
        float4 d = (float4(s00.b, s10.b, s01.b, s11.b) * c_depth.z + float4(s00.a, s10.a, s01.a, s11.a) * c_depth.w - zFull) * invSigma;
        float4 w = float4(1.0f - f.x, f.x, 1.0f - f.x, f.x) * float4(1.0f - f.y, 1.0f - f.y, f.y, f.y) * exp2(d * d * -1.442695f) + 1e-4f;
        mean.r = dot(float4(s00.r, s10.r, s01.r, s11.r), w) / dot(w, 1.0f);
        mean.g = dot(float4(s00.g, s10.g, s01.g, s11.g), w) / dot(w, 1.0f);
    }

    float mult = saturate((1.0f - (1.0f - mean.r) * saturate(c_half.z)) * mean.g);
    if (zFull <= 1.0f || zFull >= c_depth.z) mult = 1.0f;
    clip(0.9998f - mult);
    return float4(mult, mult, mult, 1.0f);
}
