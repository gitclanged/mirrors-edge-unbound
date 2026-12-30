// Input 1 is the last displayed pose. Both transforms come from the draw.
row_major float4x4 current : register(c0);
row_major float4x4 previous : register(c4);
row_major float4x4 world : register(c8);
row_major float4x4 oldWorld : register(c12);

void main(float3 p : POSITION0, float3 q : POSITION1, out float4 clip : POSITION,
          out float4 oldClip : TEXCOORD0, out float2 zw : TEXCOORD1) {
    float3 a = mul(float4(p,1),world).xyz;
    float3 b = mul(float4(q,1),oldWorld).xyz;
    clip = mul(float4(a,1),current);
    oldClip = mul(float4(b,1),previous);
    zw = clip.zw;
}
