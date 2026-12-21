#version 450

// Accumulator 7/9. What this neighbourhood has looked like lately: per source texel the
// range of the 3x3 around it, held over a few frames along the motion. LO.a counts the
// frames in which this very texel stayed put, against the contrast around it. A display
// is not drawn with the jitter: it repeats, but for what shines through the soft edges
// of its letters. In a jittered picture some step of every cycle is over half a pixel
// in any direction, which moves a slope by a quarter of its range or more; a jittered
// texel that never changes over a whole cycle looks the same either way. HI.a remembers
// for eight frames that it moved that much. LO.a: that count, 0 to 8, plus 16 where the
// texel touches another still one of quite another colour: a letter, not plain sky; 64 if
// the display's own (jsr_acc_dense.frag), and 32 where it touches such a one.
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad for upscale.vert
    vec4 size;  // source w h, output w h
    vec4 jit;   // this frame's jitter in source pixels: content sits at +jit
    vec4 st;    // x: the history is usable, y: grid side, z: grid strength, w: per pass
    vec4 cfg;   // x: mode (2 split, 3 state map), y: sharpness
} pc;
layout(set = 0, binding = 0) uniform sampler2D u_cur;
layout(set = 0, binding = 1) uniform sampler2D u_prev;
layout(set = 0, binding = 2) uniform sampler2D u_lo;
layout(set = 0, binding = 3) uniform sampler2D u_hi;
layout(set = 0, binding = 4) uniform sampler2D u_flow;
layout(set = 0, binding = 5) uniform sampler2D u_phase;
layout(location = 0) out vec4 lo;
layout(location = 1) out vec4 hi;
const float HOLD = .8;
vec3 enc(vec3 c) { return vec3(dot(c, vec3(.25, .5, .25)), .5 * (c.r - c.b) + .5, dot(c, vec3(-.25, .5, -.25)) + .5); }
int state(ivec2 p) { return int(texelFetch(u_lo, p, 0).a * 255. + .5); }
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy), m = ivec2(pc.size.xy) - 1;
    mediump vec3 near[9], a = vec3(9), b = vec3(-9);
    for (int i = 0; i < 9; i++) {
        near[i] = enc(texelFetch(u_cur, clamp(p + ivec2(i % 3 - 1, i / 3 - 1), ivec2(0), m), 0).rgb);
        a = min(a, near[i]); b = max(b, near[i]);
    }
    mediump vec3 mid = near[4];
    vec3 rg = b - a;
    int still = 0;
    float moved = 1., range = max(rg.x, max(rg.y, rg.z));
    if (pc.st.x > .5) {
        vec2 u = gl_FragCoord.xy - pc.jit.xy + texelFetch(u_phase, ivec2(0), 0).xy;                // where this texel's content belongs
        ivec2 nf = textureSize(u_flow, 0);
        vec4 f = texelFetch(u_flow, clamp(ivec2(u * vec2(nf) / pc.size.xy), ivec2(0), nf - 1), 0);
        vec2 w = u + f.xy * pc.size.xy / pc.size.zw + pc.jit.zw - texelFetch(u_phase, ivec2(1, 0), 0).xy;
        if (all(greaterThan(w, vec2(0))) && all(lessThan(w, pc.size.xy))) {
            a = min(a, mix(a, texelFetch(u_lo, ivec2(w), 0).rgb, HOLD));
            b = max(b, mix(b, texelFetch(u_hi, ivec2(w), 0).rgb, HOLD));
        }
        vec3 e = abs(mid - enc(texelFetch(u_prev, p, 0).rgb));
        float d = max(e.x, max(e.y, e.z));
        int was = state(p) & 15;
        still = d < max(1.5 / 255., .12 * range) ? min(was + 1, 8) : d < .35 * range ? max(was - 4, 0) : 0;
        if (range > .15) for (int i = 0; i < 9; i++) {
            vec3 o = abs(near[i] - mid);
            int n = state(clamp(p + ivec2(i % 3 - 1, i / 3 - 1), ivec2(0), m));
            if ((still & 15) > 3 && (n & 15) > 3 && o.x + o.y + o.z > .2) still |= 16;
            if ((n & 64) != 0) still |= 32;
        }
        if ((still & 16) != 0 && f.w > .5) still |= 64;
        moved = d >= max(3. / 255., .25 * range) ? 1. : max(texelFetch(u_hi, p, 0).a - 1. / 8., 0.);
    }
    lo = vec4(a, float(still) / 255.);
    hi = vec4(b, moved);
}
