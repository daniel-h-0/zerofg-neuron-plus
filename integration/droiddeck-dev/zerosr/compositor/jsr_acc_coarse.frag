#version 450
#extension GL_EXT_control_flow_attributes : require

// Accumulator 2/8. Per tile of 16 x 16 source pixels: a full search over the
// neighbourhood at 1/16, then one ring at 1/8 and one at 1/4. And a second one that starts at
// 1/8 with half the reach: leaves and tree tops from above have no contrast left at 1/16.
// jsr_acc_pick.frag decides between them. Every move is a whole number of texels of its
// level, so the texels are gathered once and compared in registers: there are few tiles, and
// what takes time is waiting for reads.
// Out: both answers in texels of level 0, previous minus current.
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad for upscale.vert
    vec4 size;  // source w h, output w h
    vec4 jit;   // this frame's jitter in source pixels: content sits at +jit
    vec4 st;    // x: the history is usable, y: grid side, z: grid strength, w: per pass
    vec4 cfg;   // x: mode (2 split, 3 state map), y: sharpness
    vec4 er[3]; // jsr_acc_phase.frag
} pc;
layout(set = 0, binding = 0) uniform mediump sampler2D u_l1;
layout(set = 0, binding = 1) uniform mediump sampler2D u_l2;
layout(set = 0, binding = 2) uniform mediump sampler2D u_l3;
layout(set = 0, binding = 3) uniform sampler2D u_last;
layout(location = 0) out vec4 o;
const float PREF = .85;   // how much better a move must explain the tile than staying
const float MEAN = .5;    // share of a uniform change of light not held against a move
// Texels b - r and on, 2 k square, as W[y * 2 k + x].
#define WINDOW(W, t, b, r, k) { vec2 z = 1. / vec2(textureSize(t, 0)); \
    [[unroll]] for (int y = 0; y < k; y++) [[unroll]] for (int x = 0; x < k; x++) { \
        mediump vec4 g = textureGather(t, vec2(b - r + ivec2(x, y) * 2 + 1) * z, 1); \
        int i = (y * 2) * (2 * k) + x * 2; W[i] = g.w; W[i + 1] = g.z; W[i + 2 * k] = g.x; W[i + 2 * k + 1] = g.y; } }
// One ring around a move, by the 4 x 4 texels around the tile's middle.
void ring(mediump sampler2D t, float s, inout vec2 best, out float e) {
    ivec2 b = ivec2(round(gl_FragCoord.xy * 8. / s)), c = ivec2(round(best / s)), move = ivec2(0);
    mediump float cur[16], W[36];
    vec2 z = 1. / vec2(textureSize(t, 0));
    [[unroll]] for (int i = 0; i < 4; i++) {
        mediump vec4 g = textureGather(t, vec2(b + ivec2(i & 1, i >> 1) * 2 - 1) * z, 0);
        int k = (i >> 1) * 8 + (i & 1) * 2; cur[k] = g.w; cur[k + 1] = g.z; cur[k + 4] = g.x; cur[k + 5] = g.y;
    }
    WINDOW(W, t, b + c, 3, 3)
    e = 1e9;
    [[unroll]] for (int k = 0; k < 9; k++) {
        ivec2 d = ivec2(k % 3 - 1, k / 3 - 1);
        mediump float v[16], m = 0., a = 0.;
        [[unroll]] for (int i = 0; i < 16; i++) { v[i] = cur[i] - W[(i / 4 + d.y + 1) * 6 + i % 4 + d.x + 1]; m += v[i]; }
        m *= MEAN / 16.;
        [[unroll]] for (int i = 0; i < 16; i++) a += abs(v[i] - m);
        a *= 1. / 16.;
        if (k == 4) a = a * PREF - .0005;
        if (a < e) { e = a; move = d; }
    }
    best = vec2(c + move) * s;
}
// All moves of up to four texels at 1/8, by the 4 x 4 around the tile's middle.
vec2 fine_search() {
    ivec2 b = ivec2(round(gl_FragCoord.xy * 2.));
    mediump float cur[16], W[144];
    vec2 z = 1. / vec2(textureSize(u_l2, 0)), best = vec2(0);
    [[unroll]] for (int i = 0; i < 4; i++) {
        mediump vec4 g = textureGather(u_l2, vec2(b + ivec2(i & 1, i >> 1) * 2 - 1) * z, 0);
        int k = (i >> 1) * 8 + (i & 1) * 2; cur[k] = g.w; cur[k + 1] = g.z; cur[k + 4] = g.x; cur[k + 5] = g.y;
    }
    WINDOW(W, u_l2, b, 6, 6)
    float e = 1e9;
    [[unroll]] for (int y = 0; y < 9; y++) [[unroll]] for (int x = 0; x < 9; x++) {
        mediump float v[16], m = 0., a = 0.;
        [[unroll]] for (int i = 0; i < 16; i++) { v[i] = cur[i] - W[(y + i / 4) * 12 + x + i % 4]; m += v[i]; }
        m *= MEAN / 16.;
        [[unroll]] for (int i = 0; i < 16; i++) a += abs(v[i] - m);
        a *= 1. / 16.;
        if (a < e) { e = a; best = vec2(x - 4, y - 4) * 4.; }
    }
    return best;
}
void main() {
    ivec2 t = ivec2(gl_FragCoord.xy), n = textureSize(u_l3, 0) - 1;
    vec2 half_size = ceil(pc.size.xy * .5), best = vec2(0);
    mediump float cur[9], W[144];
    [[unroll]] for (int i = 0; i < 9; i++) cur[i] = texelFetch(u_l3, clamp(t + ivec2(i % 3 - 1, i / 3 - 1), ivec2(0), n), 0).r;
    WINDOW(W, u_l3, t, 5, 6)
    float e = 1e9;
    [[unroll]] for (int y = 0; y < 9; y++) [[unroll]] for (int x = 0; x < 9; x++) {
        mediump float v[9], m = 0., a = 0.;
        [[unroll]] for (int i = 0; i < 9; i++) { v[i] = cur[i] - W[(y + i / 3) * 12 + x + i % 3]; m += v[i]; }
        m *= MEAN / 9.;
        [[unroll]] for (int i = 0; i < 9; i++) a += abs(v[i] - m);
        a *= 1. / 9.;
        vec2 d = vec2(x - 4, y - 4);
        a = x == 4 && y == 4 ? a * PREF - .002 : a + .0004 * length(d);
        if (a < e) { e = a; best = d * 8.; }
    }
    if (pc.st.w > .5) {                                   // last frame's motion
        vec2 g = texelFetch(u_last, t, 0).xy * half_size / pc.size.zw;
        mediump float v[9], m = 0., a = 0.;
        [[unroll]] for (int i = 0; i < 9; i++) { v[i] = cur[i] - textureLod(u_l3, (vec2(t + ivec2(i % 3 - 1, i / 3 - 1)) + .5 + g / 8.) / vec2(n + 1), 0.).g; m += v[i]; }
        m *= MEAN / 9.;
        [[unroll]] for (int i = 0; i < 9; i++) a += abs(v[i] - m);
        a = a * (PREF / 9.) - .003;
        if (a < e) best = g;
    }
    ring(u_l2, 4., best, e);
    ring(u_l1, 2., best, e);
    vec2 near = fine_search();
    ring(u_l1, 2., near, e);
    o = vec4(best, near);
}
