#version 450

// Same four vertices, order and texture coordinates as DroidDeck's upscale.vert.
layout(push_constant) uniform PC {
    vec4 ndc;
} pc;
layout(location = 0) out vec2 uv;
void main() {
    uv = vec2((gl_VertexIndex >> 1) & 1, gl_VertexIndex & 1);
    gl_Position = vec4(mix(pc.ndc.xy, pc.ndc.zw, uv), 0.0, 1.0);
}
