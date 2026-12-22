#version 450

// Accumulator 3/8. Per tile, the best of what jsr_acc_cost.frag asked about, in texels of level 0.
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad for upscale.vert
    vec4 size;  // source w h, output w h
    vec4 jit;   // this frame's jitter in source pixels: content sits at +jit
    vec4 st;    // x: the history is usable, y: rotation the caller has added since, 8 to forget, z: per pass, w: last frame's motion is known
    vec4 cfg;   // x: mode (2 split, 3 state map), y: sharpness
    vec4 er[3]; // jsr_acc_phase.frag
} pc;
layout(set = 0, binding = 0) uniform sampler2D u_a;
layout(set = 0, binding = 1) uniform sampler2D u_est;
layout(set = 0, binding = 2) uniform sampler2D u_last;
layout(set = 0, binding = 3) uniform sampler2D u_b;
layout(location = 0) out vec4 o;
const float PREF = .85;      // how much better a move must explain the tile than staying
const float STAY = .8;       // and a new answer than last frame's, which is a finer one
const float NEXT = .95;      // and a neighbour's than this tile's own
void main() {
    vec2 z = 1. / vec2(textureSize(u_a, 0)), u = gl_FragCoord.xy * 4. * z;
    ivec2 t = ivec2(gl_FragCoord.xy);
    #define SUM(s) (.25 * (textureLod(s, u - z, 0.) + textureLod(s, u + z, 0.) + textureLod(s, u + vec2(z.x, -z.y), 0.) + textureLod(s, u + vec2(-z.x, z.y), 0.)))
    vec4 a = SUM(u_a), b = SUM(u_b);
    float e = a.x * PREF - .001;
    vec2 best = vec2(0);
    if (pc.st.w > .5 && a.y < e) { e = a.y; best = texelFetch(u_last, t, 0).xy * ceil(pc.size.xy * .5) / pc.size.zw; }
    vec2 k = ceil(pc.size.xy * .5) / pc.size.zw;
    ivec2 n = textureSize(u_last, 0) - 1, x = pc.jit.x > 0. ? ivec2(2, 0) : ivec2(1, 1), y = pc.jit.x > 0. ? ivec2(0, 2) : ivec2(1, -1);
    if (pc.st.w > .5) for (int i = 0; i < 4; i++) if (b[i] < e * NEXT) {
        e = b[i]; best = texelFetch(u_last, clamp(t + (i < 2 ? x : y) * (1 - 2 * (i & 1)), ivec2(0), n), 0).xy * k;
    }
    vec4 est = texelFetch(u_est, t, 0);
    if (min(a.z, a.w) < e * STAY) best = a.z < a.w ? est.xy : est.zw;
    o = vec4(best, 0, 0);
}
