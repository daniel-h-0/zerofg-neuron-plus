// Each source texel owns four samples of the predicted correction.
// xy   The vertex and the midpoint to its right.
// zw   The midpoint below the vertex and the centre of this cell.
// At a boundary both patches use the same three samples. Evaluate the
// tensor product of the quadratic bases through 0, 1/2 and 1.
layout(set = 1, binding = 0) uniform Net { mediump vec4 scale; } net;
layout(set = 2, binding = 0) uniform highp sampler2D u_cells;

mediump float zsr_correction(highp vec2 p, highp vec2 size) {
    highp vec2 q = clamp(p, vec2(0.), size - 1.);
    highp ivec2 lo = ivec2(q);
    // The clamp uses the logical scene. The GPU can reuse a larger
    // allocation, so normalize the gather by its actual extent.
    // At the cell centre, gather order is BL, BR, TR, TL. TL owns knot w.
    highp vec2 uv = (vec2(lo) + 1.) / vec2(textureSize(u_cells, 0));
    mediump vec4 vx = ((textureGather(u_cells, uv, 0) * 255. - 128.) / 127.) * net.scale.x;
    mediump vec4 vy = ((textureGather(u_cells, uv, 1) * 255. - 128.) / 127.) * net.scale.y;
    mediump vec4 vz = ((textureGather(u_cells, uv, 2) * 255. - 128.) / 127.) * net.scale.z;
    mediump float vw = ((texelFetch(u_cells, lo, 0).a * 255. - 128.) / 127.) * net.scale.w;
    mediump vec4 a = vec4(vx.w, vy.w, vz.w, vw);
    mediump vec3 b = vec3(vx.z, vy.z, vz.z);
    mediump vec2 c = vec2(vx.x, vy.x);
    mediump float d = vx.y;
    mediump vec2 f = q - vec2(lo), m = 4. * f * (1. - f);
    mediump vec2 l = 1. - f - .5 * m, r = f - .5 * m;
    return l.y * (l.x * a.x + m.x * a.y + r.x * b.x)
         + m.y * (l.x * a.z + m.x * a.w + r.x * b.z)
         + r.y * (l.x * c.x + m.x * c.y + r.x * d);
}

// Fit colour changes to luma changes around the bilinear centre.
// The same four neighbours already provide the cubic reconstruction.
// The fourth component measures how much to trust the fit. A flat
// or isoluminant region has no reliable direction.
mediump vec4 zsr_colour(mediump vec3 l, mediump vec3 r, mediump vec3 u, mediump vec3 d) {
    const mediump vec3 axis = vec3(.2126, .7152, .0722);
    mediump vec3 cov = l * dot(l, axis) + r * dot(r, axis) + u * dot(u, axis) + d * dot(d, axis);
    mediump float energy = dot(cov, axis);
    return vec4(cov, energy) / (energy + .002);
}

// Both second differences vanish on a ramp. Test all three channels
// so a colour edge at constant brightness is protected too.
mediump float zsr_curvature(mediump vec3 dx, mediump vec3 dy) {
    mediump vec3 curvature = abs(dx) + abs(dy);
    return max(curvature.r, max(curvature.g, curvature.b));
}

// Repeating correction knots on a ramp can print a grid. Keep strong
// predicted strokes. Below one code of local contrast let the existing
// quiet-area and near-native policies handle very faint lines.
mediump float zsr_ramp_gain(mediump float curvature, mediump float delta, mediump float energy) {
    return max(1. - smoothstep(.002, .014, energy),
               max(smoothstep(0.25 / 255., 0.4 / 255., curvature),
                   smoothstep(2.25 / 255., 4.0 / 255., abs(delta))));
}
