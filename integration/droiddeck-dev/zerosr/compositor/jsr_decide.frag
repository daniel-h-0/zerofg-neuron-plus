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
#include "jsr_acc_pc.glsl"
layout(set = 0, binding = 3) uniform sampler2D tiles;
layout(set = 0, binding = 4) uniform sampler2D inputNow;
layout(set = 0, binding = 5) uniform sampler2D inputPrev;
layout(set = 0, binding = 6) uniform sampler2D inputFour;
layout(set = 0, binding = 7) uniform sampler2D prevTile;
layout(set = 0, binding = 8) uniform sampler2D phase;

// The same projection four frames ago removes the jitter from the
// comparison. Refine the tile motion over that whole interval, then
// return the per-frame offset in output pixels and the local confidence.
vec3 refineGrid() {
    vec2 pos = gl_FragCoord.xy * 4.;
    vec2 scale = pc.size.xy / pc.size.zw;
    vec2 texel = 1. / pc.size.xy;
    vec2 grid = 1. / (16. * vec2(textureSize(tiles, 0)));
    vec2 vel = textureLod(tiles, pos * grid, 0.).xy;
    vec2 last = textureLod(prevTile, (pos + scale * vel) * grid, 0.).xy;
    float diff = length((vel - last) * scale);
    if (dot(vel, vel) < .12 || pc.st.w < .5 || pc.st.z < .5 || texelFetch(phase, ivec2(5, 0), 0).y > .5)
        return vec3(0.);
    vec2 v0 = vel * scale * 4., v = v0;
    float quality = 1.;
    for (int iter = 0; iter < 2; iter++) {
        vec2 off = floor(v + .5);
        vec3 info = vec3(.003, .003, 0.);
        vec2 dir = vec2(0.);
        vec2 error = vec2(0.);
        // The two diagonal terms and the shared off-diagonal term of
        // the normal matrix. Outliers get less weight at each update.
        for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++) {
            vec2 p = pos + (vec2(i, j) - .5 * (4 - 1)) * 3.;
            vec4 a = textureGather(inputNow, p * texel, 1);
            vec4 b = textureGather(inputFour, (p + off) * texel, 1);
            vec4 q = (a + b) * .25;
            vec2 g = vec2(q.y + q.z - q.x - q.w, q.x + q.y - q.z - q.w);
            float e = dot(a - b, vec4(.25)) - dot(g, v - off);
            float weight = 1. / (1. + 110. * e * e);
            vec2 wg = g * weight;
            info += vec3(wg * g, wg.x * g.y);
            dir += wg * e;
            error += weight * vec2(abs(e), 1.);
        }
        vec2 add = (dir * info.yx - dir.yx * info.z) / (info.x * info.y - info.z * info.z);
        v += add * min(1., 2.4 / max(.001, length(add)));
        quality = 1. - smoothstep(.099 * .33, .099, error.x / max(.01, error.y));
    }
    float a = 1. - .5 * smoothstep(.1, .6, diff);
    return vec3((v - v0) * (.25 * 1. * a * quality) / scale, quality);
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
    // The screen vote occupies x. The half-resolution pass reads yz.
    result = vec4(clamp(score, -12., 12.), refineGrid());
}
