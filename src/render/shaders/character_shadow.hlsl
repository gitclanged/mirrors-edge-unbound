// The shadow a character throws: sharp where it touches, softer the farther the thing that throws it is away.
// The depth picture is a hardware one: it only answers "is something nearer than this". Asked at several depths it still tells how far away
// the thing is.
sampler2D scene : register(s0);          // linear depth in alpha
sampler2D depths : register(s1);
float4 toScene : register(c200);         // scale and shift from the screen to the picture
float4 row0 : register(c201);            // screen (times depth) -> shadow picture; parallel light only
float4 row1 : register(c202);
float4 row2 : register(c203);
float4 row3 : register(c204);
float4 rect : register(c205);            // this shadow's part of the picture: least and greatest coordinate
float4 dark : register(c206);            // what is left of the light in the shadow; w: 1 = none on faces turned away
float4 size : register(c207);            // picture per unit across (x, y), units of depth in the picture, softness (width per distance)
float4 fade : register(c208);            // starts and ends at this depth (units from the character's middle), middle in the picture, widest blur (units)

sampler2D open : register(s3);           // the static world along the light: does the sun come in, and how deep is the first surface (less an origin)
float4 grid : register(c210);            // two rows: from the shadow picture to the mask
float4 gridMore : register(c211);        // their shifts, depth of the front less the origin, 1 = there is a mask
float4 texel : register(c209);           // one pixel on in the picture, and the same on the screen (-1 to 1)

static const float2 disc[16] = {
    float2(-0.1531, 0.0872), float2(0.2394, -0.1690), float2(0.0412, 0.4070), float2(-0.3890, -0.2850),
    float2(0.4938, 0.2146), float2(-0.0950, -0.5560), float2(-0.5748, 0.2390), float2(0.4260, -0.5030),
    float2(0.3020, 0.6480), float2(-0.6720, -0.2920), float2(0.7710, -0.1130), float2(-0.3750, 0.7180),
    float2(0.0760, -0.8480), float2(0.7030, 0.5510), float2(-0.8960, 0.1410), float2(-0.5550, -0.7710) };

float Blocked(float2 uv, float z) { return 1 - tex2Dlod(depths, float4(clamp(uv, rect.xy, rect.zw), min(z, 0.999), 0)).r; }

float3 Place(float2 ndc, float w) {
    float4 q = row0 * (ndc.x * w) + row1 * (ndc.y * w) + row2 * w + row3;
    return float3(q.xy / size.xy, q.z * size.z);
}
// the way along the surface to the neighbour, on the side where the depth changes less
float3 Along(float2 uv, float2 ndc, float2 step, float3 at, float w) {
    float2 t = step * texel.xy, c = step * texel.zw;
    float a = tex2Dlod(scene, float4(uv + t, 0, 0)).a, b = tex2Dlod(scene, float4(uv - t, 0, 0)).a;
    return abs(a - w) < abs(b - w) ? Place(ndc + c, a) - at : at - Place(ndc - c, b);
}

float4 main(float4 screen : TEXCOORD0, float2 pixel : VPOS) : COLOR0 {
    float w = tex2D(scene, screen.xy / screen.w * toScene.xy + toScene.wz).a;
    float2 s = screen.xy / screen.w * w;
    float4 p = row0 * s.x + row1 * s.y + row2 * w + row3;
    float3 at = float3(p.xy / size.xy, p.z * size.z);
    float strength = 1 - saturate((p.z * size.z - fade.z - fade.x) / (fade.y - fade.x));
    [branch] if (gridMore.w > 0.5) {
        // none where a wall's baked shadow lies already, and none behind the first surface
        float2 m = tex2Dlod(open, float4(dot(grid.xy, p.xy) + gridMore.x, dot(grid.zw, p.xy) + gridMore.y, 0, 0)).rg;
        strength *= smoothstep(0.25, 0.75, m.r) * (1 - smoothstep(25, 60, p.z * size.z + gridMore.z - m.g));
    }
    clip(strength - 0.004);
    float angle = 6.2831853 * frac(52.9829189 * frac(dot(floor(pixel), float2(0.06711056, 0.00583715))));
    float2 turn; sincos(angle, turn.x, turn.y);
    float far = p.z * size.z;                                                       // units behind the front of the character's space
    float reach = min(far * size.w, fade.w);
    float2 a = reach * size.xy;
    // how far away is what is in between?
    float hit = 0, distance = 0;
    [unroll] for (int i = 0; i < 8; ++i) {
        float2 o = disc[i * 2 + 1]; o = float2(o.x * turn.y - o.y * turn.x, dot(o, turn));
        hit += Blocked(p.xy + o * a, p.z);
    }
    float light = 1;
    [branch] if (hit > 0.001) {
        const float steps = 4;
        [unroll] for (int k = 0; k < 4; ++k) {
            float t = (k + 0.5) / steps * far;
            [unroll] for (int j = 0; j < 4; ++j) {
                float2 o = disc[j * 4 + k]; o = float2(o.x * turn.y - o.y * turn.x, dot(o, turn));
                float b = Blocked(p.xy + o * a, p.z - t / size.z);
                distance += b;
            }
        }
        float mean = min(far, distance / 4 / steps * far * 8 / hit);
        float2 r = clamp(mean * size.w, 0.8, fade.w) * size.xy;
        float sum = 0;
        [unroll] for (int m = 0; m < 16; ++m) {
            float2 o = disc[m]; o = float2(o.x * turn.y - o.y * turn.x, dot(o, turn));
            sum += Blocked(p.xy + o * r, p.z);
        }
        light = 1 - sum / 16;
    }
    float shade = (1 - light) * strength;
    [branch] if (dark.w > 0.5 && shade > 0.004) {
        // no shadow on faces turned away from the light: they are dark already. The depth has 11 bits only, so the neighbours are 3 pixels away.
        float2 uv = screen.xy / screen.w * toScene.xy + toScene.wz;
        float3 r = Along(uv, screen.xy / screen.w, float2(3, 0), at, w), d = Along(uv, screen.xy / screen.w, float2(0, 3), at, w);
        float3 n = cross(r, d);
        shade *= smoothstep(0.02, 0.25, n.z / max(length(n), 1e-6));
    }
    return float4(lerp(1, dark.rgb, shade), 1);
}
