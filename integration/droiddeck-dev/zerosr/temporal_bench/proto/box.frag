// What this neighbourhood has looked like lately: per texel of the source, the
// range of the 3x3 around it, held over a few frames along the motion.
layout(location=0) uniform vec4 size; layout(location=1) uniform vec4 jit; layout(location=2) uniform vec4 st;
layout(binding=0) uniform sampler2D u_cur; layout(binding=1) uniform sampler2D u_lo; layout(binding=2) uniform sampler2D u_hi; layout(binding=3) uniform sampler2D u_flow; layout(binding=4) uniform sampler2D u_prev;
layout(location=0) out vec4 lo; layout(location=1) out vec4 hi;
#ifndef HOLD
#define HOLD 0.8
#endif
vec3 enc(vec3 c) { return vec3(dot(c, vec3(.25, .5, .25)), .5 * (c.r - c.b) + .5, dot(c, vec3(-.25, .5, -.25)) + .5); }
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy), m = ivec2(size.xy) - 1; vec3 a = vec3(1), b = vec3(0);
    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) { vec3 c = enc(texelFetch(u_cur, clamp(p + ivec2(x, y), ivec2(0), m), 0).rgb); a = min(a, c); b = max(b, c); }
    if (st.x > .5) {
        vec2 u = gl_FragCoord.xy - jit.xy;                       // where this texel's content belongs
        vec2 fl = textureLod(u_flow, u / size.xy, 0.).xy * size.xy / size.zw;
        vec2 w = u + fl + jit.zw; 
        if (all(greaterThan(w, vec2(0))) && all(lessThan(w, size.xy))) {
            vec3 pa = texelFetch(u_lo, ivec2(w), 0).rgb, pb = texelFetch(u_hi, ivec2(w), 0).rgb;
            a = min(a, mix(a, pa, HOLD)); b = max(b, mix(b, pb, HOLD));
        }
    }
    // Frames in a row in which this very texel has not changed. A display does not take
    // part in the jitter and repeats exactly; a jittered texel that never changes over
    // a whole cycle looks the same either way.
    vec3 d = abs(texelFetch(u_cur, p, 0).rgb - texelFetch(u_prev, p, 0).rgb);
    float still = st.x > .5 && max(d.r, max(d.g, d.b)) < 1.5 / 255. ? min(texelFetch(u_lo, p, 0).a + 1. / 8., 1.) : 0.;
    lo = vec4(a, still); hi = vec4(b, 1);
}
