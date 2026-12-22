#version 450

// The whole target, and what is the same for all of it or linear in the place.
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad
    vec4 size;  // source w h, output w h
    vec4 jit;   // jitter in source pixels: this frame's, the last one's
    vec4 st;
    vec4 cfg;
} pc;
layout(set = 0, binding = 3) uniform sampler2D u_phase;
layout(location = 0) out vec2 uv;
layout(location = 1) flat out vec2 move;     // the jitter less the label's error: this frame's,
layout(location = 2) flat out vec2 moved;    // the last one's
layout(location = 3) out vec2 src;           // source pixels from the middle of the first
layout(location = 4) out float noise;        // its fraction is spread evenly over the output pixels, and over frames
void main() {
    uv = vec2(gl_VertexIndex >> 1 & 1, gl_VertexIndex & 1);
    move = pc.jit.xy - texelFetch(u_phase, ivec2(0), 0).xy;
    moved = pc.jit.zw - texelFetch(u_phase, ivec2(1, 0), 0).xy;
    src = uv * pc.size.xy - .5;
    noise = dot(uv * pc.size.zw, vec2(.7548776662, .5698402910)) + dot(pc.jit.xy, vec2(37.3, 61.7)) + 100.;
    gl_Position = vec4(mix(pc.ndc.xy, pc.ndc.zw, uv), 0, 1);
}
