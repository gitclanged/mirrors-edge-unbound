// The finished scene contains extended sRGB, including values above white.
// Integrate source texel areas over each output pixel. Nonnegative weights
// give a hard edge no halo. No taps outside the footprint or temporal data.
sampler2D scene : register(s0);
float4 extent : register(c0);  // scene pixels per output pixel, inverse texture size
float4 dest   : register(c1);  // output origin, last valid source texel

float4 Read(float2 p) {
    float2 uv = (min(p, dest.zw) + .5) * extent.zw;
    float4 v = tex2Dlod(scene, float4(uv, 0, 0));
    float3 s = max(v.rgb, 0);
    float3 hi = pow((s + .055) / 1.055, 2.4);
    return float4(lerp(s / 12.92, hi, step(.04045, s)), v.a);
}

float4 Encode(float4 v) {
    float3 hi = 1.055 * pow(max(v.rgb, 1e-8), 1 / 2.4) - .055;
    return float4(lerp(v.rgb * 12.92, hi, step(.0031308, v.rgb)), v.a);
}

float4 main(float2 pixel : VPOS) : COLOR0 {
    float2 left = (floor(pixel) - dest.xy) * extent.xy;
    float2 p = floor(left);
    [branch] if (extent.x == 2 && extent.y == 2) {
        return Encode(.25 * (Read(p) + Read(p + float2(1,0)) +
                             Read(p + float2(0,1)) + Read(p + 1)));
    }
    // Width in [1,2] touches at most three texels per axis. The first
    // overlaps by 1-frac(left), the next by up to 1, the last by the rest.
    float2 first = 1 - frac(left);
    float2 rest = extent.xy - first;
    float2 second = saturate(rest);
    float2 third = rest - second;
    float4 sum = first.y * (first.x * Read(p) + second.x * Read(p + float2(1,0)) + third.x * Read(p + float2(2,0)))
               + second.y * (first.x * Read(p + float2(0,1)) + second.x * Read(p + 1) + third.x * Read(p + float2(2,1)))
               + third.y * (first.x * Read(p + float2(0,2)) + second.x * Read(p + float2(1,2)) + third.x * Read(p + 2));
    return Encode(sum / (extent.x * extent.y));
}
