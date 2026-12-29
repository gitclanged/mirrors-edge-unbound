// SMAA 1x Pass 2: Crossing-edge span search and analytical trapezoidal blend weights (ps_3_0).
// Output: r = top weight, g = bottom weight, b = left weight, a = right weight.
// Preserves 1 px thin wires, straight lines without crossings, U-corners/text glyphs, and flat areas.

sampler2D s_edges : register(s0); // r = left edge (vertical), g = top edge (horizontal); filtered, clamped

float4 c_texel   : register(c0); // xy = (1/texW, 1/texH), zw = unused
float4 c_uvClamp : register(c1); // xy = minUV, zw = maxUV
float4 c_params  : register(c2); // x = cornerPreserve (0.25), y = strength (1.0), zw = unused

static const int MAX_SEARCH = 32;   // edges close to straight have long steps

// Exact analytical SMAA trapezoidal pixel coverage for an edge span with d pixels before and after this one and end crossings e.
// e in { 0 = none, 1 = crossing into side A (up/left), 2 = crossing into side B (down/right), 3 = both }.
// When crossing goes into side A (e == 1), side A pixel blends toward side B -> stored in w.y (.g / .a).
// When crossing goes into side B (e == 2), side B pixel blends toward side A -> stored in w.x (.r / .b).
float2 AnalyticArea(float2 d, float2 e) {
    float whole = d.x + d.y + 1.0f, halfD = 0.5f * whole;

    // Straight segment with no crossings or ambiguous double crossings at both ends -> preserve sharp!
    // Short 1-3 px U-shapes (typical of 1 px wires, thin text strokes, and fine texture speckles) -> keep sharp!
    bool2 steps = e > 0.5f && e < 2.5f;
    if (!any(steps) || (all(steps) && abs(e.x - e.y) < 0.5f && whole <= 3.5f)) return 0.0f;

    // What each end adds: the pixel's share of the wedge between the edge and the line from the crossing to the middle of the span.
    float2 h = 0.5f * (1.0f - d / halfD) + 0.5f * (1.0f - min(d + 1.0f, halfD) / halfD);
    float2 area = 0.5f * h * saturate(halfD - d) * steps;
    area *= 1.0f - c_params.x * (d < 0.5f && e.yx < 0.5f);
    float2 up = e < 1.5f;
    return saturate(float2(dot(area, 1.0f - up), dot(area, up)));
}

float2 SampleEdge(float2 uv) {
    return tex2Dlod(s_edges, float4(uv, 0.0f, 0.0f)).rg;
}

// One edge between side A (row -1) and side B (row 0). `along` and `across` are one pixel along and across it.
// `m` picks the edge channel of the edge itself, `c` the channel of edges that cross it.
//
// One filtered read between 2 x 2 pixels answers for all four at once: edges are 0 or 1, and at a third of the way along and a fifth of the way
// across their shares are 8, 4, 2 and 1 fifteenths, so every sum stands for exactly one combination.
//   8 = this pixel, row 0    4 = next pixel, row 0    2 = this pixel, row -1    1 = next pixel, row -1
float2 Four(float2 at, float2 along, float2 across, float2 m, float2 c) {
    float2 e = SampleEdge(at + along * (1.0f / 3.0f) - across * 0.2f);
    return float2(dot(e, m), dot(e, c)) * 15.0f;
}

// Where the walk along the edge ended, from the last read `v` that began `d` pixels out. x = length, y = 1 if side A is crossed there, z = 1 if
// side B is. `back`: the walk started on the pixel itself, whose own edge is known; else on its neighbour.
float3 Stop(float2 v, float d, bool back) {
    bool edge = v.x > 7.5f, edgeNext = (edge ? v.x - 8.0f : v.x) > 3.5f;
    float r = v.y, b = step(7.5f, r);  r -= 8.0f * b;
    float bNext = step(3.5f, r);       r -= 4.0f * bNext;
    float a = step(1.5f, r);           r -= 2.0f * a;
    float aNext = step(0.5f, r);
    if (back && !edge) return float3(d - 1.0f, 0.0f, 0.0f);
    if (a + b > 0.5f)  return float3(d, a, b);
    if (!edge || d > MAX_SEARCH - 0.5f || (back && !edgeNext)) return float3(d, 0.0f, 0.0f);
    return float3(d + 1.0f, aNext, bNext);
}

// What kind of end is it? Both rows beyond the crossing are read as a pair again: 2 = the near one, 1 = the far one.
float End(float3 stop, float2 at, float2 across, float2 c, bool thinA, bool thinB) {
    bool a = stop.y > 0.5f, b = stop.z > 0.5f;
    if (!a && !b) return 0.0f;
    float ra = dot(SampleEdge(at - (7.0f / 3.0f) * across), c) * 3.0f, rb = dot(SampleEdge(at + (4.0f / 3.0f) * across), c) * 3.0f;
    bool a2 = ra > 1.5f, b2 = rb > 1.5f;
    if (thinA != thinB) {     // a thin line steps down or up; anything else is its end
        if (a && b) return (a2 || b2) ? 0.0f : thinA ? 2.0f : 1.0f;
        if (thinA) return (a && a2 && ra < 2.5f) ? 1.0f : 0.0f;
        return (b && b2 && rb < 2.5f) ? 2.0f : 0.0f;
    }
    if (a && b) return 3.0f;
    return b ? (b2 ? 0.0f : 2.0f) : (a2 ? 0.0f : 1.0f);      // a crossing longer than one pixel is a real corner, not a step
}
float2 Span(float2 uv, float2 along, float2 across, float2 m, float2 c) {
    float2 v1 = Four(uv, -along, across, m, c), v2 = Four(uv + along, along, across, m, c);
    float above = v1.x - 8.0f; if (above > 3.5f) above -= 4.0f;          // the own edge is there, so 8 is certain
    bool thinA = above > 1.5f, thinB = dot(SampleEdge(uv + across), m) > 0.5f;

    // Both ways at once, two pixels per read, until the edge ends or another one crosses it.
    float d1 = 0.0f, d2 = 0.0f;
    [loop] for (int i = 0; i < MAX_SEARCH / 2; ++i) {
        bool go1 = v1.x > 11.5f && v1.y < 0.5f, go2 = v2.x > 11.5f && v2.y < 0.5f;
        if (!go1 && !go2) break;
        if (go1) d1 += 2.0f;
        if (go2) d2 += 2.0f;
        v1 = Four(uv - d1 * along, -along, across, m, c);
        v2 = Four(uv + (d2 + 1.0f) * along, along, across, m, c);
    }
    float3 end1 = Stop(v1, d1, true), end2 = Stop(v2, d2, false);
    d1 = end1.x; d2 = end2.x;
    if ((thinA || thinB) && d1 + d2 < 2.5f) return float2(0.0f, 0.0f);    // text and wires near 45 degrees stay crisp
    return AnalyticArea(float2(d1, d2), float2(End(end1, uv - d1 * along, across, c, thinA, thinB), End(end2, uv + (d2 + 1.0f) * along, across, c, thinA, thinB)));
}

float4 main(float2 uv : TEXCOORD0) : COLOR0 {
    float2 e = SampleEdge(uv);
    float4 w = 0.0f;

    // The card works on blocks of pixels, and all of a block wait for the slowest. So edges of both directions take the same path, and only the few
    // pixels in a corner of two edges go through it twice.
    float2 m = e.y > 0.5f ? float2(0.0f, 1.0f) : float2(1.0f, 0.0f);      // (0, 1): the edge above this pixel, (1, 0): the one to its left
    [loop] for (int i = 0; i < 2; ++i) {
        if (dot(e, m) < 0.5f) break;
        float2 s = Span(uv, c_texel.xy * m.yx, c_texel.xy * m, m, m.yx);
        w += float4(s * m.y, s * m.x);
        e *= m.yx;
        m = m.yx;
    }
    return w * c_params.y;
}
