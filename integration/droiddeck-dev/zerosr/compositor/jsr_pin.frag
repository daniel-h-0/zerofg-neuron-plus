#version 450
#extension GL_GOOGLE_include_directive : enable
#extension GL_EXT_control_flow_attributes : require
#include "jsr_acc_pc.glsl"
layout(set=0,binding=0) uniform mediump sampler2D current;
layout(set=0,binding=1) uniform mediump sampler2D first;
layout(set=0,binding=2) uniform mediump sampler2D second;
layout(set=0,binding=3) uniform mediump sampler2D third;
layout(location=0) out mediump vec4 base;
layout(location=1) out mediump vec4 alt;
layout(location=2) out mediump vec4 dir;
mediump float biggest(mediump vec4 q){return max(max(q.x,q.y),max(q.z,q.w));}
mediump float stable(mediump vec4 c, mediump vec4 delta, mediump float cutoff) {
    mediump vec4 a=step(vec4(cutoff/255.),delta);
    return max(0.,biggest(c-a)+biggest(-c-a));
}
// A positive result means the projection explains more of the observed
// change than holding the previous taps at the same screen coordinates.
mediump float agreement(mediump vec4 c, mediump vec4 p, vec2 shift) {
    mediump vec4 avg=c+p;
    mediump float observed=dot(c-p,vec4(.25));
    mediump float predicted=dot(vec2(avg.y+avg.w-avg.x-avg.z,avg.z+avg.w-avg.x-avg.y),shift)*.25;
    return abs(observed)-abs(observed-predicted);
}
void main() {
    mediump vec4 x=vec4(0.),y=vec4(0.),z=vec4(0.);
    vec2 mid=gl_FragCoord.xy*4.;
    vec2 sc=1./pc.size.xy;
    // The source cycle check guarantees consecutive phases. er[k-1]
    // contains current minus k phases ahead. Across four phases the
    // offset three ahead is the previous one, including any Y flip.
    vec2 firstShift=pc.jit.zw-pc.jit.xy;
    vec2 secondShift=-pc.er[2].zw;
    vec2 thirdShift=pc.er[1].xy-pc.er[0].xy;
    [[unroll]] for(int i=0;i<4;++i) {
        vec2 uv=(mid+2.*vec2(i&1,i>>1)-1.)*sc;
        mediump vec4 c=textureGather(current,uv,1).wzxy, a=textureGather(first,uv,1).wzxy;
        mediump vec4 b=textureGather(second,uv,1).wzxy, d=textureGather(third,uv,1).wzxy;
        mediump vec4 lo=min(min(c,a),min(b,d)), hi=max(max(c,a),max(b,d));
        mediump vec4 drift=hi-lo,now=abs(c-a);
        mediump float amplitude=biggest(hi)+biggest(-lo);
        mediump vec4 f=vec4(biggest(c)+biggest(-c),amplitude,dot(drift,vec4(.25)),dot(now,vec4(.25)));
        mediump vec4 g=vec4(max(0.,biggest(lo)+biggest(-hi)),stable(c,drift,1.5),stable(c,drift,7.5),stable(c,now,2.5));
        // Newly drawn or erased strokes need not repeat at any single tap.
        mediump float past=max(max(biggest(a)+biggest(-a),biggest(b)+biggest(-b)),biggest(d)+biggest(-d));
        mediump float match=agreement(c,a,firstShift)+agreement(a,b,secondShift)+agreement(b,d,thirdShift);
        mediump vec4 h=vec4(f.x-past,g.x,g.z,match*(1./3.))/(amplitude+.025);
        x+=f*.25; y+=g*.25; z+=h*.25;
    }
    base=x; alt=y; dir=z;
}
