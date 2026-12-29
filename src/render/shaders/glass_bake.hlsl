// Run once per face after all six views and their mips are ready.
// Keep authored low frequencies and store only linear local contrast.
samplerCUBE source : register(s0);
float4 right   : register(c0);
float4 up      : register(c1);
float4 forward : register(c2);

float4 main(float2 ndc : TEXCOORD1) : COLOR0 {
    float3 ray = forward.xyz + ndc.x * right.xyz + ndc.y * up.xyz;
    float3 local = texCUBElod(source, float4(ray, 0)).rgb;
    float3 broad = texCUBElod(source, float4(ray, 6)).rgb;
    // The symmetric floor gives neutral gain for two black samples.
    float3 detail = (local + 0.008) / (local + broad + 0.016);
    return float4(detail, 1);
}
