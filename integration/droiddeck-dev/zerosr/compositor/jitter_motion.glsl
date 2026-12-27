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
    vec2 pad; // jitter_rolling.frag: x selects the previous difference map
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
