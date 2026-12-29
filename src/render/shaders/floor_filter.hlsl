// Integrate a 16 by 16 pixel footprint into a quarter-size target. Both
// source and result are premultiplied by the current ray confidence.
sampler2D hits : register(s1);
float4 extent : register(c0);

float4 main(float2 uv : TEXCOORD0) : COLOR0 {
    float4 sum = 0;
    [unroll] for (int y = -3; y <= 3; y += 2)
        [unroll] for (int x = -3; x <= 3; x += 2)
            sum += tex2D(hits, uv + float2(x, y) * (2 * extent.zw));
    return sum * (1.0 / 16);
}
