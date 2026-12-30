// Diagnostic only. History is on the stationary output grid. Do not add
// a phase delta here. Raw pair reprojection does need it (see the test).
sampler2D scene : register(s0);
sampler2D motion : register(s1);
sampler2D history : register(s2);
sampler2D reject : register(s3);
float4 size : register(c0); // reciprocal extent, weight of current picture, reserved
float4 main(float2 uv : TEXCOORD0) : COLOR0 {
    float4 current = tex2D(scene,uv);
    float2 back = uv + tex2D(motion,uv).xy*size.xy;
    float3 previous = tex2D(history,back).rgb;
    float2 margin = min(back,1-back) - .5*size.xy;
    if (min(margin.x,margin.y) < 0 || size.z >= 1) return current;
    float weight = lerp(size.z,1,tex2D(reject,uv).r);
    return float4(lerp(previous,current.rgb,weight), current.a);
}
