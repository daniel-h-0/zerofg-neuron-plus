#version 450
layout(location = 0) in vec2 in_px;   // pixel coords [0..W, 0..H]
layout(location = 1) in vec4 in_col;

layout(push_constant) uniform PC {
    vec2 inv_res; // 1/W, 1/H
    float flip_y; // 1.0 if negative-height viewport
} pc;

layout(location = 0) out vec4 v_col;

void main() {
    vec2 ndc = in_px * pc.inv_res * 2.0 - 1.0;
    if (pc.flip_y > 0.5) ndc.y = -ndc.y;
    gl_Position = vec4(ndc, 0.0, 1.0); // bit-exact w == 1.0!
    v_col = in_col;
}
