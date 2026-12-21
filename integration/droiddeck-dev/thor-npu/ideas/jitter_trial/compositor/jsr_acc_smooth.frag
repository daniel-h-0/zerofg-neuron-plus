#version 450

// Accumulator 5/9. Tiles agree with most of their neighbours: the vector median of
// 3x3, then the mean of those in 5x5 near it, weighted by how well each is fixed.
// Motion is steadier from frame to frame than its measurement is.
// Out: output pixels; for a tile that stands still, what eight or more tiles near it do
// instead: a display hides the motion of the world between its letters.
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
    vec2 m = v[b].xy, s = vec2(0), other = vec2(0);
    float top = 0.;
    vec4 q[25];
    for (int i = 0; i < 25; i++) {
        ivec2 x = ivec2(i % 5 - 2, i / 5 - 2);
        q[i] = texelFetch(u_in, clamp(t + x, ivec2(0), n), 0);
        float d = distance(q[i].xy, m), k = exp(-d * d - .15 * float(x.x * x.x + x.y * x.y)) * (q[i].w + 1e-4) / (q[i].z * q[i].z + 4e-4);
        s += q[i].xy * k; w += k;
    }
    if (dot(m, m) < 1.) for (int i = 0; i < 25; i++) if (distance(q[i].xy, m) > 1.5) {
        vec3 a = vec3(0);
        for (int x = 0; x < 25; x++) { float d = distance(q[x].xy, q[i].xy); if (d < 1.) a += vec3(q[x].xy, 1); }
        if (a.z > max(top, 7.5)) { top = a.z; other = a.xy / a.z; }
    }
    if (top == 0.) other = m;
    if (w > 0.) m = s / w;
    vec2 late = (prior() - texelFetch(u_phase, ivec2(0), 0).xy) * pc.size.zw / pc.size.xy;    // the search began from the prior
    m += late; other += late;
    if (pc.st.w > .5) {
        vec2 l = texelFetch(u_last, t, 0).xy - (pc.st.y > 7.5 ? vec2(0) : texelFetch(u_was, ivec2(1, 0), 0).zw * pc.size.zw / pc.size.xy);
        m = mix(m, l, CALM * (1. - smoothstep(.3, .9, distance(m, l))));
    }
    o = vec4(m, other);
}
