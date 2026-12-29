// Separable 9-tap depth-aware bilateral blur for half-res A8R8G8B8 AO (r) & CS (g).
// Packed 16-bit depth in (b, a) gives 2x less memory bandwidth than A16B16G16R16F. It is a plain sum of the two bytes, so a filtered read between
// two pixels returns their mean depth as exactly as it returns their mean shading.
// Uses true dynamic [branch]es (needs tex2Dlod, with tex2D the compiler flattens them).

sampler2D s_ao : register(s0); // A8R8G8B8: r = ao, g = cs, ba = packed 16-bit depth; filtered

float4 c_step    : register(c0); // xy = step UV (1/texW, 0) or (0, 1/texH), z = maxDist, w = maxDist / 255
float4 c_uvClamp : register(c1); // xy = minUV, zw = maxUV

static const float EVEN = 0.25f;  // in units of the depth filter

float UnpackDepth(float2 ba) {
    return ba.x * c_step.z + ba.y * c_step.w;
}
float4 Tap(float2 uv, float offset) {
    return tex2Dlod(s_ao, float4(clamp(uv + c_step.xy * offset, c_uvClamp.xy, c_uvClamp.zw), 0.0f, 0.0f));
}
float4 Depths(float4 a, float4 b, float4 c, float4 d) {
    return float4(UnpackDepth(a.ba), UnpackDepth(b.ba), UnpackDepth(c.ba), UnpackDepth(d.ba));
}
// Adds four taps that weigh `k` before the depth has its say. The contact shadow has half the width in depth: exp(-(2d)^2) = exp(-d^2)^4.
void Add(float4 a, float4 b, float4 c, float4 d, float4 dz, float4 k, inout float2 sum, inout float2 weight) {
    float4 e = exp2(dz * dz * -1.442695f);
    float4 wa = k * e, wc = wa * e * e * e;
    sum += float2(dot(float4(a.r, b.r, c.r, d.r), wa), dot(float4(a.g, b.g, c.g, d.g), wc));
    weight += float2(dot(wa, 1.0f), dot(wc, 1.0f));
}

float4 main(float2 uv : TEXCOORD0) : COLOR0 {
    float4 center = tex2Dlod(s_ao, float4(uv, 0.0f, 0.0f));
    float zC = UnpackDepth(center.ba);

    // True dynamic branch: skips all neighbor reads & exp()s on sky & >=maxDist pixels.
    [branch]
    if (zC <= 1.0f || zC >= c_step.z - 0.5f) {
        return center;
    }

    float invSigma = 1.0f / max(8.0f, 0.025f * zC);
    float2 sum = center.rg, weight = 1.0f;

    // Pixels 1 and 2 weigh 0.95 and 0.80, 3 and 4 weigh 0.60 and 0.40: one read each, placed so that the filter splits them in that ratio.
    float4 n1 = Tap(uv, -1.457143f), p1 = Tap(uv, 1.457143f), n2 = Tap(uv, -3.4f), p2 = Tap(uv, 3.4f);

    // Nothing is shaded within reach: nothing to blur.
    float2 least = min(min(min(n1.rg, p1.rg), min(n2.rg, p2.rg)), center.rg);
    [branch]
    if (min(least.x, least.y) > 0.9999f) {
        return center;
    }
    float4 dz = (Depths(n1, p1, n2, p2) - zC) * invSigma;

    // That holds as long as the surface goes on evenly: then it is as much nearer on one side as it is farther on the other. At an outline or in a
    // corner of depths every pixel is read and judged by itself.
    [branch]
    if (max(abs(dz.x + dz.y), abs(dz.z + dz.w)) < EVEN) {
        Add(n1, p1, n2, p2, dz, float4(1.75f, 1.75f, 1.0f, 1.0f), sum, weight);
    } else {
        n1 = Tap(uv, -1.0f); p1 = Tap(uv, 1.0f); n2 = Tap(uv, -2.0f); p2 = Tap(uv, 2.0f);
        Add(n1, p1, n2, p2, (Depths(n1, p1, n2, p2) - zC) * invSigma, float4(0.95f, 0.95f, 0.80f, 0.80f), sum, weight);
        n1 = Tap(uv, -3.0f); p1 = Tap(uv, 3.0f); n2 = Tap(uv, -4.0f); p2 = Tap(uv, 4.0f);
        Add(n1, p1, n2, p2, (Depths(n1, p1, n2, p2) - zC) * invSigma, float4(0.60f, 0.60f, 0.40f, 0.40f), sum, weight);
    }
    return float4(sum / weight, center.b, center.a);
}
