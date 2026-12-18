#version 450
layout(location = 0) in vec4 v_col;
layout(location = 0) out vec4 out_col;
layout(location = 1) out vec4 out_nrm;

void main() {
    out_col = vec4(v_col.rgb, 1.0);
    out_nrm = vec4(0.0, 0.0, 0.0, 0.0); // alpha=0 marks same-pass HUD to deferred pass
}
