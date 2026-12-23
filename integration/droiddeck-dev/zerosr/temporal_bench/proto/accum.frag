// One recursive, jitter-aware accumulator at the output size.
layout(location=0) uniform vec4 size; layout(location=1) uniform vec4 jit; layout(location=2) uniform vec4 st;
layout(binding=0) uniform sampler2D u_cur; layout(binding=1) uniform sampler2D u_hist; layout(binding=2) uniform sampler2D u_aux; layout(binding=3) uniform sampler2D u_flow;
layout(binding=4) uniform sampler2D u_lo; layout(binding=5) uniform sampler2D u_hi; layout(binding=6) uniform sampler2D u_spat;
layout(location=0) out vec4 hist;
#ifndef K
#define K 3.0        // narrowness of the sample kernel, per source pixel squared
#endif
#ifndef NMAX
#define NMAX 12.0    // samples the history may stand for
#endif
#ifndef LOSS
#define LOSS 1.0     // how fast the history forgets when a fractional move resamples it
#endif
#ifndef SPD
#define SPD 0.
#endif
#ifndef FSP
#define FSP 0.
#endif
#ifndef FIT
#define FIT .25
#endif
#ifndef CLAMP
#define CLAMP 2      // 0 none, 1 this frame's 3x3, 2 the held range
#endif
vec3 enc(vec3 c) { return vec3(dot(c, vec3(.25, .5, .25)), .5 * (c.r - c.b) + .5, dot(c, vec3(-.25, .5, -.25)) + .5); }
vec3 dec(vec3 c) { c.yz -= .5; return vec3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z); }
vec4 cubic(sampler2D t, vec2 p) {                                 // Catmull-Rom, five fetches
    vec2 s = size.zw, c = floor(p - .5) + .5, f = p - c, f2 = f * f, f3 = f2 * f;
    vec2 w0 = -.5*f3 + f2 - .5*f, w1 = 1.5*f3 - 2.5*f2 + 1., w3 = .5*f3 - .5*f2, w2 = 1. - w0 - w1 - w3, w12 = w1 + w2;
    vec2 a = (c - 1.) / s, b = (c + w2 / w12) / s, d = (c + 2.) / s;
    vec4 r = textureLod(t, b, 0.) * (w12.x*w12.y) + textureLod(t, vec2(a.x, b.y), 0.) * (w0.x*w12.y) + textureLod(t, vec2(d.x, b.y), 0.) * (w3.x*w12.y)
           + textureLod(t, vec2(b.x, a.y), 0.) * (w12.x*w0.y) + textureLod(t, vec2(b.x, d.y), 0.) * (w12.x*w3.y);
    return r / ((w12.x*w12.y) + (w0.x + w3.x)*w12.y + w12.x*(w0.y + w3.y));
}
void main() {
    vec2 p = gl_FragCoord.xy; vec4 mv = textureLod(u_flow, p / size.zw, 0.); if (st.z < .5) mv.zw = vec2(0, 1);
    bool over = texelFetch(u_lo, ivec2(p * size.xy / size.zw), 0).a > .45; if (over) mv = vec4(0);      // drawn over the scene: neither jittered nor moving
    vec2 s = p * size.xy / size.zw + jit.xy * mv.w;               // this frame shows the content of s0 at s0 + j, except where it is not jittered
    ivec2 c = ivec2(floor(s)), m = ivec2(size.xy) - 1; vec2 f = s - vec2(c) - .5;
    vec3 sum = vec3(0), soft = vec3(0), a = vec3(9), b = vec3(-9); float ws = 0., wq = 0., top = 0.;
    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {
        vec3 q = texelFetch(u_cur, clamp(c + ivec2(x, y), ivec2(0), m), 0).rgb; vec2 o = vec2(x, y) - f; float r = dot(o, o);
        float w = exp(-K * r), v = exp(-1.6 * r); if (over && texelFetch(u_lo, clamp(c + ivec2(x, y), ivec2(0), m), 0).a < .45) continue; sum += q * w; ws += w; soft += q * v; wq += v; top = max(top, w); vec3 e = enc(q); a = min(a, e); b = max(b, e);
    }
    vec3 now = sum / ws; soft /= wq;
    if (st.w > .5 && mv.w > .5) soft = texelFetch(u_spat, ivec2(p), 0).rgb;      // the spatial upscaler's own answer
    vec2 h = p + mv.xy;
    bool ok = st.x > .5 && all(greaterThan(h, vec2(1))) && all(lessThan(h, size.zw - 1.));
    vec3 res = soft; float n = top;
    if (ok) {
        vec4 H = cubic(u_hist, h); float cnt = max(textureLod(u_hist, h / size.zw, 0.).a, 0.);
        vec3 y = enc(max(H.rgb, 0.));
#if CLAMP == 2
        vec2 uv = s / size.xy; ivec2 z = c; a = texelFetch(u_lo, clamp(z, ivec2(0), m), 0).rgb; b = texelFetch(u_hi, clamp(z, ivec2(0), m), 0).rgb;
#endif
#if CLAMP > 0
        vec3 cl = clamp(y, a, b); float off = length((y - cl) * vec3(1, .7, .7)); y = cl; cnt *= 1. - smoothstep(.02, .20, off);
#endif
        vec2 q = fract(h - .5); q *= 1. - q; float v = length(mv.xy); cnt /= 1. + (LOSS * (q.x + q.y) + SPD * v) * cnt;
        cnt *= 1. - smoothstep(.5, 2., mv.z / (b.x - a.x + .03) / FIT * (1. + FSP * v));   // a move that does not explain the spot earns no trust
          // each resampling costs detail
        vec3 old = dec(y); float w = top; n = min(cnt + w, NMAX);
        vec3 fresh = mix(soft, now, clamp(cnt / 3., 0., 1.));
        res = mix(old, fresh, clamp(w / max(n, 1e-3), 0., 1.)); if (cnt < .05) res = soft;
    }
    hist = vec4(res, n);
}
