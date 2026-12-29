// Additive SH light for opaque skeletal meshes. Reuse the material's basis, UV, normal and
// light environment. All constants except c20 are already bound by the game.
sampler2D normalMap : register(s2);
sampler2D colourMap : register(s3);
#ifdef SWAT_AO
sampler2D occlusion : register(s5);
#endif
float4 material : register(c0);
float4 dc : register(c2);
float4 red : register(c3);
float4 green : register(c5);
float4 blue : register(c7);
float4 axisX : register(c9);
float4 axisY : register(c10);
float4 axisZ : register(c11);
float4 response : register(c20);  // strength, cloth/armour, skin, diffuse at s3

float3 unit(float3 v) {
    return v * rsqrt(max(dot(v, v), 1e-8));
}

float3 world(float3 v) {
    return unit(axisX.xyz * v.x + axisY.xyz * v.y + axisZ.xyz * v.z);
}

float4 main(float4 basis : COLOR0, float3 tangent : COLOR1, float2 uv : TEXCOORD0,
            float3 eye : TEXCOORD6) : COLOR0 {
    float3 n = unit(basis.xyz * 2 - 1);
    float3 t = unit(tangent * 2 - 1);
    float3 b = unit(cross(n, t) * (basis.w * 2 - 1));
    float3 normal = tex2D(normalMap, uv).xyz * 2 - 1;

    // Crossed threads. Smooth triangle waves have no jump at the tile edge.
    // Remove detail before one period projects to fewer than four pixels.
    float2 weave = uv * 192;
    float footprint = max(length(ddx(weave)), length(ddy(weave)));
    float fade = saturate(2 - footprint * 8) * saturate(2 - length(eye) / 90);
    float2 wave = abs(frac(weave) * 4 - 2) - 1;
    normal.xy += wave * (1.5 - 0.5 * wave * wave) * (0.085 * response.y * fade);
    float3 N = world(t * normal.x + b * normal.y + n * normal.z);
    float3 V = world(t * eye.x + b * eye.y + n * eye.z);

    // Same DC integral as the game's diffuse term. The first band is (-y,z,-x).
    // The residual can be almost isotropic after UE3 extracts its principal light.
    float3 ambient = max(dc.rgb, 0) * 0.88622755;
    float3 weights = float3(0.2126, 0.7152, 0.0722);
    float3 band = red.xyz * weights.r + green.xyz * weights.g + blue.xyz * weights.b;
    float3 L = unit(float3(-band.z, -band.x, band.y));
    float energy = dot(ambient, weights);
    float direct = saturate(1.6 * length(band) / (energy + 0.001));
    float nl = dot(N, L);
    float up = saturate(0.5 + 0.5 * N.z);
    float3 fill = lerp(float3(0.015, 0.014, 0.013), float3(0.119, 0.133, 0.154), up * (0.3 + 0.7 * up));
    fill *= 1 + 0.35 * direct * nl;

    float grazing = 1 - saturate(dot(N, V));
    float rim = grazing * grazing * grazing;
    float nh = saturate(dot(N, unit(V + L)));
    float h2 = nh * nh;
    float h4 = h2 * h2;
    float broad = h4 * h4 * h4;
    float tight = broad * broad * broad;
    float sheen = 0.032 * rim * (0.4 + 0.6 * saturate(nl));
    sheen += direct * saturate(nl * 3) * (0.028 * broad + 0.049 * tight);

    // Only identified skin gets a soft, slightly warmer transition at grazing light.
    float wrap = saturate((nl + 0.45) / 1.45);
    float3 skin = float3(2.25, 1.76, 1.39) * fill + direct * (0.074 * wrap +
        float3(0.17, 0.072, 0.032) * max(wrap - saturate(nl), 0));
    // Keep pigments (especially the red glove) under coloured light. Leave a
    // little diffuse response even in the darkest parts of a black uniform.
    float3 dye = tex2D(colourMap, uv).rgb;
    float peak = max(dye.r, max(dye.g, dye.b));
    float3 tint = lerp(1, (dye + 0.012) / (peak + 0.018), response.w);
    // Lift the dark fabric most. A light trouser or white insignia needs much less.
    fill *= 1 + response.y * (1.2 - saturate(peak * 4) * response.w);
    float3 light = lerp(fill, skin, response.z) * tint + sheen * response.y * (0.8 + 0.8 * tint);
#ifdef SWAT_AO
    light *= 0.23 + 1.04 * tex2D(occlusion, uv).r;
#endif
    float3 scale = ambient * saturate(1 - material.rgb) / (1 + 1.35 * energy);
    return float4(light * scale * response.x, 0);
}
