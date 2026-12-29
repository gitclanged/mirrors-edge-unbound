// A broad, low-energy highlight for the two opaque Faith hair sections.
// Keep the game's basis, lighting and coverage. Strand detail comes from
// the matching cooked normal and specular atlases at the ordinary mip level.
sampler2D hairNormal : register(s2);
sampler2D hairSpec : register(s3);
float4 dc : register(c2);
float4 ax : register(c9);
float4 ay : register(c10);
float4 az : register(c11);

float4 main(float4 basis : COLOR0, float3 tangent : COLOR1, float2 uv : TEXCOORD0,
            float3 eye : TEXCOORD6) : COLOR0 {
    float3 n = normalize(2*basis.xyz-1);
    float3 t = normalize(2*tangent-1);
    float3 b = cross(n,t)*(basis.w*2-1);
    float3 up = normalize(float3(ax.z,ay.z,az.z));
    float3 l = float3(dot(t,up),dot(b,up),dot(n,up));
    float3 v = normalize(eye);
    float3 h = normalize(l+v);
    float3 m = normalize(tex2D(hairNormal,uv).xyz*2-1);
    float s = saturate(tex2D(hairSpec,uv).r*5);
    float a = saturate(dot(m,h));
    float grazing = 1-saturate(dot(m,v));
    float broad = a*a*a*a;
    float strength = (0.018 + 0.105*broad + 0.026*grazing*grazing)
                     * (0.22+0.78*s) * saturate(0.55+0.55*dot(m,l));
    float3 light = max(0,dc.rgb);
    return float4(strength*light/(1+2*light),0);
}
