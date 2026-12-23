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
    vec2 pad;
} pc;

layout(set = 0, binding = 0) uniform sampler2D u_h0;
layout(set = 0, binding = 1) uniform sampler2D u_h1;
layout(set = 0, binding = 2) uniform sampler2D u_h2;
layout(set = 0, binding = 3) uniform sampler2D u_h3;
layout(set = 0, binding = 4) uniform sampler2D u_h4;
layout(set = 0, binding = 5) uniform sampler2D u_h5;
layout(set = 0, binding = 6) uniform sampler2D u_h6;
layout(set = 0, binding = 7) uniform sampler2D u_h7;

layout(location = 0) in vec2 fragTexCoord;
layout(location = 0) out vec4 outColor;

float max4(vec4 v) {
    return max(max(v.x, v.y), max(v.z, v.w));
}

vec4 summarize(vec4 h0, vec4 h1, vec4 h2, vec4 h3,
               vec4 h4, vec4 h5, vec4 h6, vec4 h7) {
    vec4 same = max(max(abs(h0 - h4), abs(h1 - h5)), max(abs(h2 - h6), abs(h3 - h7)));
    vec4 crossPhase = max(abs(h0 - h1), max(abs(h0 - h2), abs(h0 - h3)));
    float hi = max4(h0);
    float lo = min(min(h0.x, h0.y), min(h0.z, h0.w));
    return vec4(max4(same), max4(crossPhase), hi - lo, hi);
}

// The component passed to textureGather must be a compile-time constant.
#define GATHER_CHANNEL(c) summarize(                                 \
    textureGather(u_h0, uv, c), textureGather(u_h1, uv, c),          \
    textureGather(u_h2, uv, c), textureGather(u_h3, uv, c),          \
    textureGather(u_h4, uv, c), textureGather(u_h5, uv, c),          \
    textureGather(u_h6, uv, c), textureGather(u_h7, uv, c))

void main() {
    // Sample at the block center. CLAMP_TO_EDGE duplicates the last row
    // or column for odd source dimensions, matching the integer fetches.
    ivec2 base = ivec2(gl_FragCoord.xy) * 2;
    vec2 uv = (vec2(base) + 1.0) / pc.in_size;
    vec4 red = GATHER_CHANNEL(0);
    vec4 green = GATHER_CHANNEL(1);
    vec4 blue = GATHER_CHANNEL(2);
    outColor = clamp(max(max(red, green), blue), 0.0, 1.0);
}
