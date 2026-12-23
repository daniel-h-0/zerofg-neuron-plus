#version 450

// Astra ZeroSR Grid Hidden Layer (8 -> 8 3x3 conv + PReLU).
// Ping-pongs between two RGBA16F MRT feature pairs at source resolution (W x H).

layout(push_constant) uniform PC {
    vec4 ndc;
    vec2 in_size;
    vec2 pad;
} pc;

layout(set = 0, binding = 0) uniform sampler2D u_f0;
layout(set = 0, binding = 1) uniform sampler2D u_f1;

layout(set = 1, binding = 0) uniform GridHiddenUBO {
    mediump vec4 slopes[2];
    mediump mat4 m00[9];
    mediump mat4 m01[9];
    mediump mat4 m10[9];
    mediump mat4 m11[9];
} ubo;

layout(location = 0) in vec2 fragTexCoord;
layout(location = 0) out mediump vec4 out0;
layout(location = 1) out mediump vec4 out1;

void main() {
    ivec2 in_max = ivec2(pc.in_size) - 1;
    ivec2 p = clamp(ivec2(gl_FragCoord.xy), ivec2(0), in_max);

    mediump vec4 s0 = vec4(0.0);
    mediump vec4 s1 = vec4(0.0);
    for (int dy = 0; dy < 3; dy++) {
        for (int dx = 0; dx < 3; dx++) {
            ivec2 q = clamp(p + ivec2(dx - 1, dy - 1), ivec2(0), in_max);
            int t = dy * 3 + dx;
            mediump vec4 v0 = texelFetch(u_f0, q, 0);
            mediump vec4 v1 = texelFetch(u_f1, q, 0);
            s0 += ubo.m00[t] * v0 + ubo.m01[t] * v1;
            s1 += ubo.m10[t] * v0 + ubo.m11[t] * v1;
        }
    }
    mediump vec4 a0 = ubo.slopes[0];
    mediump vec4 a1 = ubo.slopes[1];
    out0 = max(s0, vec4(0.0)) + min(s0, vec4(0.0)) * a0;
    out1 = max(s1, vec4(0.0)) + min(s1, vec4(0.0)) * a1;
}
