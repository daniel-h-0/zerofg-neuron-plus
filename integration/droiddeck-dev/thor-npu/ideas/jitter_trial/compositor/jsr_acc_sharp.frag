#version 450

// Accumulator 9/9. The history with the softness of its resampling taken back, as far as
// the samples behind it carry detail, within the range of its neighbours.
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad for upscale.vert
    vec4 size;  // source w h, output w h
    vec4 jit;   // this frame's jitter in source pixels: content sits at +jit
    vec4 st;    // x: the history is usable, y: grid side, z: grid strength, w: per pass
    vec4 cfg;   // x: mode (2 split, 3 state map), y: sharpness
} pc;
layout(set = 0, binding = 0) uniform sampler2D u_h;
layout(location = 0) in vec2 fragTexCoord;
layout(location = 0) out vec4 col;
const float OVER = .1;
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy), m = ivec2(pc.size.zw) - 1;
    vec4 c = texelFetch(u_h, clamp(p, ivec2(0), m), 0);
    c.a = abs(c.a);      // the sign marks a display (jsr_acc.frag)
    vec3 a = texelFetch(u_h, max(p - ivec2(0, 1), ivec2(0)), 0).rgb, b = texelFetch(u_h, max(p - ivec2(1, 0), ivec2(0)), 0).rgb;
    vec3 d = texelFetch(u_h, min(p + ivec2(1, 0), m), 0).rgb, e = texelFetch(u_h, min(p + ivec2(0, 1), m), 0).rgb;
    vec3 lo = min(min(a, b), min(d, e)), hi = max(max(a, b), max(d, e)), r = hi - lo;
    vec3 o = c.rgb + .5 * pc.cfg.y * smoothstep(.5, 3., c.a) * (c.rgb - .25 * (a + b + d + e));
    o = clamp(o, min(lo, c.rgb) - OVER * r, max(hi, c.rgb) + OVER * r);
    if (pc.cfg.x > 2.5) o = mix(o, mix(vec3(1, .2, .15), vec3(.15, 1, .35), clamp(c.a / 8., 0., 1.)), .45);
    if (pc.cfg.x > 1.5 && pc.cfg.x < 2.5 && abs(fragTexCoord.x - .5) * pc.size.z < 1.2) o = vec3(.15, .95, .45);
    col = vec4(clamp(o, 0., 1.), 1);
}
