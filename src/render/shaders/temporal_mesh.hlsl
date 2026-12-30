sampler2D sceneZ : register(s0);
sampler2D lastDepth : register(s1);
float4 screen : register(c0); // half width, half height, raster displacement delta
float4 range : register(c1);  // minimum, span, 1/P22, no correspondence
void main(float2 pos : VPOS, float4 oldClip : TEXCOORD0, float2 zw : TEXCOORD1,
          out float4 motion : COLOR0, out float4 savedZ : COLOR1, out float4 mask : COLOR2) {
    float z = zw.x/zw.y;
    float depth = tex2D(sceneZ,(pos+.5)*(.5/screen.xy)).x;
    clip(.000002 - abs(depth-(range.x+z*range.y)));
    float2 back = (1 + float2(1,-1)*oldClip.xy/max(oldClip.w,1e-5))*screen.xy;
    float2 uv = (back+.5)*(.5/screen.xy);
    float old = tex2D(lastDepth,uv).r;
    float2 margin = min(uv,1-uv);
    float expected = oldClip.z/max(oldClip.w,1e-5)*range.z;
    bool reject = range.w > 0 || oldClip.w <= 1e-5;
    motion = reject ? 0 : float4(clamp(back-pos+screen.zw,-32000,32000),0,0);
    savedZ = saturate(z*range.z);
    mask = reject || min(margin.x,margin.y)<0 || abs(old-expected)>max(.00004,.06*(1-expected));
}
