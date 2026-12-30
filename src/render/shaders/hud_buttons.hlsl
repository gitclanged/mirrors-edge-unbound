// Own geometric button legends. Coordinates are local to the glyph, in a 32-unit square.
// A copied vertex carries the button number in U. Untouched spaces still use the game page.
sampler2D page : register(s0);
float4 settings : register(c19); // PlayStation, page width, page height, output exponent

float rect(float2 p, float2 r) {
    float2 q = abs(p)-r;
    return length(max(q,0))+min(max(q.x,q.y),0);
}
float lineDist(float2 p, float2 a, float2 b) {
    float2 axis = b-a;
    float t = saturate(dot(p-a,axis)/dot(axis,axis));
    return length((p-a)-axis*t);
}
float disc(float2 q) { return length(q); }
float faceMark(float2 p, float id, bool ps) {
    float2 q = abs(p);
    float cross = max(abs(q.x-q.y)*.707-1.25,max(q.x,q.y)-8);
    if (ps) {
        if (id < .5) return cross;
        if (id < 1.5) return abs(disc(p)-8)-1.15;
        if (id < 2.5) return abs(max(q.x,q.y)-7.8)-1.16;
        return abs(max(p.y-6.9, .866*q.x-.5*p.y-4.8))-1.1;
    }
    if (id < .5) {
        float legs = abs(q.x+.32*(8-p.y)-6.1)-1.9;
        return max(q.y-8,min(legs, max(q.x-4.5,abs(p.y-2.6)-1.4)));
    }
    if (id < 1.5) {
        float bar = rect(p+float2(4.4,0),float2(1.9,8));
        float lobes = abs(rect(float2(p.x,q.y-3.9),float2(2,.2))-2.4)-1.4;
        return min(bar,lobes);
    }
    if (id < 2.5) return max(abs(q.x-q.y*.7)-2.05,q.y-8);
    return min(max(max(abs(q.x+p.y*.72)-2.3,q.y-8),p.y-1),rect(p-float2(0,4),float2(1.9,4)));
}
float letterLR(float2 p, bool right) {
    float stem = rect(p+float2(2.8,0),float2(1.05,4.8));
    if (!right) return min(stem,rect(p-float2(.15,3.8),float2(3.6,1)));
    float bowl = abs(rect(p+float2(.25,1.85),float2(1.9,.05))-1.9)-1;
    float leg = lineDist(p,float2(.4,.35),float2(3.1,4)) - 1;
    return min(stem,min(bowl,leg));
}
float digit(float2 p, float number) {
    if (number < 1.5)
        return min(rect(p-float2(.5,0),float2(1.15,4.7)),lineDist(p,float2(-2,-2),float2(.5,-3.8))-.95);
    if (number < 2.5) {
        float arch = max(abs(disc(p+float2(0,1.8))-2.45)-1,p.y+1.5);
        float slope = lineDist(p,float2(2.45,-1.5),float2(-2.6,3.6)) - 1;
        return min(min(arch,slope),rect(p-float2(0,3.75),float2(3.5,1)));
    }
    float2 q = float2(p.x-.1,abs(p.y)-1.97);
    float turn = max(abs(length(q)-1.97)-.88,-q.x);
    float bars = rect(float2(p.x+1.26,abs(q.y)-1.97),float2(1.55,.9));
    return min(turn,bars);
}
float letterBTS(float2 p, bool trigger, bool stick) {
    if (stick) {
        float2 q = float2(p.y > 0 ? p.x : -p.x, abs(p.y));
        float arc = abs(length(q-float2(.9,1.97))-1.97)-1;
        return min(max(arc,.9-q.x),min(rect(p,float2(1,1)),rect(float2(p.x,abs(p.y)-3.9),float2(2.6,1))));
    }
    if (trigger) return min(rect(p,float2(1.0,4.65)),rect(p+float2(0,3.7),float2(3.8,1)));
    float bowl = abs(rect(float2(p.x,abs(p.y)-2.0),float2(1.15,0))-1.9)-.88;
    return min(bowl,rect(p+float2(2.7,0),float2(1,4.7)));
}

float4 main(float2 uv : TEXCOORD0, float4 tint : TEXCOORD1) : COLOR0 {
    bool ps = settings.x > .5;
    float id = floor((uv.x-3.5)*.5);
    float2 p = (uv-float2(4.5+2*id,.5))*32;
    float px = max(.1,max(length(ddx(uv*32)),length(ddy(uv*32))));
    float4 result = tex2D(page,uv);
    [branch] if (uv.x >= 3) {
        float edge, ink;
        float3 base, mark;
        [branch] if (id < 3.5) {
            edge = length(p)-15;
            ink = faceMark(p,id,ps);
            float3 color = id<.5 ? float3(.19,.46,.003) : id<1.5 ? float3(.72,.005,.028) :
                           id<2.5 ? float3(.005,.073,.46) : float3(.95,.49,.003);
            float3 symbol = id<.5 ? float3(.2,.42,1) : id<1.5 ? float3(1,.105,.18) :
                            id<2.5 ? float3(1,.31,.69) : float3(.03,.85,.48);
            base = ps ? float3(.024,.024,.028) : color;
            mark = ps ? symbol : 1;
        } else if (id < 9.5) {
            bool special = id >= 7.5;
            bool trigger = id >= 5.5;
            bool right = frac(id*.5)>.25;
            if (special) {
                edge = rect(p,float2(8,6))-7;      // as large as the round buttons beside the words
                p /= 1.25;
                if (ps) {
                    // The signs printed beside the DualSense's buttons: three rays for Create, three lines for Options.
                    float2 q = float2(abs(p.x),p.y);
                    ink = right ? rect(float2(p.x,abs(abs(p.y)-2.3)-2.3),float2(6,1)) :
                                  min(lineDist(p,float2(0,4.6),float2(0,-5.4)),lineDist(q,float2(4.3,4.6),float2(7.6,-3.6)))-1.15;
                } else {
                    if (!right) p.x = -p.x;
                    ink = max(-p.x-4,abs(p.y)+.6*p.x-3.6);
                }
            } else {
                float x = right ? -p.x : p.x;
                edge = trigger ? rect(float2(x-.26*max(p.y,0),p.y),float2(7.7,9))-4.7 :
                                 rect(float2(p.x,p.y-.075*x),float2(8.5,4.5))-5.8;
                float2 q = p*1.04;
                ink = min(letterLR(q+float2(5,0),right),
                    ps ? digit(q-float2(5,0),trigger?2:1) : letterBTS(q-float2(5,0),trigger,false));
            }
            base = ps ? .042 : .91;
            mark = ps ? 1 : .002;
        } else {
            float2 q = float2(p.x*1.32,p.y);
            edge = length(p)-15.4;
            base = .055;
            mark = 1;
            if (id == 12 || id == 13) {
                if (id == 13) q = float2(p.y,q.x);
                ink = max(5-abs(q.x), abs(q.y)+.59*(abs(q.x)-13));
            } else if (id >= 16) {
                q = p;
                if (id >= 18) q = q.yx;
                if (frac(id*.5) > .25) q.y = -q.y;
                ink = max(q.y-6, abs(q.x)-.7*(q.y+8));
            } else {
                bool click = id >= 14;
                if (click) q.y += 2.2;
                float offset = ps && !click ? 0 : 4.8;
                ink = letterLR(q+float2(offset,0),id==11 || id==14);
                if (offset>0) ink = min(ink,ps ? digit(q-float2(offset,0),3) :
                                                letterBTS(q-float2(offset,0),false,true));
                // A downward chevron distinguishes pressing the stick from tilting it.
                if (click) ink = min(ink, lineDist(float2(abs(q.x),p.y),float2(0,9),float2(4,6))-1.1);
            }
        }
        float shine = saturate(.47 - p.y*.039);
        base = base*(.6+.49*shine) + .075*shine*shine;
        base = lerp(id<3.5 && !ps ? base*1.25 : .003,base,saturate((-edge-.82)/px+.5));
        result = float4(lerp(base,mark,saturate(.5-ink/px)),saturate(.5-edge/px));
    }
    result *= tint;
    if (settings.w != 1) result.rgb = pow(saturate(result.rgb),settings.w);
    return result;
}
