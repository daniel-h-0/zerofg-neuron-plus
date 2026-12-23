#version 450
#extension GL_EXT_control_flow_attributes : require

// Accumulator 6/8. Tiles agree with most of their neighbours: the vector median of
// 3x3, then the mean of those in 5x5 near it, weighted by how well each is fixed.
// Motion is steadier from frame to frame than its measurement is.
// Out: output pixels, previous minus current; how likely it is that the motion around was not
// found at all: a move too long to find, or a new scene. A cell of a few pixels cannot tell, for
// some match anything by chance; and whether most of what is around moves.
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad for upscale.vert
    vec4 size;  // source w h, output w h
    vec4 jit;   // this frame's jitter in source pixels: content sits at +jit
    vec4 st;    // x: the history is usable, y: grid side, z: grid strength, w: per pass
    vec4 cfg;   // x: mode (2 split, 3 state map), y: sharpness
    vec4 er[3]; // jsr_acc_phase.frag
} pc;
layout(set = 0, binding = 0) uniform sampler2D u_in;
layout(set = 0, binding = 1) uniform sampler2D u_last;
layout(set = 0, binding = 2) uniform sampler2D u_was;
layout(set = 0, binding = 3) uniform sampler2D u_phase;
layout(set = 0, binding = 4) uniform sampler2D u_turn;
layout(location = 0) out vec4 o;
layout(location = 1) out vec4 turn;      // by how much the motion changes from frame to frame, over the last few; zw: the same a frame ago
const float CALM = .8;
const float TURN = .5, TURN_DOUBT = .25;
const float LOST_A = 1.2, LOST_B = 1.9;    // the misfit, in texels of level 0 it would take to explain it
vec2 prior() {               // the label's error if nothing changed since the last frame
    int t = pc.st.y > 7.5 ? 0 : (int(texelFetch(u_was, ivec2(0), 0).z + .5) + int(pc.st.y + .5)) & 3;
    return t == 0 ? vec2(0) : pc.er[t - 1].xy;
}
void main() {
    ivec2 t = ivec2(gl_FragCoord.xy), n = textureSize(u_in, 0) - 1;
    vec4 q[25];
    [[unroll]] for (int i = 0; i < 25; i++) q[i] = texelFetch(u_in, clamp(t + ivec2(i % 5 - 2, i / 5 - 2), ivec2(0), n), 0);
    vec2 late = (prior() - texelFetch(u_phase, ivec2(0), 0).xy) * pc.size.zw / pc.size.xy;    // the search began from the prior
    vec2 last = texelFetch(u_last, t, 0).xy - (pc.st.y > 7.5 ? vec2(0) : texelFetch(u_was, ivec2(1, 0), 0).zw * pc.size.zw / pc.size.xy);
    float k[9];
    [[unroll]] for (int i = 0; i < 9; i++) k[i] = i == 4 ? -2. : 0.;
    [[unroll]] for (int i = 0; i < 81; i++) if (i % 9 > i / 9) {           // every pair once
        float d = min(distance(q[i / 27 * 5 + i / 9 % 3 + 6].xy, q[i % 9 / 3 * 5 + i % 3 + 6].xy), 6.);
        k[i / 9] += d; k[i % 9] += d;
    }
    vec2 m = q[6].xy, s = vec2(0), miss = vec2(0), moves = vec2(0);
    float e = k[0], w = 0.;
    [[unroll]] for (int i = 1; i < 9; i++) if (k[i] < e) { e = k[i]; m = q[i / 3 * 5 + i % 3 + 6].xy; }
    [[unroll]] for (int i = 0; i < 25; i++) {
        vec2 d = q[i].xy - m;
        ivec2 x = ivec2(i % 5 - 2, i / 5 - 2);
        float f = exp2(-1.4427 * dot(d, d) - .5 * float(x.x * x.x + x.y * x.y)) * (q[i].w + 1e-4) / (q[i].z * q[i].z + 4e-4);
        s += q[i].xy * f; w += f;
        moves += (q[i].w + 1e-5) / (q[i].z * q[i].z + 4e-4) * vec2(smoothstep(1., 3., length(q[i].xy)), 1);
        miss += exp2(-.125 * float(x.x * x.x + x.y * x.y)) * vec2(q[i].z * q[i].z, q[i].w * (1. / 144.) + 2e-5);
    }
    m = s / w + late;
    // A jet that pulls up, a camera that gathers speed: what the next frame's vote has to expect.
    // The frame before another phase was settled on had the label's slip in it, not a turn: back to
    // what was known ahead of it. In doubt the next may be such a frame.
    bool same = pc.st.y > 7.5 || abs(texelFetch(u_phase, ivec2(0), 0).z - float((int(texelFetch(u_was, ivec2(0), 0).z + .5) + int(pc.st.y + .5)) & 3)) < .5;
    vec4 did = texelFetch(u_turn, t, 0);
    float learn = texelFetch(u_phase, ivec2(5, 0), 0).y > .5 ? TURN_DOUBT : TURN;
    turn = pc.st.w < .5 ? vec4(0) : same ? vec4(mix(did.xy, clamp(m - last, -4., 4.), learn), did.xy) : did.zwzw;
    if (pc.st.w > .5 && texelFetch(u_phase, ivec2(5, 0), 0).y < .5) m = mix(m, last, CALM * (1. - smoothstep(.3, .9, distance(m, last))));
    o = vec4(m, smoothstep(LOST_A, LOST_B, sqrt(miss.x / miss.y)), smoothstep(.1, .4, moves.x / moves.y));
}
