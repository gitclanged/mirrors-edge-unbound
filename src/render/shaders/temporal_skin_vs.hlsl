row_major float4x4 current : register(c0);
row_major float4x4 previous : register(c4);
row_major float4x4 world : register(c8);
row_major float4x4 oldWorld : register(c12);
float4 row : register(c16);
sampler2D palette : register(s0);

float4 fetch(float column) {
    return tex2Dlod(palette,float4((column+.5)/512,row.x,0,0));
}
float3 pose(float4 p, float bone) {
    return float3(dot(p,fetch(bone)), dot(p,fetch(bone+1)), dot(p,fetch(bone+2)));
}
void main(float3 p : POSITION0, float4 joints : BLENDINDICES0, float4 weights : BLENDWEIGHT0,
          out float4 clip : POSITION, out float4 oldClip : TEXCOORD0, out float2 zw : TEXCOORD1) {
    float3 a=0,b=0;
    [unroll] for (int i=0; i<4; ++i) {
        // A zero influence can skip all six joint texture fetches.
        [branch] if (weights[i] > 0) {
            float column = 3*min(joints[i],74);
            a += weights[i]*pose(float4(p,1),column);
            b += weights[i]*pose(float4(p,1),column+256);
        }
    }
    clip = mul(mul(float4(a,1),world),current);
    oldClip = mul(mul(float4(b,1),oldWorld),previous);
    zw = clip.zw;
}
