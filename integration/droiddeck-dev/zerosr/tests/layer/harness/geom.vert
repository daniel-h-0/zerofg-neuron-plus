#version 450
layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec3 in_nrm;
layout(location = 2) in vec2 in_uv;
layout(location = 3) in vec4 in_col;

layout(push_constant) uniform PC {
    mat4 mvp;
    uint mat_id;
} pc;

layout(location = 0) out vec3 v_nrm;
layout(location = 1) out vec2 v_uv;
layout(location = 2) out vec4 v_col;
layout(location = 3) out flat uint v_mat;

void main() {
    gl_Position = pc.mvp * vec4(in_pos, 1.0);
    v_nrm = in_nrm;
    v_uv = in_uv;
    v_col = in_col;
    v_mat = pc.mat_id;
}
