#version 450

// Accumulator 6/9. Half size: which of a few motions explains this very spot. Zero is
// always asked, so a held item or a display does not follow the world behind it. Nor may
// the world stand still with the display before it: beside letters, only what is not a
// letter is asked.
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad for upscale.vert
    vec4 size;  // source w h, output w h
    vec4 jit;   // this frame's jitter in source pixels: content sits at +jit
    vec4 st;    // x: the history is usable, y: grid side, z: grid strength, w: per pass
    vec4 cfg;   // x: mode (2 split, 3 state map), y: sharpness
} pc;
layout(set = 0, binding = 0) uniform sampler2D u_l0;
layout(set = 0, binding = 1) uniform sampler2D u_l1;
layout(set = 0, binding = 2) uniform sampler2D u_tile;
layout(set = 0, binding = 3) uniform sampler2D u_phase;
layout(set = 0, binding = 4) uniform sampler2D u_lo;     // last frame's, jsr_acc_box.frag
layout(location = 0) out vec4 o;                         // w: a display's letters stand here
vec2 half_size, j, uv[10];
mediump float cur[10];
float sad(vec2 f) {
    vec2 d = f / pc.size.zw;
    mediump float e = 0.;
    for (int i = 0; i < 9; i++) e += abs(cur[i] - textureLod(u_l0, uv[i] + d, 0.).g);
    return (e + 2. * abs(cur[9] - textureLod(u_l1, uv[9] + d, 0.).g)) / 11.;
}
float sad_free(vec2 f, int letters, float n) {           // the same for what is not letters
    vec2 d = f / pc.size.zw;
    mediump float e = 0.;
    for (int i = 0; i < 9; i++) if ((letters >> i & 1) == 0) e += abs(cur[i] - textureLod(u_l0, uv[i] + d, 0.).g);
    return e / n;
}
void main() {
    half_size = ceil(pc.size.xy * .5);
    j = (pc.jit.xy - texelFetch(u_phase, ivec2(0), 0).xy) * half_size / pc.size.xy;
    ivec2 p = ivec2(gl_FragCoord.xy), nt = textureSize(u_tile, 0), n = textureSize(u_l0, 0) - 1;
    for (int i = 0; i < 9; i++) {
        ivec2 q = clamp(p + ivec2(i % 3 - 1, i / 3 - 1), ivec2(0), n);
        cur[i] = texelFetch(u_l0, q, 0).r;
        uv[i] = (vec2(q) + .5 - j) / half_size;
    }
    cur[9] = texelFetch(u_l1, p >> 1, 0).r;
    uv[9] = ((vec2(p >> 1) + .5) * 2. - j) / half_size;
    vec2 t = gl_FragCoord.xy / 8. - .5;
    ivec2 b = ivec2(floor(t));
    vec2 best = textureLod(u_tile, (t + .5) / vec2(nt), 0.).xy;
    float e = sad(best) * .85 - .002, k = sad(vec2(0)) - .001, shown = 0.;
    if (k < e) { e = k; best = vec2(0); }
    for (int i = 0; i < 4; i++) {
        vec2 f = texelFetch(u_tile, clamp(b + ivec2(i & 1, i >> 1), ivec2(0), nt - 1), 0).xy;
        k = sad(f);
        if (k < e) { e = k; best = f; }
    }
    if (dot(best, best) < .25) {
        // This stands still. Does the world close by?
        vec2 f = texelFetch(u_tile, clamp(ivec2(gl_FragCoord.xy / 8.), ivec2(0), nt - 1), 0).zw;
        if (dot(f, f) > 1.) {
            k = sad(f);
            if (k < e) { e = k; best = f; }
            else {
                // Something contrasty may stand here. A wire that slides along itself seems to
                // as well, but the world's motion explains it; a letter's it does not.
                int letters = 0;
                float left = 9.;
                for (int i = 0; i < 9; i++) {
                    ivec4 a = ivec4(textureGather(u_lo, (vec2(clamp(p + ivec2(i % 3 - 1, i / 3 - 1), ivec2(0), n)) + .5) / half_size, 3) * 255. + .5);
                    if (((a.x | a.y | a.z | a.w) & 16) != 0) { letters |= 1 << i; left--; }
                }
                if (letters != 0) {
                    shown = 1.;
                    if (left > .5 && sad_free(f, letters, left) < sad_free(vec2(0), letters, left) * .85 - .002) best = f;       // the world between them
                }
            }
        }
    }
    o = vec4(best, e, shown);
}
