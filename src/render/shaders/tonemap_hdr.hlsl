// Replacement for TdToneMappingPixelShader (ps_3_0).
// By default matches the stock shader below white (same exposure, shadows/highlights/midtones,
// desaturation, gamma, brightness slider and 16-segment curves), continues smoothly above white up
// to the display peak in Extended sRGB when HDR is active, and applies triangular IGN dithering
// when writing directly to an 8-bit target on native D3D9.

float4 SceneShadowsAndDesaturation : register(c0); // .rgb = SceneShadows / SceneHighLights, .a = 1 - SceneDesaturation
float4 SceneInverseHighLights      : register(c2); // .rgb = 1 / SceneHighLights
float4 SceneMidTones               : register(c3); // .rgb = SceneMidTones
float4 SceneScaledLuminanceWeights : register(c4); // .rgb = (0.3, 0.59, 0.11) * SceneDesaturation
float4 GammaColorScaleAndInverse   : register(c5); // .rgb = GammaColorScale, .a = 1 / DisplayGamma
float4 GammaOverlayColor           : register(c6); // .rgb = GammaOverlayColor

// Uploaded by src/render/hdr.cpp right before the draw and restored immediately after:
//   x = hdrMode    (0.0 = SDR exact, 1.0 = HDR Extended sRGB)
//   y = peakRatio  (PeakNits / PaperWhiteNits, >= 1.0)
//   z = ditherStep (0.0 = off, strength / 255.0 when writing an 8-bit target directly)
//   w = true black
float4 UbHdrParams                 : register(c16);

sampler2D SceneColorTexture        : register(s0);
sampler2D ColorCurvesKTexture      : register(s1);
sampler2D ColorCurvesMTexture      : register(s2);
sampler2D ExposureTexture          : register(s3);

float3 SrgbToLinearExt(float3 c) {
    float3 a = max(c, 0.0);
    float3 lo = a * (1.0 / 12.92);
    float3 hi = pow(max((a + 0.055) * (1.0 / 1.055), 1e-6), 2.4);
    return lerp(lo, hi, step(0.04045, a));
}

float3 LinearToSrgbExt(float3 l) {
    float3 a = max(l, 0.0);
    float3 lo = a * 12.92;
    float3 hi = 1.055 * pow(max(a, 1e-6), 1.0 / 2.4) - 0.055;
    return lerp(lo, hi, step(0.0031308, a));
}

float3 EvalStockSdr(float3 exposed) {
    float3 sdrIn  = saturate(exposed);
    float3 graded = pow(max(abs(sdrIn * SceneInverseHighLights.rgb - SceneShadowsAndDesaturation.rgb), 1e-4), SceneMidTones.rgb);
    float  luma   = dot(graded, SceneScaledLuminanceWeights.rgb);
    float3 matRes = GammaOverlayColor.rgb + graded * SceneShadowsAndDesaturation.a + luma;
    float3 gIn    = saturate(matRes * GammaColorScaleAndInverse.rgb);
    float3 gOut   = pow(max(gIn, 1e-4), GammaColorScaleAndInverse.a);

    float  corr   = 15.0 / 16.0;
    float4 rCurve = tex2D(ColorCurvesKTexture, float2(saturate(gOut.r * corr), 0.0));
    float4 gCurve = tex2D(ColorCurvesKTexture, float2(saturate(gOut.g * corr), 0.0));
    float4 bCurve = tex2D(ColorCurvesMTexture, float2(saturate(gOut.b * corr), 0.0));
    return float3(
        gOut.r * rCurve.r + rCurve.g,
        gOut.g * gCurve.b + gCurve.a,
        gOut.b * bCurve.r + bCurve.g
    );
}

float4 main(float2 SceneTexCoord : TEXCOORD0, float2 vPos : VPOS) : COLOR0 {
    float3 sceneColor = tex2D(SceneColorTexture, SceneTexCoord).rgb;
    float  exposure   = tex2D(ExposureTexture, float2(0.5, 0.5)).r * 64.0;
    float3 exposed    = max(sceneColor * exposure, 0.0);

    float3 sdrOut     = EvalStockSdr(exposed);
    float3 sdrClamped = saturate(sdrOut);
    float3 outRgb     = sdrClamped;

    if (UbHdrParams.x > 0.5) {
        // Unclamped linear scene energy through the exact same grading pipeline.
        float3 gradedU = pow(max(abs(exposed * SceneInverseHighLights.rgb - SceneShadowsAndDesaturation.rgb), 1e-4), SceneMidTones.rgb);
        float  lumaU   = dot(gradedU, SceneScaledLuminanceWeights.rgb);
        float3 matResU = GammaOverlayColor.rgb + gradedU * SceneShadowsAndDesaturation.a + lumaU;
        float3 linU    = max(matResU * GammaColorScaleAndInverse.rgb, 0.0);

        // Excess above stock white clip (from either brightness/curves > 1 or scene highlights > 1).
        float3 baseLin = SrgbToLinearExt(sdrClamped);
        float3 exCurve = max(SrgbToLinearExt(max(sdrOut, 0.0)) - 1.0, 0.0);
        float3 exScene = max(linU - 1.0, 0.0);
        float3 ex      = exCurve + exScene;

        // C1-smooth rational shoulder: S(0)=0, S'(0)=1, strictly monotone, bounded by peakRatio.
        float3 headroom = max(UbHdrParams.y - baseLin, 0.0);
        float3 hdrLin   = baseLin + (headroom * ex) / max(headroom + ex, 1e-6);
        float3 hdrEnc   = LinearToSrgbExt(hdrLin);

        // Channels with zero excess return sdrClamped directly (zero round-trip error below white).
        outRgb = lerp(sdrClamped, hdrEnc, step(1e-7, ex));
    }

    [branch]
    if (UbHdrParams.w > 0.5) {
        // Grading and gamma both floor their inputs at 1e-4. Below that much
        // scene light, fade all three channels together to keep the hue.
        // Count coloured overlays as light and respect the game's fade scale.
        float3 light = (exposed + abs(GammaOverlayColor.rgb)) * GammaColorScaleAndInverse.rgb;
        float t = saturate(max(light.r, max(light.g, light.b)) * 10000.0);
        outRgb *= t * (2.0 - t);
    }

    if (UbHdrParams.z > 0.0) {
        // Spatial triangular IGN dither (+-1 step of 8-bit output), frame-rate independent.
        float  u    = frac(52.9829189 * frac(dot(vPos, float2(0.06711056, 0.00583715))));
        float  orig = u * 2.0 - 1.0;
        float  tri  = (orig >= 0.0 ? 1.0 : -1.0) * (1.0 - sqrt(max(1.0 - abs(orig), 0.0)));
        float3 mask = step(1e-6, outRgb) * step(outRgb, 1.0 - 1e-6);
        outRgb      = saturate(outRgb + tri * UbHdrParams.z * mask);
    }

    return float4(outRgb, 1.0);
}
