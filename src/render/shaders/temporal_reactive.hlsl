// Catch animated materials, transparency and particles absent from opaque
// depth. Compare the final pre-post colour with the last raw raster.
sampler2D scene : register(s0);
sampler2D motion : register(s1);
sampler2D previous : register(s2);
sampler2D reject : register(s3);
float4 params : register(c0); // reciprocal dimensions, previous jitter minus current
float4 fallback : register(c1); // whole picture on overflow or a lost mesh footprint

void main(float2 uv : TEXCOORD0, out float4 encoded : COLOR0, out float4 mask : COLOR1) {
    float3 rgb = max(tex2D(scene,uv).rgb,0);
    // One byte per pixel. Give red flashes and runner vision enough weight.
    encoded = dot(sqrt(rgb/(1+rgb)),float3(.42,.41,.17));
    float2 back = uv + (tex2D(motion,uv).xy + params.zw)*params.xy;
    float change = abs(encoded.r - tex2D(previous,back).r);
    // No history outside the old viewport. Bias moving translucent edges
    // towards the new picture, including bright red Runner Vision changes.
    float2 speed = abs(tex2D(motion,uv).xy);
    float fast = saturate(max(speed.x,speed.y) / 24);
    float threshold = lerp(.14,.085,fast);
    float lost = any(back <= 0) || any(back >= 1) ? 1 : 0;
    mask = max(max(lost,fallback.x),max(tex2D(reject,uv).r,smoothstep(.025,threshold,change)));
}
