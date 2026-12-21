#version 450

// Accumulator 2/9. Per 16-pixel tile: where this neighbourhood was in the
// accumulated picture, in half-size texels, previous minus current. The jitter
// label is taken out here, so a still picture reads zero in every phase.
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad for upscale.vert
    vec4 size;  // source w h, output w h
    vec4 jit;   // this frame's jitter in source pixels: content sits at +jit
    vec4 st;    // x: the history is usable, y: grid side, z: grid strength, w: per pass
    vec4 cfg;   // x: mode (2 split, 3 state map), y: sharpness
    vec4 er[3]; // jsr_acc_phase.frag
} pc;
layout(set = 0, binding = 0) uniform sampler2D u_l1;
layout(set = 0, binding = 1) uniform sampler2D u_l2;
layout(set = 0, binding = 2) uniform sampler2D u_l3;
layout(set = 0, binding = 3) uniform sampler2D u_last;
layout(set = 0, binding = 4) uniform sampler2D u_was;
layout(location = 0) out vec4 o;
const float PREF = .85;   // how much better a move must explain the tile than staying
const float MEAN = .5;    // share of a uniform change of light not held against a move
vec2 prior() {               // the label's error if nothing changed since the last frame
    int t = pc.st.y > 7.5 ? 0 : (int(texelFetch(u_was, ivec2(0), 0).z + .5) + int(pc.st.y + .5)) & 3;
    return t == 0 ? vec2(0) : pc.er[t - 1].xy;
}
vec2 half_size, j, at;
// The tile's samples of one level, read once for all moves tried there.
vec2 uv[13];
mediump float cur[13];
void load(sampler2D t, float s, int r) {
    ivec2 n = textureSize(t, 0) - 1, b = ivec2(at / s);
    int i = 0;
    for (int y = -r; y <= r; y++) for (int x = -r; x <= r; x++) {
        if (r > 1 && ((x + y) & 1) != 0) continue;       // every other one of a 5 x 5
        ivec2 q = clamp(b + ivec2(x, y), ivec2(0), n);
        cur[i] = texelFetch(t, q, 0).r;
        uv[i++] = ((vec2(q) + .5) * s - j) / half_size;
    }
}
float sad(sampler2D t, vec2 d, int n) {
    mediump float e = 0., m = 0., v[13];
    d /= half_size;
    for (int i = 0; i < n; i++) { v[i] = cur[i] - textureLod(t, uv[i] + d, 0.).g; m += v[i]; }
    m *= MEAN / float(n);
    for (int i = 0; i < n; i++) e += abs(v[i] - m);
    return e / float(n);
}
void main() {
    half_size = ceil(pc.size.xy * .5);
    j = (pc.jit.xy - prior()) * half_size / pc.size.xy;
    at = gl_FragCoord.xy * 8.;
    vec2 best = vec2(0);
    load(u_l3, 8., 1);
    float e = sad(u_l3, best, 9) * PREF - .002, k;
    if (pc.st.w > .5) {
        vec2 g = texelFetch(u_last, ivec2(gl_FragCoord.xy), 0).xy * half_size / pc.size.zw;
        k = sad(u_l3, g, 9) * PREF - .003;
        if (k < e) { e = k; best = g; }
    }
    for (int y = -4; y <= 4; y++) for (int x = -4; x <= 4; x++) {
        vec2 d = vec2(x, y) * 8.;
        k = sad(u_l3, d, 9) + .0004 * length(vec2(x, y));
        if (k < e) { e = k; best = d; }
    }
    vec2 c = best;
    load(u_l2, 4., 2);
    e = sad(u_l2, c, 13) * PREF - .0005;
    for (int i = 0; i < 9; i++) if (i != 4) {
        vec2 d = c + vec2(i % 3 - 1, i / 3 - 1) * 4.;
        k = sad(u_l2, d, 13);
        if (k < e) { e = k; best = d; }
    }
    c = best;
    load(u_l1, 2., 2);
    e = sad(u_l1, c, 13) * PREF - .0005;
    for (int i = 0; i < 9; i++) if (i != 4) {
        vec2 d = c + vec2(i % 3 - 1, i / 3 - 1) * 2.;
        k = sad(u_l1, d, 13);
        if (k < e) { e = k; best = d; }
    }
    o = vec4(best, e, 0);
}
