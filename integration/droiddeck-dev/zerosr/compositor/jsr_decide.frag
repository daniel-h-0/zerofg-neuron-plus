#version 450
#extension GL_GOOGLE_include_directive : enable
layout(set=0,binding=0) uniform mediump sampler2D level;
layout(set=0,binding=1) uniform mediump sampler2D edges;
layout(set=0,binding=2) uniform mediump sampler2D direction;
layout(location=0) out mediump vec4 result;
#include "ui_weights.glsl"
mediump vec4 cross4(mediump sampler2D a,vec2 at,vec2 t) {
    vec2 d=.5*t;
    // The four bilinear averages at the cardinal boundaries each include the centre.
    vec2 r=vec2(d.x,0.), s=vec2(0.,d.y);
    return .5*(textureLod(a,at+r,0.)+textureLod(a,at-r,0.)+textureLod(a,at+s,0.)+textureLod(a,at-s,0.));
}
mediump vec4 edges4(mediump sampler2D a,vec2 at,vec2 t) {
    vec2 d=1.5*t,e=vec2(d.x,-d.y);
    return .25*(textureLod(a,at+d,0.)+textureLod(a,at-d,0.)+textureLod(a,at+e,0.)+textureLod(a,at-e,0.));
}
void main(){
    vec4 x[9];
    vec2 t=1./vec2(textureSize(level,0)), at=gl_FragCoord.xy*t;
    x[0]=textureLod(level,at,0.); x[1]=textureLod(edges,at,0.); x[2]=textureLod(direction,at,0.);
    x[3]=cross4(level,at,t)-x[0]; x[4]=cross4(edges,at,t)-x[1]; x[5]=cross4(direction,at,t)-x[2];
    x[6]=edges4(level,at,t); x[7]=edges4(edges,at,t); x[8]=edges4(direction,at,t);
    // A fixed glyph can raise the surrounding votes over moving scenery.
    // Reduce only the moving cell's vote. Repeated edges and a strong
    // newly appearing stroke can each supply their own local support.
    float centered=max(x[1].z,x[1].w);
    float quiet=smoothstep(.003,.035,centered-.45*x[0].z);
    float entry=smoothstep(.05,.17,x[0].x)*smoothstep(.09,.2,x[0].z);
    float border=smoothstep(.008,.045,x[0].z)*(1.-max(quiet,entry));
    float score=infer(x)-2.*border;
    result=vec4(clamp(score,-12.,12.),x[0].x,x[0].y,x[0].z);
}
