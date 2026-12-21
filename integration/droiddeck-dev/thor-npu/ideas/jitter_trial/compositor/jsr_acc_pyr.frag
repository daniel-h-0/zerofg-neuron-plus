#version 450

// Accumulator 1/8. Luma of this frame (R, still jittered) and of the accumulated
// picture (G, anti-aliased, does not drift) at half size, then halved three times.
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
float luma(vec3 c) { return dot(c, vec3(.299, .587, .114)); }
void main() {
    if (pc.st.w > .5) {
        ivec2 p = ivec2(gl_FragCoord.xy) * 2, m = textureSize(u_a, 0) - 1;
        o = .25 * (texelFetch(u_a, min(p, m), 0).rg + texelFetch(u_a, min(p + ivec2(1, 0), m), 0).rg +
                   texelFetch(u_a, min(p + ivec2(0, 1), m), 0).rg + texelFetch(u_a, min(p + 1, m), 0).rg);
        return;
    }
    vec2 n = ceil(pc.size.xy * .5), u = gl_FragCoord.xy / n, d = .25 / n;
    o = vec2(luma(textureLod(u_a, u, 0.).rgb),
             .25 * luma(textureLod(u_b, u + d, 0.).rgb + textureLod(u_b, u - d, 0.).rgb +
                        textureLod(u_b, u + vec2(d.x, -d.y), 0.).rgb + textureLod(u_b, u + vec2(-d.x, d.y), 0.).rgb));
}
