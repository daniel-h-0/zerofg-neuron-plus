#version 450

// Accumulator 8/9. One recursive picture at the output size. Each frame adds its
// samples where its jitter put them; alpha counts the samples a pixel stands for.
// Whatever lowers trust lowers the count, and a low count shows the spatial answer
// of this frame alone: that is all there is after a cut, or where motion fails.
// A negative count marks a pixel at a letter of the display: its history holds the
// letter's colour, which must not travel with the scene that moves on behind it.
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad for upscale.vert
    vec4 size;  // source w h, output w h
    vec4 jit;   // this frame's jitter in source pixels: content sits at +jit
    vec4 st;    // x: the history is usable, y: grid side, z: grid strength, w: per pass
    vec4 cfg;   // x: mode (2 split, 3 state map), y: sharpness
} pc;
layout(set = 0, binding = 0) uniform sampler2D u_cur;
layout(set = 0, binding = 1) uniform sampler2D u_hist;
layout(set = 0, binding = 2) uniform sampler2D u_flow;
layout(set = 0, binding = 3) uniform sampler2D u_lo;
layout(set = 0, binding = 4) uniform sampler2D u_hi;
layout(set = 0, binding = 5) uniform sampler2D u_res;
layout(set = 0, binding = 6) uniform sampler2D u_phase;
layout(location = 0) in vec2 fragTexCoord;
layout(location = 0) out vec4 hist;
const float K = 2.;       // narrowness of the sample kernel, per source pixel squared
const float W0 = .5;      // weight of a frame while its spatial answer stands in: as good in every phase
const float NMAX = 16.;   // samples the history may stand for
const float LOSS = 1.8;   // forgetting when a fractional move resamples the history
const float SPD = .1;     // forgetting per output pixel moved
const float CALM = .15;   // share of a plain average: without it a still picture grows sharper than the scene for ever
const float FIT = .12;    // misfit, relative to the local range, at which trust ends
#ifdef JSR_HTP_CELLS
layout(set = 1, binding = 0) uniform samplerBuffer u_cells;
// The NPU's output order (jitter_sr.frag, cell_index).
uint cell_index(ivec2 op) {
    uvec2 p = uvec2(op);
    if (pc.st.y < 3.5) { uvec2 c = (p * 1366u) >> 12u; return c.y * 5751u + c.x * 6u + p.y * 3u + p.x; }
    return (p.y >> 2u) * 7664u + (p.x >> 2u) * 12u + p.y * 4u + p.x;
}
#endif
float residual(ivec2 op) {
    if (pc.st.y < 2.5) return 0.;
#ifdef JSR_HTP_CELLS
    float raw = texelFetch(u_cells, int(cell_index(op))).r;
#else
    float raw = texelFetch(u_res, op, 0).r;
#endif
    return (raw * 255. - 128.) * (.46 / 127.) * pc.st.z;
}
float max3(vec3 v) { return max(v.r, max(v.g, v.b)); }
vec3 enc(vec3 c) { return vec3(dot(c, vec3(.25, .5, .25)), .5 * (c.r - c.b) + .5, dot(c, vec3(-.25, .5, -.25)) + .5); }
vec3 dec(vec3 c) { c.yz -= .5; return vec3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z); }
void taps(vec2 p, out vec2 a, out vec2 b, out vec2 d, out vec2 w0, out vec2 w12, out vec2 w3) {   // Catmull-Rom in five fetches
    vec2 c = floor(p - .5) + .5, f = p - c, f2 = f * f, f3 = f2 * f;
    w0 = -.5 * f3 + f2 - .5 * f; w3 = .5 * f3 - .5 * f2;
    vec2 w1 = 1.5 * f3 - 2.5 * f2 + 1., w2 = 1. - w0 - w1 - w3;
    w12 = w1 + w2; a = c - 1.; b = c + w2 / w12; d = c + 2.;
}
// ZeroSR's spatial picture of one frame, as jitter_sr.frag draws it, read at s.
vec3 spatial(vec2 s) {
    vec2 a, b, d, w0, w1, w3, k = 1. / pc.size.xy;
    taps(s, a, b, d, w0, w1, w3);
    vec3 c0 = textureLod(u_cur, vec2(b.x, a.y) * k, 0.).rgb, c1 = textureLod(u_cur, vec2(a.x, b.y) * k, 0.).rgb;
    vec3 c2 = textureLod(u_cur, b * k, 0.).rgb;
    vec3 c3 = textureLod(u_cur, vec2(d.x, b.y) * k, 0.).rgb, c4 = textureLod(u_cur, vec2(b.x, d.y) * k, 0.).rgb;
    float s0 = w1.x * w0.y, s1 = w0.x * w1.y, s2 = w1.x * w1.y, s3 = w3.x * w1.y, s4 = w1.x * w3.y;
    vec3 sum = (c0 * s0 + c1 * s1 + c2 * s2 + c3 * s3 + c4 * s4) / max(s0 + s1 + s2 + s3 + s4, 1e-4);
    vec3 mn = min(c2, min(min(c0, c1), min(c3, c4))), mx = max(c2, max(max(c0, c1), max(c3, c4)));
    float iso = min(max3(abs(c2 - .5 * (c1 + c3))), max3(abs(c2 - .5 * (c0 + c4))));
    ivec2 op = clamp(ivec2(s * pc.size.zw / pc.size.xy), ivec2(0), ivec2(pc.size.zw) - 1);
    return clamp(clamp(sum, mn, mx) + residual(op) * (1. - .95 * smoothstep(.025, .085, iso)), 0., 1.);
}
void main() {
    vec2 p = gl_FragCoord.xy, s = p * pc.size.xy / pc.size.zw;
    ivec2 m = ivec2(pc.size.xy) - 1, at = ivec2(s);
    // What is drawn over the scene is neither jittered nor moving. Where nothing around
    // moves against the local contrast, this frame is already right in place: letters,
    // their soft edges, and what shows between them.
    ivec4 near = ivec4(textureGather(u_lo, s / pc.size.xy, 3).wzxy * 255. + .5);     // jsr_acc_box.frag
    int any4 = near.x | near.y | near.z | near.w;
    float mark = (any4 & 96) != 0 ? -1. : 1.;
    vec4 g4 = textureGather(u_hi, s / pc.size.xy, 3);
    if (max(max(g4.x, g4.y), max(g4.z, g4.w)) < .2) { hist = vec4(spatial(s), .5 * mark); return; }
    // Before a moving background, letters are a layer of their own. It covers what a
    // bilinear filter says. Other still texels are sky beside a wire, say: that part of
    // the picture stands still too, but the scene goes on right next to it.
    vec3 disp = vec3(0);
    float cover = 0.;
    vec2 g = s - .5;
    ivec2 b0 = ivec2(floor(g));
    g -= vec2(b0);
    if ((any4 & 16) != 0) for (int i = 0; i < 4; i++) {
        ivec2 o = ivec2(i & 1, i >> 1), q = clamp(b0 + o, ivec2(0), m);
        float w = (o.x == 1 ? g.x : 1. - g.x) * (o.y == 1 ? g.y : 1. - g.y);
        if ((near[i] & 16) == 0) continue;
        disp += w * texelFetch(u_cur, q, 0).rgb; cover += w;
    }
    s += pc.jit.xy - texelFetch(u_phase, ivec2(0), 0).xy;                                          // this frame shows the content of s at s + jit
    vec3 mv = vec3(0);
    if (pc.st.x > .5) {
        ivec2 nf = textureSize(u_flow, 0);
        mv = texelFetch(u_flow, clamp(ivec2(p * vec2(nf) / pc.size.zw), ivec2(0), nf - 1), 0).xyz;
    }
    vec2 h = p + mv.xy;
    bool ok = pc.st.x > .5 && all(greaterThan(h, vec2(1))) && all(lessThan(h, pc.size.zw - 1.));
    if (!ok || (pc.cfg.x > 1.5 && pc.cfg.x < 2.5 && fragTexCoord.x < .5)) { hist = vec4(spatial(s) * (1. - cover) + disp, .5 * mark); return; }

    // The four samples around this spot, and what the history says of each of them at
    // its own place. Only the difference is news: a still picture that agrees with every
    // phase stays as it is, and an edge does not lean towards the nearest sample.
    ivec2 c = ivec2(floor(s - .5));
    vec2 f = s - .5 - vec2(c), k = 1. / pc.size.zw;
    vec3 now = vec3(0), was = vec3(0);
    float ws = 0., top = 0.;
    for (int i = 0; i < 4; i++) {
        ivec2 z = ivec2(i & 1, i >> 1), q = clamp(c + z, ivec2(0), m);
        vec2 o = vec2(z) - f;
        float w = exp(-K * dot(o, o));
        if (cover > 0. && (int(texelFetch(u_lo, q, 0).a * 255. + .5) & 16) != 0) w *= .02;     // the other layer
        now += texelFetch(u_cur, q, 0).rgb * w;
        was += textureLod(u_hist, (h + o * pc.size.zw / pc.size.xy) * k, 0.).rgb * w;
        ws += w; top = max(top, w);
    }
    now /= max(ws, 1e-4); was /= max(ws, 1e-4);

    vec2 a, b, d, w0, w1, w3;
    taps(h, a, b, d, w0, w1, w3);
    vec4 mid = textureLod(u_hist, b * k, 0.);
    vec4 l = textureLod(u_hist, vec2(a.x, b.y) * k, 0.), r = textureLod(u_hist, vec2(d.x, b.y) * k, 0.);
    vec4 u = textureLod(u_hist, vec2(b.x, a.y) * k, 0.), v = textureLod(u_hist, vec2(b.x, d.y) * k, 0.);
    vec3 H = mid.rgb * (w1.x * w1.y) + l.rgb * (w0.x * w1.y) + r.rgb * (w3.x * w1.y) + u.rgb * (w1.x * w0.y) + v.rgb * (w1.x * w3.y);
    H /= (w1.x * w1.y) + (w0.x + w3.x) * w1.y + w1.x * (w0.y + w3.y);
    float cnt = abs(mid.a);
    if (dot(mv.xy, mv.xy) > .5 && min(mid.a, min(min(l.a, r.a), min(u.a, v.a))) < 0.) cnt = 0.;
    c = clamp(ivec2(floor(s)), ivec2(0), m);
    vec3 y = enc(max(H, 0.)), lo = texelFetch(u_lo, c, 0).rgb, hi = texelFetch(u_hi, c, 0).rgb, cl = clamp(y, lo, hi);
    cnt *= 1. - smoothstep(.02, .20, length((y - cl) * vec3(1, .7, .7)));    // it did not look like this lately
    vec2 q = fract(h - .5);
    q *= 1. - q;
    cnt /= 1. + (LOSS * (q.x + q.y) + SPD * length(mv.xy)) * cnt;            // each resampling costs detail
    cnt *= 1. - smoothstep(FIT * .5, FIT * 2., mv.z / (hi.x - lo.x + .03));  // a move that does not explain the spot earns no trust
    float t = clamp(cnt / 3., 0., 1.), w = mix(W0, top, t), n = min(cnt + w, NMAX);
    vec3 old = dec(cl), next = old + now - mix(was, old, CALM);
    if (t < 1.) next = mix(spatial(s), next, t);
    vec3 scene = cnt < .05 ? next : mix(old, next, clamp(w / max(n, 1e-3), 0., 1.));
    hist = vec4(scene * (1. - cover) + disp, n * mark);
}
