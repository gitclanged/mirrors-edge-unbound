// The resolved base pass carries linear view Z in alpha. The mirror direction
// is fixed for a flat tile. Use the current frame only, including during turns.
sampler2D scene : register(s0);
float4 extent : register(c0);
float4 rect : register(c1);
float4 project : register(c2);
float4 up : register(c3);
float4 offset : register(c4);

float4 Scene(float2 p) {
    // The scene texture can be larger than this view. Keep both texels
    // of a bilinear read inside it, including the taps around a hit.
    p = clamp(p, rect.zw + .5 * extent.xy, rect.zw + rect.xy - .5 * extent.xy);
    return tex2Dlod(scene, float4(p, 0, 0));
}
// A hit can only leave the picture on the side it moved to, seen from its
// tile. Fade over that distance. A level camera moves hits straight up the
// picture, so the sides stay whole.
float Border(float2 uv, float2 move) {
    float2 hit = uv + move;
    float2 edge = min(hit, 1 - hit) / clamp(abs(move), extent.zw, .06);
    return smoothstep(0, 1, min(edge.x, edge.y));
}

float4 main(float2 uv : TEXCOORD0) : COLOR0 {
    float2 start = uv * rect.xy + rect.zw;
    float z = Scene(start).a;
    float3 V = float3((uv - project.zw) / project.xy, 1);
    float down = -dot(V, up.xyz);
    float3 R = V + (2 * down) * up.xyz;
    float reach = max(max(abs(V.x) * z / offset.w, z * length(V) / up.w), z * down / offset.z);
    [branch] if (down < .018 || R.z < .08 || z < 16 || reach >= 1) return 0;

    // Prefer the near side to keep the foot of a wall intact. At the
    // bottom of the view measure the same five-pixel slope looking up.
    float dy = uv.y + 5.5 * extent.w > 1 ? -5 : 5;
    float rise = dy * extent.w * up.y / (-project.y);
    float otherZ = Scene(start + float2(0, dy * extent.y)).a;
    [branch] if (abs(otherZ * (down + rise) - z * down) > z * (abs(rise) * .84 + .0008)) return 0;

    // s along the reflected ray projects to t = s / (z + s*R.z).
    // The ray's view Z is z / (1 - t*R.z). Keep the first surface crossing.
    float2 dir = project.xy * (R.xy - V.xy * R.z);
    float2 delta = dir * rect.xy;
    float end = 7400 / (z + 7400 * R.z);
    float stepSize = end / 12;
    float t = end + stepSize;
    [unroll] for (int i = 12; i >= 1; --i) {
        float p = i * stepSize;
        float d = Scene(start + p * delta).a;
        t = d * (1 - p * R.z) <= z ? p : t;
    }
    [branch] if (t > end) return 0;
    float lo = t - stepSize;
    [unroll] for (int k = 0; k < 4; ++k) {
        float p = (lo + t) * .5;
        if (Scene(start + p * delta).a * (1 - p * R.z) <= z) t = p;
        else lo = p;
    }
    float surface = Scene(start + t * delta).a;
    t = clamp((1 - z / max(1, surface)) / R.z, lo, t);
    float2 centre = start + delta * t;
    float depth = z / (1 - R.z * t);
    float travel = t * depth;
    float miss = abs(depth - Scene(centre).a);
    float confidence = 1 - smoothstep(.065, .3, miss / (depth + 70));
    // Only the reflected object loses support as it leaves the picture.
    confidence *= Border(uv, dir*t) * smoothstep(0, .23, 1 - reach);
    confidence *= saturate((7400 - travel)/2050) * smoothstep(.08, .28, R.z);
    confidence *= (1 - .48 * saturate(travel / 3400)) * smoothstep(.018, .09, down);

    // A soft footprint widens along the projected ray with distance. Filter
    // premultiplied hits so a miss leaves the original baked shading intact.
    float2 r = float2(1 + 6*t, 1 + 12*t) * extent.xy;
    float3 colour = 2 * Scene(centre).rgb;
    colour += Scene(centre + r).rgb + Scene(centre - r).rgb;
    colour += Scene(centre + float2(r.x,-r.y)).rgb + Scene(centre - float2(r.x,-r.y)).rgb;
    colour *= 1.0 / 6;
    float peak = max(colour.r, max(colour.g, colour.b));
    colour *= 1.0 / (1 + max(0, peak - .75) * .4);
    return float4(colour, 1) * confidence;
}
