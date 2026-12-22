#version 450

// Accumulator 3/8, first half. How well do a few motions explain a tile? There are few
// tiles and many samples, and reads are fast only where neighbours read neighbours: so
// the samples are pixels of their own here, 4 x 4 to a tile, and the next pass adds them up.
// Asked: nothing, last frame's motion, this tile's two answers; and what four tiles around it did
// in the last frame, other ones every other time: once some tile has found the motion of a
// surface it spreads.
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad for upscale.vert
    vec4 size;  // source w h, output w h
    vec4 jit;   // this frame's jitter in source pixels: content sits at +jit
    vec4 st;    // x: the history is usable, y: rotation the caller has added since, 8 to forget, z: per pass, w: last frame's motion is known
    vec4 cfg;   // x: mode (2 split, 3 state map), y: sharpness
    vec4 er[3]; // jsr_acc_phase.frag
} pc;
layout(set = 0, binding = 0) uniform mediump sampler2D u_l1;
layout(set = 0, binding = 1) uniform sampler2D u_est;
layout(set = 0, binding = 2) uniform sampler2D u_last;
layout(set = 0, binding = 3) uniform sampler2D u_was;
layout(location = 0) out mediump vec4 a;
layout(location = 1) out mediump vec4 b;
vec2 prior() {               // the label's error if nothing changed since the last frame
    int t = pc.st.y > 7.5 ? 0 : (int(texelFetch(u_was, ivec2(0), 0).z + .5) + int(pc.st.y + .5)) & 3;
    return t == 0 ? vec2(0) : pc.er[t - 1].xy;
}
void main() {
    // Both pictures are jittered, each its own way.
    vec2 seen = pc.jit.zw - (pc.st.y > 7.5 ? vec2(0) : texelFetch(u_was, ivec2(0), 0).xy);
    vec2 h = 1. / ceil(pc.size.xy * .5), at = (gl_FragCoord.xy * 2. - (pc.jit.xy - prior() - seen) / (pc.size.xy * h)) * h;
    ivec2 t = ivec2(gl_FragCoord.xy) >> 2;
    mediump float c = texelFetch(u_l1, ivec2(gl_FragCoord.xy), 0).r;
    vec4 est = texelFetch(u_est, t, 0) * h.xyxy;
    a = abs(c - vec4(textureLod(u_l1, at, 0.).g,
                     textureLod(u_l1, at + texelFetch(u_last, t, 0).xy / pc.size.zw, 0.).g,
                     textureLod(u_l1, at + est.xy, 0.).g, textureLod(u_l1, at + est.zw, 0.).g));
    ivec2 n = textureSize(u_last, 0) - 1, x = pc.jit.x > 0. ? ivec2(2, 0) : ivec2(1, 1), y = pc.jit.x > 0. ? ivec2(0, 2) : ivec2(1, -1);
    #define DID(d) textureLod(u_l1, at + texelFetch(u_last, clamp(t + d, ivec2(0), n), 0).xy / pc.size.zw, 0.).g
    b = abs(c - vec4(DID(x), DID(-x), DID(y), DID(-y)));
}
