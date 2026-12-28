#version 450
#extension GL_GOOGLE_include_directive : require
// Pass 2. Translate all five bilinear samples together. Replacing the
// outer taps at a cell boundary would also jump the limits of the clamp.
precision mediump float;
precision highp int;
layout(push_constant) uniform PC { highp vec4 ndc; highp vec4 size; highp vec4 out_size; highp vec2 shift; } pc;
layout(set = 0, binding = 0) uniform sampler2D u_scene;
#include "zsr_cell.glsl"
layout(location = 0) in highp vec2 fragTexCoord;
layout(location = 0) out vec4 outColor;

void main() {
    highp vec2 p = gl_FragCoord.xy * (pc.size.zw / pc.out_size.xy) - .5 + pc.shift;
    highp vec2 uv = (p + .5) * pc.size.xy;
    vec2 f = fract(p), q = f * (1. - f);
    vec3 a = textureLodOffset(u_scene, uv, 0., ivec2(-1,  0)).rgb;
    vec3 b = textureLodOffset(u_scene, uv, 0., ivec2( 1,  0)).rgb;
    vec3 d = textureLodOffset(u_scene, uv, 0., ivec2( 0, -1)).rgb;
    vec3 e = textureLodOffset(u_scene, uv, 0., ivec2( 0,  1)).rgb;
    vec3 c = textureLod(u_scene, uv, 0.).rgb;
    vec3 base = c + q.x * (c - .5 * (a + b)) + q.y * (c - .5 * (d + e));
    vec3 lo = min(c, min(min(a, b), min(d, e)));
    vec3 hi = max(c, max(max(a, b), max(d, e)));
    base = clamp(base, lo, hi);
#ifndef ZSR_MISSED
    float correction = zsr_correction(p, pc.size.zw);
#endif
    // Include the actual four texels in the clamp. A narrow bright
    // stroke can be much brighter than any of the five bilinear taps.
    // Gather at the cell centre. Gathering at uv can round to the next
    // cell before fract(p) wraps, exchanging the left and right limits.
    highp vec2 centre = (floor(p) + 1.) * pc.size.xy;
    vec4 r = textureGather(u_scene, centre, 0);
    vec4 g = textureGather(u_scene, centre, 1);
    vec4 b4 = textureGather(u_scene, centre, 2);
    // Each corner fades into c as it leaves the footprint. The shared
    // corners have the same weight on either side of an integer position.
    vec4 weight = min(vec4(1. - f.x, f.x, 1. - f.x, f.x),
                      vec4(1. - f.y, 1. - f.y, f.y, f.y));
    weight = min(weight * 4., 1.);
    vec3 tl = mix(c, vec3(r.w, g.w, b4.w), weight.x);
    vec3 tr = mix(c, vec3(r.z, g.z, b4.z), weight.y);
    vec3 bl = mix(c, vec3(r.x, g.x, b4.x), weight.z);
    vec3 br = mix(c, vec3(r.y, g.y, b4.y), weight.w);
    lo = min(lo, min(min(tl, tr), min(bl, br)));
    hi = max(hi, max(max(tl, tr), max(bl, br)));
    const float headroom = 5. / 255.;
#ifdef ZSR_MISSED
    // The NPU packet for this draw is absent. Reconstruct an edge from
    // this image alone. A within-cell slope can jump at a boundary,
    // so fade its contribution on that axis with 4f(1-f). A diagonal
    // uses both factors. No knot reads or feature pass on this path.
    const vec3 axis = vec3(.2126, .7152, .0722);
    vec4 z = axis.r * r + axis.g * g + axis.b * b4;
    vec2 phase = 4. * q;
    vec2 sub = vec2(mix(z.z - z.w, z.y - z.x, f.y), mix(z.x - z.w, z.y - z.z, f.x));
    vec2 slope = .5 * vec2(dot(b - a, axis), dot(e - d, axis));
    vec2 curve = vec2(dot(c - .5 * (a + b), axis), dot(c - .5 * (d + e), axis));
    float norm = .10 + dot(abs(curve) + abs(slope), vec2(1.));
    float local = dot(phase, abs(sub));
    float diff = dot(phase, abs(sub - slope));
    // A linear ramp has no curvature and the two slopes agree.
    float gate = min(25. * (abs(curve.x) + abs(curve.y) + diff), 1.);
    vec2 grad = slope / norm;
    float diagonal = dot(z, vec4(-1., 1., -1., 1.)) * phase.x * phase.y * grad.x * grad.y;
    float power = dot(vec2(1.), abs(slope));
    float edge = dot(sub * phase, f - .5);
    float along = (abs(slope.y) - abs(slope.x)) * (curve.x * phase.x - curve.y * phase.y);
    float bend = .5 * dot(curve, phase);
    float lap = .5 * (curve.x + curve.y);
    // Fit to registered synthetic patches. Limit the adjustment to
    // fourteen code levels before the usual colour and output clamps.
    float delta = -1.17874 * diagonal + 2.17987 * bend * local / (norm + local)
                + (-.56211 * along - .81513 * edge * power * gate
                   + (-.85776 * bend - .63143 * lap + .46710 * edge) * diff) / norm;
    float correction = pc.out_size.w * clamp(pc.out_size.z * delta, -.055, .055);
#endif
    // A green stroke should gain green when its brightness is restored.
    // Remove the neutral part, already present in the luma correction.
    vec4 guide = zsr_colour(a - c, b - c, d - c, e - c);
#ifndef ZSR_MISSED
    // Low contrast alone is ambiguous. A large, consistent predicted
    // correction can also indicate a real stroke. Fade both the network
    // and the cubic boost where neither supplies evidence of detail.
    float quiet = 1. - smoothstep(.035, .39, guide.w + 6. * abs(correction));
    // Near 1:1 even a small change to the interpolation can remove the
    // only evidence for a fine line. Use both axes for unequal ratios.
    float area = (pc.size.z / pc.out_size.x) * (pc.size.w / pc.out_size.y);
    quiet *= 1. - smoothstep(.50, .94, area);
    vec3 dx = c - .5 * (a + b), dy = c - .5 * (d + e);
    correction *= (1. - quiet) * zsr_ramp_gain(zsr_curvature(dx, dy), correction, guide.w);
    base = mix(base, c, pc.out_size.w * quiet);
#endif
    vec3 tint = clamp(correction * (guide.rgb - guide.w), -.05, .05);
    outColor = vec4(clamp(base + correction + .82 * tint, lo - headroom, hi + headroom), 1.);
}
