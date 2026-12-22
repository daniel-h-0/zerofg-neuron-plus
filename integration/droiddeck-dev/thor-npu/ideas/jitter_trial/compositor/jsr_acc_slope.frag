#version 450
#extension GL_EXT_control_flow_attributes : require

// Accumulator 4/8, first half. What a least-squares step from the motion found so far is
// made of, for 2 x 2 texels of level 0: the slopes' products and the misfit's, robustly
// weighted. The next pass adds up a tile's 4 x 4 of these and takes the step.
// Both pictures are softened first (1 2 1 each way). A frame has one sample a pixel and jagged
// edges, and the slope of a jag says little about where the edge is: without this the motion came
// out .16 to .6 output pixels wrong, now .06 to .12, and what is accumulated in motion hangs on it.
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad for upscale.vert
    vec4 size;  // source w h, output w h
    vec4 jit;   // this frame's jitter in source pixels: content sits at +jit
    vec4 st;    // x: the history is usable, y: rotation the caller has added since, 8 to forget, z: per pass, w: last frame's motion is known
    vec4 cfg;   // x: mode (2 split, 3 state map), y: sharpness
    vec4 er[3]; // jsr_acc_phase.frag
} pc;
layout(set = 0, binding = 0) uniform sampler2D u_l0;
layout(set = 0, binding = 1) uniform sampler2D u_base;
layout(set = 0, binding = 2) uniform sampler2D u_from;
layout(set = 0, binding = 3) uniform sampler2D u_was;
layout(location = 0) out vec4 a;     // xx, yy, xy, misfit squared; all by SCALE
layout(location = 1) out vec4 b;     // x, y
const float SCALE = 64.;
vec2 prior() {               // the label's error if nothing changed since the last frame
    int t = pc.st.y > 7.5 ? 0 : (int(texelFetch(u_was, ivec2(0), 0).z + .5) + int(pc.st.y + .5)) & 3;
    return t == 0 ? vec2(0) : pc.er[t - 1].xy;
}
// n x n texels around a corner between four, as W[y * n + x].
#define WINDOW(W, t, corner, n) { [[unroll]] for (int y = 0; y < n; y += 2) [[unroll]] for (int x = 0; x < n; x += 2) { \
        vec4 g = textureGather(t, (corner + vec2(x, y) + 1. - .5 * float(n)) * h, 0); \
        int i = y * n + x; W[i] = g.w; W[i + 1] = g.z; W[i + n] = g.x; W[i + n + 1] = g.y; } }
#define SOFT(W, n, x, y) (.0625 * (W[(y) * n + (x)] + W[(y) * n + (x) + 2] + W[((y) + 2) * n + (x)] + W[((y) + 2) * n + (x) + 2]) + \
        .125 * (W[(y) * n + (x) + 1] + W[((y) + 1) * n + (x)] + W[((y) + 1) * n + (x) + 2] + W[((y) + 2) * n + (x) + 1]) + .25 * W[((y) + 1) * n + (x) + 1])
void main() {
    vec2 h = 1. / ceil(pc.size.xy * .5), at = gl_FragCoord.xy * 4. - (pc.jit.xy - prior()) / (pc.size.xy * h) + texelFetch(u_from, ivec2(gl_FragCoord.xy) >> 1, 0).xy;
    // 4 x 4 samples of this frame, and in the other picture the texels they lie between: all of
    // them alike, as far along as f says.
    vec2 f = fract(at);
    float C[36], P[64], B[25];
    WINDOW(C, u_l0, gl_FragCoord.xy * 4., 6)
    WINDOW(P, u_base, floor(at) + 1., 8)
    [[unroll]] for (int i = 0; i < 25; i++) B[i] = SOFT(P, 8, i % 5, i / 5);
    a = vec4(0); b = vec4(0);
    [[unroll]] for (int i = 0; i < 16; i++) {
        int k = i / 4 * 5 + i % 4;
        vec2 x = mix(vec2(B[k], B[k + 1] - B[k]), vec2(B[k + 5], B[k + 6] - B[k + 5]), f.y);      // on the left; the slope along x
        vec2 d = vec2(x.y, mix(B[k + 5] - B[k], B[k + 6] - B[k + 1], f.x));
        float dt = SOFT(C, 6, i % 4, i / 4) - x.x - x.y * f.x, w = 1. / (1. + 400. * dt * dt);
        a += vec4(w * d.x * d.x, w * d.y * d.y, w * d.x * d.y, dt * dt);
        b.xy += w * dt * d;
    }
    a *= .0625 * SCALE; b *= .0625 * SCALE;
}
