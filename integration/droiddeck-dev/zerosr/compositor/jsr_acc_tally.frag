#version 450

// Accumulator 5/8, first half: the tiles' votes, added up over a sixteenth of the screen each way.
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad for upscale.vert
    vec4 size;  // source w h, output w h
    vec4 jit;   // this frame's jitter in source pixels: content sits at +jit
    vec4 st;    // x: the history is usable, y: rotation the caller has added since, 8 to forget, z: per pass, w: last frame's motion is known
    vec4 cfg;   // x: mode (2 split, 3 state map), y: sharpness
    vec4 er[3]; // jsr_acc_phase.frag
} pc;
layout(set = 0, binding = 0) uniform sampler2D u_now;
layout(set = 0, binding = 1) uniform sampler2D u_ago;
layout(set = 0, binding = 2) uniform sampler2D u_all;
layout(location = 0) out vec4 now;
layout(location = 1) out vec4 ago;
layout(location = 2) out vec4 all;
void main() {
    vec2 n = vec2(textureSize(u_now, 0)), k = n / vec2(16, 9);      // 5 x 5 tiles, by nine reads
    now = ago = all = vec4(0);
    for (int i = 0; i < 9; i++) {
        vec2 x = vec2(i % 3 - 1, i / 3 - 1), u = (gl_FragCoord.xy * k + x * 1.5) / n;    // two tiles, one, two
        float w = (x.x == 0. ? .2 : .4) * (x.y == 0. ? .2 : .4);
        now += w * textureLod(u_now, u, 0.); ago += w * textureLod(u_ago, u, 0.); all += w * textureLod(u_all, u, 0.);
    }
}
