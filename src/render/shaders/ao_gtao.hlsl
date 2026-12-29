// Half-resolution GTAO (3 directions x 4 steps per side) + optional 25 cm sun contact shadows. EvalPixel in ambient.cpp is the same math.
//   - R32F depth input
//   - A8R8G8B8 output (ao, cs, depthHi8, depthLo8 = 0.09 UU precision at 60 m)
//   - True dynamic [branch] early-out on sky & >maxDist (needs tex2Dlod, with tex2D the compiler flattens it)
//   - Everything counts in half-res pixels, and the four steps of a side are worked out together: no branches, all four reads in flight at once.
//     A tap out of reach needs no test of its own: the falloff is 0 from the radius on, however far away the sky is.
//   - Bilinear SceneColor luma read ONLY on sunlit outdoor pixels facing the sun (0 reads indoors/sky)

sampler2D s_halfDepth  : register(s0); // R32F linear depth; below it a small picture of every 4th pixel (see Horizon)
sampler2D s_sceneColor : register(s1); // LINEAR-filtered SceneColor (read only for sunlit contact shadows)

float4 c_pxToView   : register(c0); // view ray XY = pixel * xy + zw
float4 c_radius     : register(c1); // xy = radius in pixels * depth, z = depth from which on it no longer grows, w = csStrength
float4 c_texel      : register(c2); // xy = texel of the depth texture, z = contact shadow length (25 UU), w = row where the small picture begins
float4 c_clamp      : register(c3); // first and last pixel centre
float4 c_aoParams   : register(c4); // x = radius (60 UU), y = maxDist (6000 UU), z = fadeStart (4500 UU), w = 1 / maxDist
float4 c_sunView    : register(c5); // xyz = unit sun dir in view space
float4 c_csProj     : register(c6); // half-res pixel = view.xy / view.z * xy + zw
float4 c_sceneXform : register(c7); // SceneColor uv = pixel * xy + zw

static const float PI = 3.14159265f;
static const float COS60 = 0.5f;
static const float SIN60 = 0.86602540f;

float Depth(float2 px) { return tex2Dlod(s_halfDepth, float4(px * c_texel.xy, 0.0f, 0.0f)).r; }
float4 Depth4(float4 x, float4 y) {
    return float4(Depth(float2(x.x, y.x)), Depth(float2(x.y, y.y)), Depth(float2(x.z, y.z)), Depth(float2(x.w, y.w)));
}
float3 ViewPos(float2 px, float depth) { return float3((px * c_pxToView.xy + c_pxToView.zw) * depth, depth); }

float2 PackDepth16(float zC) {
    float scaled = saturate(zC * c_aoParams.w) * 255.0f;
    float hi = floor(scaled);
    return float2(hi * (1.0f / 255.0f), scaled - hi);
}

// The highest horizon of one side: the four taps `off` away from `px`, each moved to the middle of a pixel so that depth and position match.
// Far taps of neighbouring pixels are scattered over a large area, which the card's cache does not hold. So from 16 pixels away they look at every
// 4th pixel only and find these side by side in a small picture. It is still the exact depth of an exact place.
float Horizon(float4 offX, float4 offY, float4 far, float2 px, float3 P, float3 N, float2 falloff) {
    float4 every = 1.0f + 3.0f * far, share = 1.0f - 0.75f * far, shift = -0.125f * far, middle = 0.5f + 2.0f * far;
    float4 i = floor(clamp(px.x + offX, c_clamp.x, c_clamp.z) * share + shift), j = floor(clamp(px.y + offY, c_clamp.y, c_clamp.w) * share + shift);
    float4 x = i * every + middle, y = j * every + middle;       // the nearest one: pixels 2, 6, 10, ... are in the small picture
    float4 z = Depth4(i + 0.5f, j + 0.5f + far * c_texel.w);
    float4 dx = (x * c_pxToView.x + c_pxToView.z) * z - P.x;
    float4 dy = (y * c_pxToView.y + c_pxToView.w) * z - P.y;
    float4 dz = z - P.z;
    float4 distSq = max(dx * dx + dy * dy + dz * dz, 1e-6f);
    float4 inv = rsqrt(distSq);
    float4 fall = saturate(distSq * inv * falloff.x - falloff.y);
    float4 sinH = saturate((dx * N.x + dy * N.y + dz * N.z) * inv) * (1.0f - fall * fall);
    return max(max(sinH.x, sinH.y), max(sinH.z, sinH.w));
}

float4 main(float2 px : TEXCOORD0) : COLOR0 {
    float zC = Depth(px);
    float maxDist = c_aoParams.y;

    // True dynamic branch: skips all 28+ fetches and ALU on sky & distant >60 m pixels.
    [branch]
    if (zC <= 1.0f || zC >= maxDist) {
        return float4(1.0f, 1.0f, (zC <= 1.0f) ? 0.0f : 1.0f, 0.0f);
    }

    float2 pxL = float2(max(px.x - 1.0f, c_clamp.x), px.y), pxR = float2(min(px.x + 1.0f, c_clamp.z), px.y);
    float2 pxU = float2(px.x, max(px.y - 1.0f, c_clamp.y)), pxD = float2(px.x, min(px.y + 1.0f, c_clamp.w));
    float zL = Depth(pxL), zR = Depth(pxR), zU = Depth(pxU), zD = Depth(pxD);

    float3 P = ViewPos(px, zC);
    float3 dPdx = (abs(zR - zC) < abs(zL - zC)) ? (ViewPos(pxR, zR) - P) : (P - ViewPos(pxL, zL));
    float3 dPdy = (abs(zD - zC) < abs(zU - zC)) ? (ViewPos(pxD, zD) - P) : (P - ViewPos(pxU, zU));
    float3 N = cross(dPdx, dPdy);
    float nLenSq = dot(N, N);
    N = (nLenSq > 1e-12f) ? (N * rsqrt(nLenSq)) : normalize(-P);
    if (dot(N, P) > 0.0f) N = -N;

    float distFade = 1.0f - smoothstep(c_aoParams.z, maxDist, zC);
    float2 radPx = c_radius.xy / max(zC, c_radius.z);
    float pxFade = smoothstep(0.75f, 2.0f, max(radPx.x, radPx.y));

    float2 pxCoord = floor(px);
    float jitter = frac(dot(pxCoord, float2(0.75487767f, 0.56984029f)));

    float ao = 1.0f;
    [branch]
    if (pxFade > 0.0f) {
        float phi0 = (PI * (1.0f / 3.0f)) * frac(52.9829189f * frac(dot(pxCoord, float2(0.06711056f, 0.00583715f))));
        float2 dir;
        sincos(phi0, dir.y, dir.x);

        float4 t = (float4(0.0f, 1.0f, 2.0f, 3.0f) + 0.15f + 0.70f * jitter) * 0.25f;
        float4 steps = t * (t * 0.65f + 0.35f);
        float range = 1.0f / max(0.45f * c_aoParams.x, 1e-3f);
        float2 falloff = float2(range, 0.55f * c_aoParams.x * range);

        float4 far = step(16.0f, steps * max(radPx.x, radPx.y));

        float occSum = 0.0f;
        [loop]
        for (int s = 0; s < 3; ++s) {
            float2 reach = dir * radPx;
            float4 len = max(steps, rsqrt(max(dot(reach, reach), 1e-8f)));     // at least one pixel away
            float4 offX = reach.x * len, offY = reach.y * len;
            occSum += Horizon(offX, offY, far, px, P, N, falloff) + Horizon(-offX, -offY, far, px, P, N, falloff);
            dir = float2(dir.x * COS60 - dir.y * SIN60, dir.x * SIN60 + dir.y * COS60);   // +60 degrees
        }
        ao = lerp(1.0f, saturate(1.0f - occSum * (1.0f / 6.0f)), distFade * pxFade);
    }

    // Optional short contact shadows toward the sun (25 cm, outdoors in sunlight only).
    float cs = 1.0f;
    float csStrength = c_radius.w;
    [branch]
    if (csStrength > 0.001f && zC < 4500.0f) {
        float NdotL = dot(N, c_sunView.xyz);
        [branch]
        if (NdotL > 0.03f) {
            float3 avgRgb = tex2Dlod(s_sceneColor, float4(px * c_sceneXform.xy + c_sceneXform.zw, 0.0f, 0.0f)).rgb;
            float baseLuma = max(dot(avgRgb, float3(0.2126f, 0.7152f, 0.0722f)), 0.0f);
            [branch]
            if (baseLuma > 0.08f) {
                float bias = max(1.25f, 0.0045f * zC);
                const float thick = 22.0f;
                float4 tk = (float4(0.0f, 1.0f, 2.0f, 3.0f) + 0.25f + 0.50f * jitter) * 0.25f;
                float4 along = tk * c_texel.z;
                float4 z = P.z + c_sunView.z * along, invZ = 1.0f / max(z, 2.0f);
                float4 x = (P.x + c_sunView.x * along) * invZ * c_csProj.x + c_csProj.z;
                float4 y = (P.y + c_sunView.y * along) * invZ * c_csProj.y + c_csProj.w;
                float4 dz = z - Depth4(x, y);
                float4 inside = step(2.0f, z) * step(c_clamp.x, x) * step(x, c_clamp.z) * step(c_clamp.y, y) * step(y, c_clamp.w);
                float4 hit = inside * smoothstep(bias, bias * 2.5f, dz) * (1.0f - smoothstep(thick * 0.55f, thick, dz)) * (1.0f - tk * tk);
                float maxHit = max(max(hit.x, hit.y), max(hit.z, hit.w));

                float sunMask = smoothstep(0.03f, 0.25f, NdotL)
                              * smoothstep(0.10f, 0.45f, baseLuma)
                              * (1.0f - smoothstep(2500.0f, 4500.0f, zC));
                cs = 1.0f - saturate(maxHit * csStrength * sunMask);
            }
        }
    }

    return float4(ao, cs, PackDepth16(zC));
}
