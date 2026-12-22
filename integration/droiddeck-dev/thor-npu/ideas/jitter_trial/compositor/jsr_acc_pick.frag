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
layout(location = 0) out vec4 o;
const float PREF = .85;      // how much better a move must explain the tile than staying
const float STAY = .8;       // and a new answer than last frame's, which is a finer one
void main() {
    vec2 z = 1. / vec2(textureSize(u_a, 0)), u = gl_FragCoord.xy * 4. * z;
    ivec2 t = ivec2(gl_FragCoord.xy);
    vec4 a = .25 * (textureLod(u_a, u - z, 0.) + textureLod(u_a, u + z, 0.) + textureLod(u_a, u + vec2(z.x, -z.y), 0.) + textureLod(u_a, u + vec2(-z.x, z.y), 0.));
    float e = a.x * PREF - .001;
    vec2 best = vec2(0);
    if (pc.st.w > .5 && a.y < e) { e = a.y; best = texelFetch(u_last, t, 0).xy * ceil(pc.size.xy * .5) / pc.size.zw; }
    if (a.z < e * STAY) best = texelFetch(u_est, t, 0).xy;
    o = vec4(best, 0, 0);
}
