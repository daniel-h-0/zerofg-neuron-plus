#version 450

// One cell per 2x2 source block. Each frame contributes one gather per RGB
// channel. A gather has the same lane order across frames and channels, so
// corresponding lanes compare the same texel. The final reductions ignore order.
//
// R: same-phase change across all four pairs (H0-H4 through H3-H7)
// G: cross-phase change from H0 to the other three recent frames
// B: spatial contrast in H0
// A: peak channel in H0

layout(push_constant) uniform PC {
    vec4 ndc;
    vec2 in_size;
    vec2 pad; // x selects the previous difference map
} pc;

layout(set = 0, binding = 0) uniform sampler2D u_h0;
layout(set = 0, binding = 1) uniform sampler2D u_h1;
layout(set = 0, binding = 2) uniform sampler2D u_h2;
layout(set = 0, binding = 3) uniform sampler2D u_h3;
layout(set = 0, binding = 4) uniform sampler2D u_h4;
layout(set = 0, binding = 5) uniform sampler2D u_h5;
layout(set = 0, binding = 6) uniform sampler2D u_h6;
layout(set = 0, binding = 7) uniform sampler2D u_h7;

layout(set = 0, binding = 8) uniform sampler2D u_prior;
layout(location = 0) in vec2 fragTexCoord;
layout(location = 1) out vec4 nextPairs;
layout(location = 0) out vec4 outColor;

float max4(vec4 v) {
    return max(max(v.x, v.y), max(v.z, v.w));
}

vec4 current(vec4 h0, vec4 h1, vec4 h2, vec4 h3, vec4 h4) {
    vec4 same = abs(h0 - h4);
    vec4 crossPhase = max(abs(h0 - h1), max(abs(h0 - h2), abs(h0 - h3)));
    float hi = max4(h0);
    float lo = min(min(h0.x, h0.y), min(h0.z, h0.w));
    return vec4(max4(same), max4(crossPhase), hi - lo, hi);
}

vec3 previous(vec4 h1, vec4 h2, vec4 h3, vec4 h5, vec4 h6, vec4 h7) {
    return vec3(max4(abs(h1 - h5)), max4(abs(h2 - h6)), max4(abs(h3 - h7)));
}

// Gather component arguments have to be constant expressions.
#define CURRENT(c) current(                    \
    textureGather(u_h0, uv, c),                \
    textureGather(u_h1, uv, c),                \
    textureGather(u_h2, uv, c),                \
    textureGather(u_h3, uv, c),                \
    textureGather(u_h4, uv, c))

#define PREVIOUS(c) previous(                  \
    textureGather(u_h1, uv, c),                \
    textureGather(u_h2, uv, c),                \
    textureGather(u_h3, uv, c),                \
    textureGather(u_h5, uv, c),                \
    textureGather(u_h6, uv, c),                \
    textureGather(u_h7, uv, c))

void main() {
    ivec2 cell = ivec2(gl_FragCoord.xy);
    vec2 uv = (vec2(cell * 2) + 1.0) / pc.in_size;
    vec4 m0 = CURRENT(0);
    vec4 m1 = CURRENT(1);
    vec4 m2 = CURRENT(2);
    vec4 m = max(max(m0, m1), m2);

    // With consecutive frames the three old pairs were already compared.
    // Otherwise seed all three from this frame's actual history window.
    vec3 d;
    if (pc.pad.x >= 0.5) {
        d = texelFetch(u_prior, cell, 0).rgb;
    } else {
        vec3 b0 = PREVIOUS(0);
        vec3 b1 = PREVIOUS(1);
        vec3 b2 = PREVIOUS(2);
        d = max(max(b0, b1), b2);
    }

    // Keep D(t), D(t-1), D(t-2) for next frame. Emit the maximum of
    // all four pairs to the existing camera and resolve shaders.
    nextPairs = vec4(m.r, d.xy, 1.0);
    m.r = max(max(m.r, d.x), max(d.y, d.z));
    outColor = clamp(m, 0.0, 1.0);
}
