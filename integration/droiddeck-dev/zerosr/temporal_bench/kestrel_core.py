"""Shared pre-fit camera estimator and reconstruction for Kestrel.

Train on a fixed camera estimator. Refine motion and phase independently
of fitting so a change to a confidence test cannot change the training set.
"""

import recurrent_lark as lark

v = lark.flint.base
once = v.r.once
PHASE, QUAD, FRAG = v.m.PHASE, v.QUAD, v.r.FRAGMENT
ANCHOR = "            shown.x += arcGate * detailGain * clamp((1. + .18*strong) * detail, -6./255., 6./255.);"

REGISTER = """
// Align the previous and current levels symmetrically. Each of the four
// bilinear corners covers two by two texels. The residual uses the same
// tent as the spatial gradient. Fit in level texels then return source pixels.
vec3 registration(vec2 prediction,int taps) {
    vec2 unit = 1./vec2(textureSize(u_present,0));
    vec2 bias = round(.5*prediction);
    vec3 matrix=vec3(0.);
    vec3 rhs=vec3(0.);
    [[dont_unroll]] for (int n=0; n<taps; ++n) {
        vec2 site=.07+.86*fract(vec2(.754877666,.56984029)*(float(n)+.5));
        vec2 a=floor(site/unit)*unit;
        vec2 b=a+bias*unit;
        vec2 du=vec2(unit.x,0.),dv=vec2(0.,unit.y);
        vec4 x=vec4(textureLod(u_present,a,0.).r, textureLod(u_present,a+du,0.).r,
                    textureLod(u_present,a+dv,0.).r, textureLod(u_present,a+unit,0.).r);
        vec4 y=vec4(textureLod(u_past,b,0.).r, textureLod(u_past,b+du,0.).r,
                    textureLod(u_past,b+dv,0.).r, textureLod(u_past,b+unit,0.).r);
        vec4 m=.25*(x+y);
        vec2 g=vec2(m.y-m.x,m.z-m.x)+vec2(m.w-m.z,m.w-m.y);
        float e=dot(x-y,vec4(.25));
        float w=1./(01./65025.+dot(g,g)+e*e);
        matrix+=w*g.xyx*g.xyy;
        rhs+=w*e*vec3(g,e);
    }
    float d=matrix.x*matrix.y-matrix.z*matrix.z;
    vec2 v=(matrix.yx*rhs.xy-matrix.z*rhs.yx)/max(d,.0001);
    float loss=max(0.,rhs.z-dot(v,rhs.xy));
    float trace=matrix.x+matrix.y;
    float err=8.*loss/max(.01,trace);
    return vec3(2.*(bias+1.03*v),d>.025*trace*trace && trace>2. ? err : 100.);
}
"""
# The observation lives in texel 11. Positions are in output pixels.
CAMERA = """
    if (at.x == 11) {
        o = vec4(0.);
        vec2 scale = pc.size.xy / pc.size.zw;
        float area = scale.x * scale.y;
        float pitch = min(pc.size.x / 128., pc.size.y / 80.);
        if (pc.cfg.w <= .5 || pc.st.x < .5 || pc.st.y >= .5 || pitch <= 6.
            || area <= .40 || area >= .50) return;
        vec4 last = texelFetch(u_was, ivec2(11, 0), 0);
        vec4 sum = vec4(0.);
        [[dont_unroll]] for (int i = 0; i < 128; ++i) {
            vec2 uv = .07 + .86 * fract(vec2(.754877666, .56984029) * (float(i) + .5));
            vec4 f = texelFetch(u_fine, ivec2(uv * vec2(textureSize(u_fine, 0))), 0);
            vec2 v = clamp(f.xy, vec2(-4.), vec2(4.));
            float w = f.w > .004 ? min(1., 12.5*f.w) : 0.;
            sum += w * vec4(v, 1., dot(v, v));
        }
        float count = max(1.,sum.z);
        vec2 flow = sum.xy / count;
        float variance = max(0., sum.w / count - dot(flow, flow));
        if (count <= 10. || length(flow)<.45 || length(flow)>2.3 || variance>=1.6) return;
        vec2 origin = pc.jit.zw-pc.jit.xy;
        vec3 camera = registration(flow*scale+origin,64);
        float trust = smoothstep(10., 34., count) * (1. - smoothstep(.64, 1.6, variance));
        if (trust < .1) return;
        vec2 pan = (camera.xy-origin)/scale;
        float agree = 1.-smoothstep(.42,.95,distance(flow,pan));
        float useMotion = agree*(1.-smoothstep(.65,1.85,camera.z));
        flow = mix(flow,pan,mix(.35,.52,smoothstep(0.,3.,last.z))*useMotion);
        float history = min(7.,last.z) * smoothstep(.2,.7,dot(last.xy,flow))
                      * (1.-smoothstep(.68,1.12,distance(last.xy,flow)));
        vec2 estimate = (flow + history*last.xy) / (1. + history);
        float firm = smoothstep(7.,16.,count) * (1.-smoothstep(.46,1.0,variance));
        trust = mix(trust,max(trust,firm),smoothstep(.1,2.,history));
        o = vec4(estimate, 1. + history, trust);
        return;
    }
"""
BLEND = """    if (pc.cfg.w > .5 && chain <= 0. && distance(move,pc.jit.xy)<.05) {
        vec4 pan = texelFetch(u_phase,ivec2(11,0),0);
        float area = (pc.size.x / pc.size.z) * (pc.size.y / pc.size.w);
        float pitch = min(pc.size.x/128.,pc.size.y/80.);
        float reach = smoothstep(.40,.414,area)*(1.-smoothstep(.476,.50,area))*smoothstep(6.,8.,pitch);
        float close=(1.-smoothstep(.003,.014,v.z))*(1.-smoothstep(1.,2.00,pan.z));
        pan.xy=mix(pan.xy,v.xy,close);
        vec2 a = abs(pan.xy);
        float light = smoothstep(.85,1.14,max(a.x,a.y))*smoothstep(.30,.42,min(a.x,a.y));
        float room = smoothstep(.70,1.0,length(pan.xy)) * (1.-smoothstep(1.6,1.9,length(pan.xy)));
        float sound = pan.w * (1.-smoothstep(.75,1.24,distance(v.xy,pan.xy)));
        float k = light * reach * sound * room;
        if(chain<0.) k *= smoothstep(1.,3.,pan.z);
        vec2 bias = round(4.*pan.xy)*.25-pan.xy;
        pan.xy += .90 * bias*(1.-smoothstep(vec2(.045),vec2(.105),abs(bias))) * smoothstep(1.,4.,pan.z);
        k*=1.-.6*close;
        travel.xy = mix(travel.xy,pan.xy,k);
        travel.w = max(travel.w,k);
        portion = max(portion,k);
        vec2 axes=abs(travel.xy);
        float shorter = smoothstep(.98,1.18,max(axes.x,axes.y));
        float center=smoothstep(.32,.46,min(axes.x,axes.y)) * (1.-smoothstep(.82,.95,min(axes.x,axes.y)))
                   * smoothstep(1.04,1.18,max(axes.x,axes.y));
        detailGain=max(detailGain,reach*center*shorter*sound*(1.-.48*close));
    }
"""
SPLIT = """
mediump float splitX(mediump sampler2D p,vec2 c,vec2 unit){
    float a = fract(c.x);
    vec2 uv = vec2(a,1.-a);
    vec2 q=uv*uv;
    q*=.28+.72*q;
    c.x=floor(c.x)+q.x/(q.x+q.y);
    return dot(textureLod(p,(c+.5)*unit,0.).rgb,vec3(.25,.5,.25));
}
"""
SAMPLES = "vec4(splitX(u_cur,a0,kc),splitX(prior1,a1,kc),splitX(prior2,a2,kc),splitX(prior3,a3,kc))"
HISTORY = """            float benefit = band * detailGain;
            float agreement = smoothstep(.48,.69,travel.z);
            alpha = clamp(alpha+mix(.12,.053,agreement)*benefit,.27,.97);
            cubic += mix(.19,.09,agreement)*benefit*(cubic-M);
"""


def display(files, history=HISTORY):
    marker = "    src = uv * pc.size.xy - .5;"
    files[QUAD] = once(files[QUAD], marker, BLEND + marker)
    marker = "mediump vec4 placed("
    frag = once(files[FRAG], marker, SPLIT + marker)
    frag = once(
        frag,
        "smoothstep(3.,10.,range*255.)) * dot(clean,vec4(.10))",
        "smoothstep(6.,16.,range*255.)) * dot(clean,vec4(.28))",
    )
    marker = "            d = mix(d, cubic, .94 * portion);"
    files[FRAG] = once(frag, marker, history + marker)


def baseline():
    files = lark.sources(lark.profile())
    files[v.PASS] = once(files[v.PASS], "phase[b], 11, 1", "phase[b], 12, 1")
    files[v.PASS] = once(
        files[v.PASS],
        "&m->fine, &m->lvl[0]);",
        "&m->fine, &m->lvl[0], &m->raw[!b], &m->raw[b]);",
    )
    marker = "layout(location = 0) out vec4 o;"
    phase = once(
        files[PHASE],
        marker,
        """layout(set = 0, binding = 6) uniform sampler2D u_present;
layout(set = 0, binding = 7) uniform sampler2D u_past;
"""
        + marker,
    )
    phase = once(phase, "void main() {", REGISTER + "void main() {")
    marker = "    ivec2 at = ivec2(gl_FragCoord.xy);"
    files[PHASE] = once(phase, marker, marker + CAMERA)
    display(files)
    return files
