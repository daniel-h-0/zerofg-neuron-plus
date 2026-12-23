#version 450

// Astra ZeroSR Grid Layer 0 (1 -> 8 luma-difference 3x3 conv + PReLU).
// Renders at source resolution (W x H) into two RGBA16F MRT attachments (ch 0..3, ch 4..7).

layout(push_constant) uniform PC {
    vec4 ndc;
    vec2 in_size;
    vec2 pad;
} pc;

layout(set = 0, binding = 0) uniform sampler2D u_src;

layout(set = 1, binding = 0) uniform GridFirstUBO {
    mediump vec4 slopes[2];
    mediump vec4 w[18]; // w[t*2 + 0] = ch 0..3, w[t*2 + 1] = ch 4..7 for t = dy*3 + dx
} ubo;

layout(location = 0) in vec2 fragTexCoord;
layout(location = 0) out mediump vec4 out0;
layout(location = 1) out mediump vec4 out1;

void main() {
    ivec2 in_max = ivec2(pc.in_size) - 1;
    ivec2 p = clamp(ivec2(gl_FragCoord.xy), ivec2(0), in_max);
    vec3 center = texelFetch(u_src, p, 0).rgb;
    const vec3 luma_w = vec3(0.2126, 0.7152, 0.0722);

    mediump vec4 s0 = vec4(0.0);
    mediump vec4 s1 = vec4(0.0);
    for (int dy = 0; dy < 3; dy++) {
        for (int dx = 0; dx < 3; dx++) {
            if (dx == 1 && dy == 1) continue;
            ivec2 q = clamp(p + ivec2(dx - 1, dy - 1), ivec2(0), in_max);
            mediump float dl = dot(texelFetch(u_src, q, 0).rgb - center, luma_w);
            int t = (dy * 3 + dx) * 2;
            s0 += dl * ubo.w[t];
            s1 += dl * ubo.w[t + 1];
        }
    }
    mediump vec4 a0 = ubo.slopes[0];
    mediump vec4 a1 = ubo.slopes[1];
    out0 = max(s0, vec4(0.0)) + min(s0, vec4(0.0)) * a0;
    out1 = max(s1, vec4(0.0)) + min(s1, vec4(0.0)) * a1;
}
