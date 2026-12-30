// Canvas pictures. All geometry stays in its original tile and follows the scene transform.
sampler2D picture : register(s0);
float4 tile : register(c19);  // picture kind, width, height, original output exponent
float cover(float d, float px) { return saturate(.5 - d / max(px, .001)); }
float box(float2 p, float2 halfSize) {
    float2 q = abs(p) - halfSize;
    return length(max(0,q)) + min(max(q.x,q.y),0);
}
float stroke(float2 p, float2 a, float2 b) {
    float2 v = b-a;
    return length((p-a)-v*saturate(dot(p-a,v)/dot(v,v)));
}

// Bounded cubic interpolation. Use texel-centre samples, with a local envelope to suppress
// ringing around white lines and alpha edges. The normal sampler handles reduction.
float4 sampleLevel(float2 uv) { return tex2Dlod(picture,float4(uv,0,0)); }
float4 enlarge(float2 uv, float footprint, bool ink, float4 base) {
    float2 span = 1/tile.yz;
    float2 f = frac(uv*tile.yz-.5);
    float2 first = uv-f*span;
    float4 a = sampleLevel(first);
    float4 b = sampleLevel(first + float2(span.x,0));
    float4 c = sampleLevel(first + float2(0,span.y));
    float4 d = sampleLevel(first + span);
    float4 lo = min(min(a,b),min(c,d)), hi = max(max(a,b),max(c,d));
    float4 h = sampleLevel(uv-float2(span.x,0)) + sampleLevel(uv+float2(span.x,0));
    float4 v = sampleLevel(uv-float2(0,span.y)) + sampleLevel(uv+float2(0,span.y));
    float2 t = f*f*(3-2*f);
    float4 smooth = lerp(lerp(a,b,t.x),lerp(c,d,t.x),t.y);
    float4 colour = lerp(base,smooth,ink ? .45 : .14) + (base*4-h-v)*(ink ? .19 : .09);
    return lerp(base,clamp(colour,lo,hi),saturate((1-footprint)*4));
}

float4 main(float2 uv : TEXCOORD0, float4 tint : TEXCOORD1) : COLOR0 {
    float kind = tile.x;
    float2 p = (uv-.5)*tile.yz;
    float px = max(length(ddx(p)),length(ddy(p)));
    float4 paint = tex2D(picture,uv);
    [branch] if (kind < 2.5) {
        paint = enlarge(uv,px,kind>1.5,paint);
    } else if (kind < 4.5) {
        bool blue = kind>3.5;
        float r = length(p);
        float alpha = cover(r - (blue ? 3.17 : 2.95),px);
        float core = cover(r - (blue ? 1.85 : 2.06),px);
        float3 fill = blue ? float3(.48,.97,1) : float3(.865,.865,.865);
        float3 border = blue ? float3(.014,.100,.25) : float3(.01,.01,.01);
        paint = float4(lerp(border,fill,core),alpha);
    } else if (kind < 5.5) {
        float r = length(p);
        float fill = cover(r-14.45,px);
        float edge = cover(r-15.95,px);
        paint = float4(fill.xxx,edge*lerp(.62, .16+.04*saturate(r/14), fill));
    } else if (kind < 6.5) {
        // Fold onto one half of a five-point star. The shadow is deliberately softer than the face.
        float2 q = uv*32 - float2(16,17);
        float angle = abs(frac(atan2(q.x,-q.y+1e-5)/1.256637 + .5)-.5)*1.256637;
        float d = length(q)*(.951057*sin(angle)+.309017*cos(angle))-4.37;
        float w = px*32/tile.y;
        float face = cover(d,w), edge = cover(d-.48,w);
        float shade = saturate((q.y+11)*.04);
        float3 fill = lerp(float3(1,1,1),float3(.80,.87,.94),shade);
        paint = float4(lerp(float3(.032,.09,.19),fill,face), max(edge, .31*cover(d-1.1,2.3)));
    } else if (kind < 7.5) {
        float r = length(p);
        float gap = min(-p.x,-(p.y+p.x)*.7071);
        paint = float4(0,0,0,cover(max(r-27,min(24-r,gap)-.2),px));
    } else if (kind < 11.5) {
        bool bag = kind < 9.5, outlined = kind == 9 || kind == 11;
        float2 q = uv*32 - 16;
        float w = px*32/tile.y;
        float sd;
        if (bag) {
            float body = box(q-float2(0,2.55),float2(9,6))-3.45;
            float handle = abs(box(q+float2(0,6.45),float2(3.25,3.45))-1.15)-1.05;
            sd = min(body,handle);
        } else {
            if (!outlined) q += float2(3,4);
            sd = min(stroke(q,float2(-11,1.5),float2(-5,7.5)),stroke(q,float2(-5,7.5),float2(11,-8.5)))-2.15;
        }
        float face = cover(sd,w);
        float edge = cover(sd-1.96,w);
        float3 fill = (bag && !outlined) ? float3(0,0,0) : outlined ?
            lerp(float3(1,1,1),float3(.78,.78,.78),saturate(1-abs(q.y)/10)) : float3(.92,0,0);
        float shadow = .48*cover(sd-1.5,4)*saturate(q.y*.15+1);
        paint = float4(fill*face,outlined ? edge : bag ? face : max(face,shadow));
    } else {
        float scale = kind<13.5 ? 1 : kind<15.5 ? .85 : .72;
        float2 q = p/scale;
        if (kind==13 || kind==15 || kind==17) q.x = -q.x;
        float y = abs(q.y);
        float head = max(abs(q.x+8-y*.6)-3.55,y-15);
        float shaft = box(q-float2(2,0),float2(9,3));
        paint = float4(1,1,1,cover(min(head,shaft),px/scale));
    }
    float4 result = paint*tint;
    if (tile.w != 1) result.rgb = pow(saturate(result.rgb),tile.w);
    return result;
}
