#version 450

// Half-resolution (src_w/2 x src_h/2) 8-frame Period-4 motion & contrast summary map.
// Checks ALL FOUR same-phase pairs (H0-H4, H1-H5, H2-H6, H3-H7) across each 2x2 source block,
// eliminating the 1..3-frame trailing-ghost blind spot where H0==H4 while H1..H3 hold a moving edge.
//
// Output RGBA8:
//   R = max4-pair same-phase diff  max(|H0-H4|, |H1-H5|, |H2-H6|, |H3-H7|)
//   G = cross-phase jitter diff    max(|H0-H1|, |H0-H2|, |H0-H3|)
//   B = spatial 2x2 contrast of H0 max3(max_2x2(H0) - min_2x2(H0))
//   A = local peak brightness H0   max3(max_2x2(H0))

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

float max3(vec3 v) {
    return max(v.r, max(v.g, v.b));
}

void main() {
    ivec2 in_max = ivec2(pc.in_size) - 1;
    ivec2 base = ivec2(gl_FragCoord.xy) * 2;

    float d_same = 0.0;
    float d_cross = 0.0;
    vec3 mn0 = vec3(1e6);
    vec3 mx0 = vec3(-1e6);

    for (int dy = 0; dy < 2; dy++) {
        for (int dx = 0; dx < 2; dx++) {
            ivec2 q = clamp(base + ivec2(dx, dy), ivec2(0), in_max);
            vec3 a0 = texelFetch(u_h0, q, 0).rgb;
            vec3 a1 = texelFetch(u_h1, q, 0).rgb;
            vec3 a2 = texelFetch(u_h2, q, 0).rgb;
            vec3 a3 = texelFetch(u_h3, q, 0).rgb;
            vec3 a4 = texelFetch(u_h4, q, 0).rgb;
            vec3 a5 = texelFetch(u_h5, q, 0).rgb;
            vec3 a6 = texelFetch(u_h6, q, 0).rgb;
            vec3 a7 = texelFetch(u_h7, q, 0).rgb;

            float ds04 = max3(abs(a0 - a4));
            float ds15 = max3(abs(a1 - a5));
            float ds26 = max3(abs(a2 - a6));
            float ds37 = max3(abs(a3 - a7));
            d_same = max(d_same, max(max(ds04, ds15), max(ds26, ds37)));

            float dc = max(max3(abs(a0 - a1)), max(max3(abs(a0 - a2)), max3(abs(a0 - a3))));
            d_cross = max(d_cross, dc);

            mn0 = min(mn0, a0);
            mx0 = max(mx0, a0);
        }
    }

    float grad0 = max3(mx0 - mn0);
    float luma0 = max3(mx0);
    outColor = vec4(clamp(d_same, 0.0, 1.0), clamp(d_cross, 0.0, 1.0),
                    clamp(grad0, 0.0, 1.0), clamp(luma0, 0.0, 1.0));
}
