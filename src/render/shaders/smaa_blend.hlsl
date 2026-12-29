// SMAA 1x Pass 3: Neighborhood blending (ps_3_0).
// Pixels away from edges have zero weights and are not touched at all.

sampler2D s_color   : register(s0);
sampler2D s_weights : register(s1); // r = top, g = bottom, b = left, a = right; filtered

float4 c_texel   : register(c0); // xy = (1/texW, 1/texH), zw = unused
float4 c_uvClamp : register(c1); // xy = minUV, zw = maxUV

float4 main(float2 uv : TEXCOORD0) : COLOR0 {
    float2 t = c_texel.xy;

    // One filtered read between this pixel, its right and its lower neighbour: all zero there means no edge, and that is most of the picture.
    // The smallest weight, 1/255, leaves a quarter of that.
    [branch]
    if (dot(tex2Dlod(s_weights, float4(uv + 0.5f * t, 0.0f, 0.0f)), 1.0f) < 0.0005f) {
        discard;
        return 0.0f;
    }

    // Fetch weights affecting this pixel:
    //   top    <- current.r (horizontal edge above this pixel, blending upward)
    //   bottom <- bottomNeighbor.g (horizontal edge below this pixel, blending downward)
    //   left   <- current.b (vertical edge left of this pixel, blending leftward)
    //   right  <- rightNeighbor.a (vertical edge right of this pixel, blending rightward)
    float4 wC = tex2Dlod(s_weights, float4(uv, 0.0f, 0.0f));
    float  wR = tex2Dlod(s_weights, float4(clamp(uv + float2( t.x, 0.0f), c_uvClamp.xy, c_uvClamp.zw), 0.0f, 0.0f)).a;
    float  wB = tex2Dlod(s_weights, float4(clamp(uv + float2( 0.0f, t.y), c_uvClamp.xy, c_uvClamp.zw), 0.0f, 0.0f)).g;

    float4 a = float4(wR, wB, wC.b, wC.r); // (right, bottom, left, top)
    float maxW = max(max(a.x, a.y), max(a.z, a.w));

    // Away from edges the target already holds the picture: leave it alone, no colour read and no write.
    [branch]
    if (maxW < 1e-4f) {
        discard;
        return 0.0f;
    }
    float4 orig = tex2Dlod(s_color, float4(uv, 0.0f, 0.0f));

    // Choose dominant blend axis (horizontal vs vertical), matching SMAA 1x.
    bool horiz = max(a.x, a.z) > max(a.y, a.w);
    float2 blendW;
    float2 uvPos, uvNeg;

    if (horiz) {
        blendW = float2(a.x, a.z); // (right, left)
        uvPos = clamp(uv + float2( t.x, 0.0f), c_uvClamp.xy, c_uvClamp.zw);
        uvNeg = clamp(uv + float2(-t.x, 0.0f), c_uvClamp.xy, c_uvClamp.zw);
    } else {
        blendW = float2(a.y, a.w); // (bottom, top)
        uvPos = clamp(uv + float2(0.0f,  t.y), c_uvClamp.xy, c_uvClamp.zw);
        uvNeg = clamp(uv + float2(0.0f, -t.y), c_uvClamp.xy, c_uvClamp.zw);
    }

    // Exact linear blend with the two orthogonal neighbors weighted by their SMAA coverages.
    float wSum = blendW.x + blendW.y;
    float scale = (wSum > 1.0f) ? (1.0f / wSum) : 1.0f;
    float wp = blendW.x * scale;
    float wn = blendW.y * scale;
    float wc = max(1.0f - wp - wn, 0.0f);

    float3 cPos = tex2Dlod(s_color, float4(uvPos, 0.0f, 0.0f)).rgb;
    float3 cNeg = tex2Dlod(s_color, float4(uvNeg, 0.0f, 0.0f)).rgb;
    float3 result = orig.rgb * wc + cPos * wp + cNeg * wn;

    return float4(result, orig.a);
}
