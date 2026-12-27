// The accumulator's push constants (struct pc_acc in jsr_acc.h), for the passes that settle the phase and
// the motion. st is what jsr_acc_run sets for all of them.
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad for upscale.vert
    vec4 size;  // source w h, output w h
    vec4 jit;   // this frame's jitter in source pixels: content sits at +jit
    vec4 st;    // x: the history is usable, y: rotation the caller has added since, 8 to forget, w: last frame's motion is known
    vec4 cfg;   // x: mode (2 split, 3 state map)
    vec4 er[3]; // xy: the label's error if the picture is 1, 2, 3 phases on; zw: the same for the last frame's
} pc;
#ifdef JSR_WAS   // the binding of the last frame's jsr_acc_phase.frag
layout(set = 0, binding = JSR_WAS) uniform sampler2D u_was;
vec2 prior() {               // the label's error if nothing changed since the last frame
    int t = pc.st.y > 7.5 ? 0 : (int(texelFetch(u_was, ivec2(0), 0).z + .5) + int(pc.st.y + .5)) & 3;
    return t == 0 ? vec2(0) : pc.er[t - 1].xy;
}
#else
vec2 cur(int t) { return t == 0 ? vec2(0) : pc.er[t - 1].xy; }
vec2 old(int t) { return t == 0 ? vec2(0) : pc.er[t - 1].zw; }
#endif
