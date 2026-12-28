// Gather order is bottom left, bottom right, top right, top left.
// In each phase, measure the nearest green sample and the effect of
// tightening the support about the actual projected point.
ZSR_PHASE vec4 rawPhase(mediump sampler2D tex, vec2 pos, vec2 k, float ref, float inv,
              out ZSR_PHASE vec4 geometry, out ZSR_PHASE vec4 moment) {
    ZSR_PHASE vec4 y = (textureGather(tex, (pos + .5) * k, 1) - ref) * inv;
    vec2 p = fract(pos);
    ZSR_PHASE vec4 dx = vec4(-p.x, 1. - p.x, 1. - p.x, -p.x);
    ZSR_PHASE vec4 dy = vec4(1. - p.y, 1. - p.y, -p.y, -p.y);
    ZSR_PHASE vec4 rr = dx * dx + dy * dy;
    ZSR_PHASE vec4 kernel = exp2(-6. * rr);
    ZSR_PHASE float sum = dot(kernel, vec4(1.));
    ZSR_PHASE vec4 weight = kernel * (1. / sum);
    ZSR_PHASE float sampleY = dot(y, weight);
    ZSR_PHASE float variation = dot(weight, abs(y - sampleY));
    ZSR_PHASE float centre = mix(mix(y.w, y.z, p.x), mix(y.x, y.y, p.x), p.y);
    ZSR_PHASE float raw = p.y < .5 ? (p.x < .5 ? y.w : y.z) : (p.x < .5 ? y.x : y.y);
    ZSR_PHASE vec2 grad = .5 * vec2(y.y + y.z - y.x - y.w, y.x + y.y - y.z - y.w);
    ZSR_PHASE vec2 mu = vec2(dot(weight, dx), dot(weight, dy));
    geometry = vec4(low4(rr), hi4(y) - low4(y), sum, variation);
    moment = vec4(grad, dot(grad, mu), dot(weight, rr));
    return vec4(raw, sampleY, sampleY - centre, sampleY - dot(mu, grad));
}
