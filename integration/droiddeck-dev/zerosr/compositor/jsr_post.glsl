// The three estimates below span four accepted source frames. Coordinates
// are in source pixels except for the registered flow in output pixels.
// A valid ledger alone says nothing about a thin feature's visibility.
layout(set = 0, binding = 2) uniform mediump sampler2D u_moves;
layout(set = 0, binding = 10) uniform sampler2D u_screen;
layout(set = 0, binding = 11) uniform sampler2D u_lastflow;
layout(set = 0, binding = 12) uniform sampler2D fit;

float hi4(vec4 v) { return max(max(v.x, v.y), max(v.z, v.w)); }
float low4(vec4 v) { return min(min(v.x, v.y), min(v.z, v.w)); }

// Gather only around the predicted subpixel location. Both agreement
// with the surrounding colour and a signed contribution from at least
// two earlier frames are required to draw a missing stroke.
vec4 trail(sampler2D frame, vec2 pos, vec2 k, float centre) {
    vec2 u = (pos + .5) * k;
    vec4 q = textureGather(frame, u, 1) - centre;
    vec2 x = fract(pos);
    vec4 dx = vec4(-x.x, 1. - x.x, 1. - x.x, -x.x);
    vec4 dy = vec4(1. - x.y, 1. - x.y, -x.y, -x.y);
    vec4 wt = exp2(-11.0 * (dx * dx + dy * dy));
    float same = low4(abs(q));
    return vec4(dot(wt, q), dot(wt, vec4(1.)), same, hi4(abs(q)));
}

vec2 applyModel(vec2 v, int interval) {
    vec4 a = texelFetch(fit, ivec2(0, interval), 0), b = texelFetch(fit, ivec2(1, interval), 0);
    vec3 p = vec3(1., v);
    return vec2(dot(a.xyz, p), dot(b.xyz, p)) + v * dot(v, vec2(a.w, b.w));
}
float evidence(int interval) {
    vec4 q = texelFetch(fit, ivec2(2, interval), 0);
    return q.x * q.y * q.w;
}

float pose(int i) { return texelFetch(fit, ivec2(2, i), 0).z; }
float post_wire(vec2 k, vec2 s, float ext) {

    float conf = min(evidence(0), min(evidence(1), evidence(2)));
    float guard = min(pose(0), min(pose(1), pose(2)));
    if (conf < .44 || guard < .05) return 0.;
    vec2 base = (src + .5 - pc.size.xy * .5) / pc.size.y;
    vec2 F = applyModel(base, 0);
    guard *= smoothstep(.44, .58, conf);
    float velocity = dot(F, F);
    if (velocity < .8 || ext > .18 || velocity > 3200.) return 0.;
    vec2 shift = F * pc.size.xy / pc.size.zw;
    vec2 pa = src + pc.er[0].xy + shift;
    vec2 step2 = shift + applyModel(base + shift / pc.size.y, 1) * pc.size.xy / pc.size.zw;
    vec2 pb = src + pc.er[1].xy + step2;
    if (length(2. * shift - step2) > .8) return 0.;
    vec2 pd = src + pc.er[2].xy + step2 + applyModel(base + step2 / pc.size.y, 2) * pc.size.xy / pc.size.zw;
    if (any(lessThan(min(min(pd, pb), pa), vec2(2))) || any(greaterThan(max(max(pd, pb), pa), pc.size.xy - 3.)))
        return 0.;
    vec4 now4 = textureGather(u_cur, (s + .5) * k, 1);
    float curSpread = hi4(now4) - low4(now4);
    if (curSpread > .13) return 0.;
    float centre = dot(now4, vec4(.25));
    vec4 a = trail(prior1, pa, k, centre), b = trail(prior2, pb, k, centre), d = trail(prior3, pd, k, centre);
    float level = max(max(a.w, b.w), d.w);
    float agreement = max(max(a.z, b.z), d.z);
    float support = smoothstep(.15, .55, conf) * (1. - smoothstep(.04, .24, curSpread / (level + .03))) *
                    (1. - smoothstep(.012, .05, agreement)) * smoothstep(.035, .12, level);
    float evidence = abs(a.x + b.x + d.x);
    float consistency = evidence / (abs(a.x) + abs(b.x) + abs(d.x) + .004);
    support *= smoothstep(.40, .85, consistency);
    float total = 1. + a.y + b.y + d.y;
    float delta = (a.x + b.x + d.x) / total;
    vec3 rank = abs(vec3(a.x, b.x, d.x));
    float second = rank.x + rank.y + rank.z - max(rank.x, max(rank.y, rank.z)) - min(rank.x, min(rank.y, rank.z));
    support *= smoothstep(.001, .010, second) * smoothstep(.25, .55, conf);
    return guard * support * clamp(delta, -0.18, 0.18);
}

#include "post_weights.glsl"
