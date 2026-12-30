// Single-sample world INTZ, before foreground depth reuse.
sampler2D sceneZ : register(s0);
sampler2D lastDepth : register(s1);
float4 prevX : register(c0);
float4 prevY : register(c1);
float4 prevW : register(c2);
float4 screen : register(c3);  // pixel to NDC scale, current displacement in pixels
float4 projection : register(c4);  // P22, 1/P32, half width, negative half height
float4 prior : register(c5); // relative phase, previous near, reserved

void main(float2 pos : VPOS, float2 uv : TEXCOORD0, out float4 motion : COLOR0, out float4 savedZ : COLOR1,
          out float4 mask : COLOR2) {
    float depth = tex2D(sceneZ,uv).r;
    savedZ = saturate(depth/projection.x).xxxx;
    // UE3's D3D9 viewport places the optical centre at width/2,height/2.
    float2 ndc = (pos-screen.zw)*screen.xy + float2(-1,1);
    float invZ = depth < 1 ? max(0,(depth-projection.x)*projection.y) : 0;
    float4 ray = float4(ndc,1,invZ);
    float w = dot(prevW,ray);
    float2 previous = float2(dot(prevX,ray),dot(prevY,ray))/max(w,1e-5);
    // Positive X right, Y down. No jitter delta in game motion.
    float2 delta = w > 1e-5 ? clamp((previous-ndc)*projection.zw,-32000,32000) : float2(-32000,-32000);
    motion = float4(delta,0,0);
    // For a surface revealed behind the old hand or another moving object
    // there is no history. Only the raw depth lookup includes phase.
    float2 back = uv + (delta + prior.xy)*(.5*abs(screen.xy));
    float old = tex2D(lastDepth,back).r;
    float predicted = prior.z * invZ/max(w,1e-5);
    float2 margin = min(back,1-back);
    mask = prior.z==0 || w<=1e-5 || min(margin.x,margin.y)<0 ||
           abs((1-old)-predicted) > max(.00004,.06*predicted);
}
