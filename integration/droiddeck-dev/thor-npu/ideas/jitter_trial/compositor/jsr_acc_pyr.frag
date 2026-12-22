#version 450

// Accumulator 1/8. Luma at half size, of this frame (R, still jittered), and from level 1 on of
// the accumulated picture as well (G, anti-aliased, does not drift; at level 0 it is an image of
// its own, which jsr_acc_half.frag keeps).
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad for upscale.vert
    vec4 size;  // source w h, output w h
    vec4 jit;   // this frame's jitter in source pixels: content sits at +jit
    vec4 st;    // x: the history is usable, y: grid side, z: grid strength, w: per pass
    vec4 cfg;   // x: mode (2 split, 3 state map), y: sharpness
} pc;
layout(set = 0, binding = 0) uniform sampler2D u_a;
layout(set = 0, binding = 1) uniform sampler2D u_b;
layout(location = 0) out vec2 o;
void main() {
    vec2 u = gl_FragCoord.xy * 2. / (pc.st.w < .5 ? ceil(pc.size.xy * .5) * 2. : vec2(textureSize(u_a, 0)));
    vec4 a = textureLod(u_a, u, 0.);
    o = pc.st.w < .5 ? vec2(dot(a.rgb, vec3(.25, .5, .25)), 0) : pc.st.w < 1.5 ? vec2(a.r, textureLod(u_b, u, 0.).r) : a.rg;
}
