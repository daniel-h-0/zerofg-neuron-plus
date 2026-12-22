#version 450
#extension GL_EXT_control_flow_attributes : require

// Accumulator 4/8. A damped least-squares step for each tile, taken twice. Built with
// JSR_VOTE for the second: the result then has to pay for itself, and each tile says which
// phases of the jitter it speaks for (jsr_acc_phase.frag).
// The eight tiles around are asked as well, each from where it began itself, and count for less
// the further from here that was: one tile alone has too little in it to be exact.
// Out: the first time, texels of level 0 and the misfit before it. Then output pixels,
// previous minus current; residual; how well texture fixes it.
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad for upscale.vert
    vec4 size;  // source w h, output w h
    vec4 jit;   // this frame's jitter in source pixels: content sits at +jit
    vec4 st;    // x: the history is usable, y: rotation the caller has added since, 8 to forget, z: per pass, w: last frame's motion is known
    vec4 cfg;   // x: mode (2 split, 3 state map), y: sharpness
    vec4 er[3]; // jsr_acc_phase.frag
} pc;
layout(set = 0, binding = 0) uniform sampler2D u_a;
layout(set = 0, binding = 1) uniform sampler2D u_b;
layout(set = 0, binding = 2) uniform sampler2D u_pick;
layout(location = 0) out vec4 o;
#ifdef JSR_VOTE
layout(set = 0, binding = 3) uniform sampler2D u_step;
layout(set = 0, binding = 4) uniform sampler2D u_last;
layout(set = 0, binding = 5) uniform sampler2D u_was;
layout(set = 0, binding = 6) uniform sampler2D u_turn;
layout(location = 1) out vec4 now;   // speaks for phase 0 to 3 being shown
layout(location = 2) out vec4 ago;   // the same if it has been so for a while
layout(location = 3) out vec4 all;   // speaks at all; stands still as the last picture did; zw: how much further than the last motion it went
const float MIX = .5;                // jsr_acc_phase.frag
const float NEAR = .2;               // source pixels within which a tile speaks for a phase; two phases lie .56 apart
const float PACE = .15;              // by this share a frame may take longer or shorter than the last
vec2 cur(int t) { return t == 0 ? vec2(0) : pc.er[t - 1].xy; }
vec2 old(int t) { return t == 0 ? vec2(0) : pc.er[t - 1].zw; }
#endif
const float BESIDE = .5;             // what a tile next to this one counts, one at a corner that squared
const float KEEP = .85, SCALE = 64., SUM = 144. / SCALE, DAMP = 1e-4;
void main() {
    vec2 z = 1. / vec2(textureSize(u_a, 0)), u = gl_FragCoord.xy * 2. * z;
    ivec2 t = ivec2(gl_FragCoord.xy);
    vec4 a = textureLod(u_a, u, 0.) * SUM;
    vec2 r = textureLod(u_b, u, 0.).xy * SUM;
    vec2 best = texelFetch(u_pick, t, 0).xy, d = best;
#ifdef JSR_VOTE
    vec4 was = texelFetch(u_step, t, 0);
    d = was.xy;
#endif
    vec3 q = a.xyz;
    ivec2 last = textureSize(u_pick, 0) - 1;
    [[unroll]] for (int i = 0; i < 9; i++) if (i != 4) {
        ivec2 to = ivec2(i % 3 - 1, i / 3 - 1), n = clamp(t + to, ivec2(0), last);
#ifdef JSR_VOTE
        vec2 off = texelFetch(u_step, n, 0).xy - d;
#else
        vec2 off = texelFetch(u_pick, n, 0).xy - d;
#endif
        u = (vec2(n) + .5) * 2. * z;
        vec3 A = textureLod(u_a, u, 0.).xyz * SUM;
        float w = (to.x * to.y == 0 ? BESIDE : BESIDE * BESIDE) * exp2(-dot(off, off));
        q += w * A;
        r += w * (textureLod(u_b, u, 0.).xy * SUM + vec2(A.x * off.x + A.z * off.y, A.z * off.x + A.y * off.y));
    }
    r -= DAMP * (d - best);
    float x = q.x + DAMP, y = q.y + DAMP;
    vec2 s = vec2(y * r.x - q.z * r.y, x * r.y - q.z * r.x) / (x * y - q.z * q.z);
    d += s / max(length(s) * .5, 1.);
#ifndef JSR_VOTE
    o = vec4(d, a.w, 0);
#else
    vec2 k = pc.size.zw / ceil(pc.size.xy * .5), f = d * k;
    bool far = distance(d, best) > 3.;
    // A step that did not pay is taken half: all of it for what stood still.
    o = vec4(far || a.w > KEEP * was.z ? (far || dot(best, best) < .01 ? best : .5 * (best + d)) * k : f, sqrt(a.w / 144.), min(a.x, a.y));

    vec4 w0 = vec4(0), before = vec4(0), e = vec4(0), g = vec4(0);
    bool alone = false;
    if (pc.st.y < 7.5) {
        w0 = texelFetch(u_was, ivec2(0), 0); before = texelFetch(u_was, ivec2(1, 0), 0);
        e = texelFetch(u_was, ivec2(3, 0), 0); g = texelFetch(u_was, ivec2(4, 0), 0);
        alone = texelFetch(u_was, ivec2(5, 0), 0).y > .5;
    }
    int prior = pc.st.y > 7.5 ? 0 : (int(w0.z + .5) + int(pc.st.y + .5)) & 3, rep = 0;
    vec2 seen = pc.jit.zw - w0.xy;                                         // where the last picture's samples were
    [[unroll]] for (int i = 0; i < 4; i++) if (distance(pc.jit.xy - cur(i), seen) < .05) rep = i;    // its phase, by this label
    float says = far || o.w < 4e-3 ? 0. : 1.;                              // or nothing here to measure by
    bool warm = pc.st.w > .5;
    vec2 m = f * pc.size.xy / pc.size.zw + cur(prior), v = m;
    // Against where the motion was heading. Without that a steady turn is taken for a slip of the
    // label whenever its change per frame happens to be a step of the pattern.
    vec2 turn = texelFetch(u_turn, t, 0).xy;
    turn *= smoothstep(.2, .5, length(turn));                              // less is noise
    vec2 way = (texelFetch(u_last, t, 0).xy + turn) * pc.size.xy / pc.size.zw - before.zw, held;
    if (warm) v -= way;
    // Games do not keep time. A frame that took longer has carried everything further along its own
    // way, and that alone does not speak against the phase held; a slip goes one way everywhere.
    held = v - cur(prior);
    if (warm) held -= way * clamp(dot(held, way) / max(dot(way, way), 1e-4), -PACE, PACE);
    // What carries no jitter seems to move by the label's own steps. Whoever does just that is no witness.
    if (warm && pc.st.y < 7.5) {
        vec4 bare = vec4(pc.jit.xy - seen, pc.jit.xy - MIX * seen) - cur(prior).xyxy - texelFetch(u_was, ivec2(6, 0), 0);
        vec2 more = m - cur(prior) - (texelFetch(u_last, t, 0).xy * pc.size.xy / pc.size.zw - before.zw);
        if (min(distance(more, bare.xy), distance(more, bare.zw)) < NEAR) says = 0.;
    }
    [[unroll]] for (int i = 0; i < 4; i++) {
        // Wrong for a while already: then the history is off as well, and so is the last motion.
        vec2 off = old(i) - w0.xy, older = i == 0 ? e.xy : i == 1 ? e.zw : i == 2 ? g.xy : g.zw;
        now[i] = says * float((i == prior ? length(held) : distance(v, cur(i))) < NEAR);
        ago[i] = says * float(distance(v, cur(i) - mix(older, off, alone ? 1. : MIX) - (warm ? off - older : vec2(0))) < NEAR);
    }
    vec2 on = v - cur(prior);                                              // nor is a frame that took longer a slip
    if (warm) on -= way * clamp(dot(on, way) / max(dot(way, way), 1e-4), -PACE, PACE);
    all = vec4(says, says * float(distance(m, cur(rep)) < NEAR), says * clamp(on, -1.5, 1.5));
#endif
}
