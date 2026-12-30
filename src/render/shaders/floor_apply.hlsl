// Stock vertex shader and original triangles. The material may have a
// normal texture on the first UV set or the packed second UV set.
sampler2D scene : register(s0);
sampler2D reflection : register(s1);
sampler2D tileNormal : register(s2);
float4 extent : register(c0);
float4 rect : register(c1);
float4 project : register(c2);
float4 up : register(c3);
float4 offset : register(c4);
float4 material : register(c5);

float4 main(float2 pixel : VPOS, float4 tile : TEXCOORD1, float4 screen : TEXCOORD5) : COLOR0 {
    float2 uv = (pixel + .5 - offset.xy) * extent.xy;
    float3 ray = float3((uv - project.zw) / project.xy, 1);
    float3 P = screen.w * ray;
    float3 normal = normalize(cross(ddy(P), ddx(P)));
    float facing = saturate((abs(dot(normal, up.xyz)) - .98) * 80);
    float2 coord = material.y < 0 ? tile.wz : tile.xy * material.yz;
    float2 perturb = (tex2D(tileNormal,coord).xy * 2 - 1) * (material.y != 0);
    float2 centre = uv + clamp(perturb, -.4, .4) * extent.zw * 5;
    float2 r = float2(4, 7) * extent.zw;
    float4 hit = tex2D(reflection, centre) * 2;
    hit += tex2D(reflection, centre + r) + tex2D(reflection, centre - r);
    hit += tex2D(reflection, centre + float2(r.x,-r.y)) + tex2D(reflection, centre - float2(r.x,-r.y));
    hit *= 1.0 / 6;
    float3 rgb = hit.rgb / max(hit.a, .001);
    float3 base = tex2D(scene, uv * rect.xy + rect.zw).rgb;
    float3 luma = float3(.2126, .7152, .0722);
    // Compress the difference in luminance on dark tiles, preserving the
    // colour of the hit. Limit amplification in shadow and retain the
    // underlying floor colour for any remaining luminance.
    float floorY = max(0, dot(base,luma));
    float lightY = max(.0001, dot(rgb,luma));
    float range = material.w + 3 * max(0, floorY - .16);
    float ratio = range / (range + abs(lightY - floorY));
    float desired = lerp(floorY, lightY, ratio);
    float scale = min(3, desired / lightY);
    rgb = rgb * scale + base * (desired - scale * lightY) / max(.001, floorY);
    float angle = saturate(-dot(normalize(ray), up.xyz));
    float gloss = 1 - .91 * smoothstep(.13, .9, angle);
    float joint = 1 - min(.09, .35 * dot(perturb, perturb));
    return float4(rgb, material.x * facing * hit.a * gloss * joint);
}
