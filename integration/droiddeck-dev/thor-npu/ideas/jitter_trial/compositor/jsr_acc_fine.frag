#version 450

// Accumulator 3/9. Per tile: the best of the neighbours' answers, last frame's and
// zero, then a damped least-squares refinement that has to pay for itself.
// Out: output pixels, previous minus current; residual; how well texture fixes it.
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad for upscale.vert
    vec4 size;  // source w h, output w h
    vec4 jit;   // this frame's jitter in source pixels: content sits at +jit
    vec4 st;    // x: the history is usable, y: grid side, z: grid strength, w: per pass
    vec4 cfg;   // x: mode (2 split, 3 state map), y: sharpness
    vec4 er[3]; // jsr_acc_phase.frag
} pc;
layout(set = 0, binding = 0) uniform sampler2D u_l0;
layout(set = 0, binding = 1) uniform sampler2D u_l1;
layout(set = 0, binding = 2) uniform sampler2D u_est;
layout(set = 0, binding = 3) uniform sampler2D u_last;
layout(set = 0, binding = 4) uniform sampler2D u_was;
layout(location = 0) out vec4 o;
layout(location = 1) out vec4 raw;   // the solver's answer before it has to earn its place, for the phase vote
const float PREF = .85, KEEP = .85;
const int SAD = 18, ITER = 2;
vec2 prior() {               // the label's error if nothing changed since the last frame
    int t = pc.st.y > 7.5 ? 0 : (int(texelFetch(u_was, ivec2(0), 0).z + .5) + int(pc.st.y + .5)) & 3;
    return t == 0 ? vec2(0) : pc.er[t - 1].xy;
}
vec2 half_size, j, uv[SAD];
mediump float cur[SAD];
float sad(vec2 d) {                                  // 24 source pixels square, every other sample
    mediump float e = 0.;
    d /= half_size;
    for (int i = 0; i < SAD; i++) e += abs(cur[i] - textureLod(u_l1, uv[i] + d, 0.).g);
    return e / float(SAD);
}
void main() {
    half_size = ceil(pc.size.xy * .5);
    j = (pc.jit.xy - prior()) * half_size / pc.size.xy;
    ivec2 t = ivec2(gl_FragCoord.xy), nt = textureSize(u_est, 0) - 1, n = textureSize(u_l1, 0) - 1;
    vec2 at = gl_FragCoord.xy * 8., best = vec2(0);
    ivec2 b = ivec2(at * .5);
    for (int i = 0; i < SAD; i++) {
        int y = i / 3;
        ivec2 q = clamp(b + ivec2(i % 3 * 2 - 3 + (y & 1), y - 3), ivec2(0), n);
        cur[i] = texelFetch(u_l1, q, 0).r;
        uv[i] = ((vec2(q) + .5) * 2. - j) / half_size;
    }
    float e = sad(best) * PREF - .001;
    for (int i = 0; i < (pc.st.w > .5 ? 10 : 9); i++) {
        vec2 d = i < 9 ? texelFetch(u_est, clamp(t + ivec2(i % 3 - 1, i / 3 - 1), ivec2(0), nt), 0).xy
                       : texelFetch(u_last, t, 0).xy * half_size / pc.size.zw;
        if (d == best && i != 4) continue;
        float k = sad(d) - (i == 4 ? .0003 : 0.);
        if (k < e) { e = k; best = d; }
    }
    vec2 d = best, h = 1. / half_size;
    float xx = 0., yy = 0., r2 = 0., first = 0.;
    n = textureSize(u_l0, 0) - 1; b = ivec2(at);
    for (int it = 0; it < ITER; it++) {
        float xy = 0.;
        vec2 r = vec2(0);
        xx = yy = r2 = 0.;
        for (int y = -6; y < 6; y++) for (int x = -6; x < 6; x++) {
            if (it == 0 && ((x + y) & 1) != 0) continue;         // half the samples will do for the first step
            ivec2 q = clamp(b + ivec2(x, y), ivec2(0), n);
            vec2 u = (vec2(q) + .5 - j + d) * h;
            float gx = .5 * (textureLod(u_l0, u + vec2(h.x, 0), 0.).g - textureLod(u_l0, u - vec2(h.x, 0), 0.).g);
            float gy = .5 * (textureLod(u_l0, u + vec2(0, h.y), 0.).g - textureLod(u_l0, u - vec2(0, h.y), 0.).g);
            float dt = texelFetch(u_l0, q, 0).r - textureLod(u_l0, u, 0.).g, w = 1. / (1. + 400. * dt * dt);
            xx += w * gx * gx; yy += w * gy * gy; xy += w * gx * gy;
            r += w * dt * vec2(gx, gy);
            r2 += dt * dt;
        }
        if (it == 0) first = 2. * r2;
        const float z = 2e-3;
        float a = xx + z, c = yy + z, det = a * c - xy * xy;
        r -= z * (d - best);
        vec2 s = vec2(c * r.x - xy * r.y, a * r.y - xy * r.x) / det;
        float m = length(s);
        d += m > 1. ? s / m : s;
        if (m < .01) break;
    }
    raw = vec4(d * pc.size.zw / half_size, distance(d, best) > 3. ? 0. : min(xx, yy), sqrt(r2 / 144.));
    if (distance(d, best) > 3. || r2 > KEEP * first) d = best;
    o = vec4(d * pc.size.zw / half_size, sqrt(r2 / 144.), min(xx, yy));
}
