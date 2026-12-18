#version 450
layout(location = 0) in vec3 v_nrm;
layout(location = 1) in vec2 v_uv;
layout(location = 2) in vec4 v_col;
layout(location = 3) in flat uint v_mat;

layout(set = 0, binding = 0) uniform sampler2D u_tex;

layout(location = 0) out vec4 out_albedo;
layout(location = 1) out vec4 out_normal;

void main() {
    vec3 col = v_col.rgb;
    float alpha = v_col.a;
    if (v_mat == 1u) {
        // Painted high-frequency texture stripes (sampled from crisp 1024x1024 texture, point-sampled LOD 0)
        col = textureLod(u_tex, v_uv, 0.0).rgb;
    } else if (v_mat == 2u) {
        // Alpha-cutout chainlink / wire mesh on a 3D quad (sampled from texture alpha, tests UV shift + extrapolation)
        vec4 t = textureLod(u_tex, v_uv, 0.0);
        if (t.a < 0.5) discard;
        col = t.rgb;
    }
    out_albedo = vec4(col, float(v_mat) / 4.0);
    out_normal = vec4(normalize(v_nrm) * 0.5 + 0.5, alpha);
}
