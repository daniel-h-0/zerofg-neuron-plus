// Output: the history with the softness of its resampling taken back, as far as the
// samples behind it carry detail. Limited to the range of its neighbours.
layout(location=0) uniform vec4 size; layout(binding=0) uniform sampler2D u_h; layout(location=0) out vec4 col;
#ifndef SHARP
#define SHARP .6
#endif
#ifndef OVER
#define OVER .1
#endif
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy), m = ivec2(size.zw) - 1; vec4 c = texelFetch(u_h, p, 0);
    vec3 a = texelFetch(u_h, max(p - ivec2(0, 1), ivec2(0)), 0).rgb, b = texelFetch(u_h, max(p - ivec2(1, 0), ivec2(0)), 0).rgb, d = texelFetch(u_h, min(p + ivec2(1, 0), m), 0).rgb, e = texelFetch(u_h, min(p + ivec2(0, 1), m), 0).rgb;
    vec3 lo = min(min(a, b), min(d, e)), hi = max(max(a, b), max(d, e)), r = hi - lo;
    float s = SHARP * smoothstep(.5, 3., c.a);
    vec3 o = c.rgb + s * (c.rgb - .25 * (a + b + d + e));
    col = vec4(clamp(o, min(lo, c.rgb) - OVER * r, max(hi, c.rgb) + OVER * r), 1);
}
