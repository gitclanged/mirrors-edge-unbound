// A replacement for the detail in one environment sample. 'artist' is
// already linear. The owning material still applies its masks and tint.
#include "../city_shader.h"
float4 eye    : register(c32); // relative to glass centre, distance to plane
float4 plane  : register(c33); // outward unit normal, half width
float4 deltaX : register(c34);
float4 deltaY : register(c35);
float4 origin : register(c36);
samplerCUBE picture : register(s14);
float4 boxMin : register(c37);
float4 boxMax : register(c38);
#ifdef LIVE_GLASS
sampler2D mirror : register(s13);
sampler2D lighting : register(s12);
float4 screen : register(c39); // VPOS to the cropped view in texels
float4 size : register(c40);   // inverse texture size, last drawn texel
float4 limits : register(c41); // first and last valid UVs in the low pass
float4 scale : register(c42);  // low pass UV per live texel, has still, fade

float4 sampleMirror(float2 uv) {
    float4 tap = tex2Dlod(mirror, float4(uv,0,0));
    // Clear is (0,0,0,1). For MSAA the blend unit caps depth at 2
    // before resolve. RGB already includes the same coverage fraction.
    return float4(tap.rgb, saturate(tap.a - 1));
}
float3 meanLight(float2 uv) {
    return tex2Dlod(lighting, float4(clamp(uv,limits.xy,limits.zw),0,0)).rgb;
}
float3 composite(float3 still, float2 pixel) {
    float2 p = clamp(pixel * screen.xy + screen.zw, 0, size.zw);
    float2 f = frac(p);
    float2 lo = (floor(p) + 0.5) * size.xy;
    float2 hi = (min(floor(p) + 1, size.zw) + 0.5) * size.xy;
    float4 a = lerp(sampleMirror(lo), sampleMirror(float2(hi.x,lo.y)), f.x);
    float4 b = lerp(sampleMirror(float2(lo.x,hi.y)), sampleMirror(hi), f.x);
    float4 local = lerp(a,b,f.y);
    float2 uv = (p + 0.5) * scale.xy;
    float2 d = limits.xy;
    float3 broad = (meanLight(uv-d) + meanLight(uv+d) +
                    meanLight(uv+float2(d.x,-d.y)) + meanLight(uv+float2(-d.x,d.y))) * 0.25;
    // glass_bake's curve on unassociated colour. Multiply numerator and
    // denominator by coverage so a half-covered edge keeps its full tone.
    float3 rgb = max(local.rgb,0);
    float3 detail = (rgb + local.a * 0.008) / max(rgb + local.a * (broad + 0.016),0.000001);
    return lerp(still,detail,local.a * scale.w);
}
#endif

float4 main(float4 artist : TEXCOORD0, float2 pixel : VPOS) : COLOR0 {
    float3 ray = origin.xyz + pixel.x * deltaX.xyz + pixel.y * deltaY.xyz;
    float cosine = -dot(plane.xyz, ray);
    float3 hit = eye.xyz + ray * (eye.w / max(cosine, 0.001));
    float along = dot(hit.xy, float2(plane.y,-plane.x));
    float weight = saturate((plane.w - abs(along)) * 0.25) * saturate(cosine * 16);
    // Intersect the outgoing ray with the walls of the surrounding block.
    // The capture sits just outside the glazing, between the mullions.
    float3 pointOnWall = hit + float3(deltaX.w, deltaY.w, origin.w);
    // Use the same sign convention as the city pack, even on the Edge bevel.
    float3 base = (abs(plane.x) > abs(plane.y) ? plane.x : plane.y) < 0 ? -plane.xyz : plane.xyz;
    float3 side = float3(base.y, -base.x, 0);
    float2 slope = paneSlope(float2(dot(pointOnWall,side),pointOnWall.z) / UB_PANE_CM);
    float3 normal = base + side * slope.x + float3(0,0,slope.y);
    float3 outgoing = reflect(ray, normal);
    float3 wall = lerp(boxMin.xyz, boxMax.xyz, step(0, outgoing));
    float3 distances = abs(wall - hit) / max(abs(outgoing), 0.0001);
    float3 uv = hit + outgoing * min(distances.x, min(distances.y, distances.z)) - plane.xyz * 64;
    float3 detail = texCUBE(picture, uv).rgb;
#ifdef LIVE_GLASS
    // The still may be unavailable if allocation or capture failed.
    detail = lerp(0.5,detail,scale.z);
    // Project the change in direction onto the main view before cropping.
    float3 bend = reflect(outgoing,plane.xyz) - ray;
    float2 offset = float2(dot(bend,deltaX.xyz) * boxMin.w, dot(bend,deltaY.xyz) * boxMax.w);
    [branch] if (weight > 0) detail = composite(detail,pixel + offset);
#endif
    return float4(artist.rgb * (1 + weight * (detail * 1.8 - 0.9)), artist.a);
}
