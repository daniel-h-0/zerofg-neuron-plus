#version 450

// Accumulator 5/9. Tiles agree with most of their neighbours: the vector median of
// 3x3, then the mean of those in 5x5 near it, weighted by how well each is fixed.
// Motion is steadier from frame to frame than its measurement is.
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
layout(location = 0) out vec4 o;
const float CALM = .6;
vec2 prior() {               // the label's error if nothing changed since the last frame
    int t = pc.st.y > 7.5 ? 0 : (int(texelFetch(u_was, ivec2(0), 0).z + .5) + int(pc.st.y + .5)) & 3;
    return t == 0 ? vec2(0) : pc.er[t - 1].xy;
}
void main() {
    ivec2 t = ivec2(gl_FragCoord.xy), n = textureSize(u_in, 0) - 1;
    vec4 v[9];
    for (int i = 0; i < 9; i++) v[i] = texelFetch(u_in, clamp(t + ivec2(i % 3 - 1, i / 3 - 1), ivec2(0), n), 0);
    int b = 4;
    float e = 1e9, w = 0.;
    for (int i = 0; i < 9; i++) {
        float k = i == 4 ? -2. : 0.;
        for (int q = 0; q < 9; q++) k += min(distance(v[i].xy, v[q].xy), 6.);
        if (k < e) { e = k; b = i; }
    }
    vec2 m = v[b].xy, s = vec2(0);
    for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) {
        vec4 q = texelFetch(u_in, clamp(t + ivec2(x, y), ivec2(0), n), 0);
        float d = distance(q.xy, m), k = exp(-d * d - .15 * float(x * x + y * y)) * (q.w + 1e-4) / (q.z * q.z + 4e-4);
        s += q.xy * k; w += k;
    }
    if (w > 0.) m = s / w;
    m += (prior() - texelFetch(u_phase, ivec2(0), 0).xy) * pc.size.zw / pc.size.xy;    // the search began from the prior
    if (pc.st.w > .5) {
        vec2 l = texelFetch(u_last, t, 0).xy - (pc.st.y > 7.5 ? vec2(0) : texelFetch(u_was, ivec2(1, 0), 0).zw * pc.size.zw / pc.size.xy);
        m = mix(m, l, CALM * (1. - smoothstep(.3, .9, distance(m, l))));
    }
    o = vec4(m, v[4].zw);
}
