// Small pictograms and trial bar segments. Use the caller's cropped or repeated UVs.
sampler2D picture : register(s0);
float4 tile : register(c19); // picture kind, source dimensions, output exponent

float cover(float d, float w) { return saturate(.5-d/max(.001,w)); }
float box(float2 p, float2 halfSize) {
    float2 q = abs(p)-halfSize;
    return max(q.x,q.y);
}
float4 main(float2 uv : TEXCOORD0, float4 tint : TEXCOORD1) : COLOR0 {
    float kind = tile.x;
    float2 p = uv*tile.yz;
    float2 width = max(abs(ddx(p)),abs(ddy(p)));
    float px = max(width.x,width.y);
    float4 paint = tex2D(picture,uv);
    [branch] if (kind < 22.5) {
        // Small triangular pointers sit against the upper edge or on the centreline.
        if (kind == 22) p.x = 32-p.x;
        float y = abs(p.y-(kind<21 ? 6 : 16));
        float sd = max((y-.18*(p.x-1))*.984, (p.x-24-y)*.707);
        float ink = kind==19 ? 0 : 1;
        paint = float4(ink.xxx,cover(sd,px));
    } else if (kind < 23.5) {
        float2 q = p-float2(16,1);
        float head = max(abs(q.y-.75*abs(q.x)-5.5)-5.5,abs(q.x)-16);
        float stem = box(q-float2(0,18),float2(4,12));
        paint = float4(cover(min(head,stem),px).xxx,1);
    } else if (kind < 24.5) {
        float y = abs(p.y-16);
        float d = max((y-.45*(31-p.x))*.91, 6-.32*y-p.x);
        paint = float4(0,0,0,cover(d,px));
    } else if (kind < 25.5) {
        float2 q = p-32;
        float y = abs(q.y);
        float head = max(abs(q.x+y*.66-10)-6.5,y-20);
        float stem = box(q+float2(5,0),float2(13,5.5));
        paint = float4(0,0,0,cover(min(head,stem),px));
    } else if (kind < 26.5) {
        float2 q = p-32;
        float hem = abs(frac(q.x/6)-.5)*6;
        float body = max(length(float2(q.x,min(0,q.y+6.5)))-12.5,q.y-13.5-hem);
        float eyes = box(float2(abs(q.x)-3.5,q.y+8),float2(1.6,2.8));
        paint = float4(0,0,0,cover(max(body,-eyes),px));
    } else if (kind < 27.5) {
        float d = max(abs(p.y-1)-1,abs(p.x-13)-12);
        paint = float4(0,0,0,max(cover(d,px),.23*cover(d-1.3,1.2)));
    } else {
        // Top cap, tiled body and bottom cap. Leave room in the quad for the soft shadow.
        float x = abs(p.x-8);
        float edge = x-7;
        float shadow = abs(p.x-10.7)-7;
        float w = width.x;
        if (tile.z > 6) {
            float y = tile.z > 12 ? p.y : 8-p.y;
            edge = max(edge,(x+y-8)*.707);
            shadow = max(shadow,(abs(p.x-10.7)+y-8.8)*.707);
            w = px;
        }
        float face = cover(edge,w);
        float3 colour = kind==28 ? float3(1,0,0) : kind==29 ? float3(.24,1,0) : 1;
        paint = float4(colour*face,max(face,.82*cover(shadow,2.8)));
    }
    float4 result = paint*tint;
    if (tile.w != 1) result.rgb = pow(saturate(result.rgb),tile.w);
    return result;
}
