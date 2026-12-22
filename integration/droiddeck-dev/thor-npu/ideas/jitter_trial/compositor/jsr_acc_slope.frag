#version 450
#extension GL_EXT_control_flow_attributes : require

// Accumulator 4/8, first half. What a least-squares step from the motion found so far is
// made of, for 2 x 2 texels of level 0: the slopes' products and the misfit's, robustly
// weighted. The next pass adds up a tile's 4 x 4 of these and takes the step.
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
void main() {
    vec2 h = 1. / ceil(pc.size.xy * .5), at = gl_FragCoord.xy * 4. - (pc.jit.xy - prior()) / (pc.size.xy * h) + texelFetch(u_from, ivec2(gl_FragCoord.xy) >> 1, 0).xy;
    // The four texels around each sample give its value and its slopes. All four samples lie
    // alike between their own.
    vec2 f = fract(at), to = floor(at) * h;
    a = vec4(0); b = vec4(0);
    [[unroll]] for (int k = 0; k < 4; k++) {
      vec2 o = vec2(k & 1, k >> 1) * 2. - 1.;
      vec4 c = textureGather(u_l0, (gl_FragCoord.xy * 4. + o) * h, 0).wzxy;
      [[unroll]] for (int i = 0; i < 4; i++) {
        vec4 g = textureGather(u_base, to + (o + vec2(i & 1, i >> 1)) * h, 0);
        vec2 x = mix(vec2(g.w, g.z - g.w), vec2(g.x, g.y - g.x), f.y);      // on the left; the slope along x
        vec2 d = vec2(x.y, mix(g.x - g.w, g.y - g.z, f.x));
        float dt = c[i] - x.x - x.y * f.x, w = 1. / (1. + 400. * dt * dt);
        a += vec4(w * d.x * d.x, w * d.y * d.y, w * d.x * d.y, dt * dt);
        b.xy += w * dt * d;
    } }
    a *= .0625 * SCALE; b *= .0625 * SCALE;
}
