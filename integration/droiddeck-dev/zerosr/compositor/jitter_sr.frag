#version 450

// Period-four resolve. Use the spatial filter for fixed pixels, combine
// phase-aligned history on still surfaces and undo the current jitter on
// moving surfaces. The optional R8 correction comes from Grid or Hexagon.
// JSR_HTP_CELLS reads a 1920x1080 correction in the HTP output layout.
// JSR_SPATIAL_ONLY skips the temporal stages for unlocked input.
// JSR_TEMPORAL_DETAIL enables neighborhood support and a centered filter
// for fixed strokes. The standard build retains the original instruction order.

precision mediump float;
precision mediump int;

layout(push_constant) uniform PC {
    highp vec4 ndc;      // (x0, y0, x1, y1) for upscale.vert
    highp vec2 in_size;  // native game scene dimensions (W, H)
    highp vec2 out_size; // output compositor dimensions (CW, CH)
    highp vec2 j0;       // jitter offset of u_h0 in source pixels
    highp vec2 j1;       // jitter offset of u_h1
    highp vec2 j2;       // jitter offset of u_h2
    highp vec2 j3;       // jitter offset of u_h3
    highp vec4 params;   // x: mode (1=Hybrid, 2=split A/B, 3=state map), y: sharp, z: sigma_inv, w: sign (+1/-1)
    highp vec4 gates;    // x: static_thresh, y: motion_lo, z: motion_hi, w: hist_ready (0 or 1)
    highp vec4 grid_cfg; // x: grid_side (0=off, 3=Grid15/ZSR1, 4=Grid20/ZSR2, 5=continuous), y: grid_strength, z: unused, w: unused
} pc;

#ifdef JSR_SCENE
// Read from the same descriptor as the first Grid layer.
layout(set = 1, binding = 0) uniform sampler2D u_h0;
#else
layout(set = 0, binding = 0) uniform sampler2D u_h0;
#endif
layout(set = 0, binding = 1) uniform sampler2D u_h1;
layout(set = 0, binding = 2) uniform sampler2D u_h2;
layout(set = 0, binding = 3) uniform sampler2D u_h3;
layout(set = 0, binding = 4) uniform sampler2D u_res;
layout(set = 0, binding = 5) uniform sampler2D u_motion;
layout(set = 0, binding = 6) uniform sampler2D u_cam;

layout(location = 0) in highp vec2 fragTexCoord;
layout(location = 0) out vec4 outColor;

float max3(vec3 v) {
    return max(v.r, max(v.g, v.b));
}

float luma_rgb(vec3 c) {
    return dot(c, vec3(0.299, 0.587, 0.114));
}

vec3 rgb_to_ycocg(vec3 c) {
    float co = c.r - c.b;
    float t  = c.b + 0.5 * co;
    float cg = c.g - t;
    float y  = t + 0.5 * cg;
    return vec3(y, co, cg);
}

vec3 ycocg_to_rgb(vec3 c) {
    float t = c.x - 0.5 * c.z;
    float g = c.z + t;
    float b = t - 0.5 * c.y;
    float r = b + c.y;
    return vec3(r, g, b);
}

vec3 clip_aabb_ray(vec3 q, vec3 lo, vec3 hi) {
    vec3 center = 0.5 * (lo + hi);
    vec3 ext = max(0.5 * (hi - lo), vec3(1e-4));
    vec3 v = q - center;
    vec3 vu = abs(v) / ext;
    float m = max(vu.x, max(vu.y, vu.z));
    return (m > 1.0) ? (center + v / m) : q;
}

#ifdef JSR_HTP_CELLS
layout(set = 1, binding = 0) uniform samplerBuffer u_cells;

// One row of cells contains side * 1920 bytes. The NPU stores each
// side-by-side block in row-major order before moving to the next block.
// For p = side * c + f, the address is
//   (c.y * 1920 / side + c.x) * side * side + f.y * side + f.x.
// Substitute f = p - side * c to avoid both remainders.
highp uint cell_index(highp ivec2 op) {
    highp uvec2 p = uvec2(op);
    if (pc.grid_cfg.x < 3.5) {
        // floor(p * 1366 / 4096) == floor(p / 3) for 0 <= p < 2048.
        // The positive approximation error is p / 6144, below 1/3.
        highp uvec2 c = (p * 1366u) >> 12u;
        return c.y * 5751u + c.x * 6u + p.y * 3u + p.x;
    }
    return (p.y >> 2u) * 7664u + (p.x >> 2u) * 12u + p.y * 4u + p.x;
}
#endif

float fetch_grid_residual(highp ivec2 op) {
#ifdef JSR_HTP_CELLS
    highp uint idx = cell_index(op);
    float raw = texelFetch(u_cells, int(idx)).r;
#else
    float raw = texelFetch(u_res, op, 0).r;
#endif
    return (raw * 255.0 - 128.0) * (0.46 / 127.0) * float(pc.grid_cfg.y);
}

// The history has one mip and matching min/mag filters. In the detail
// variant use explicit LOD where neighboring pixels choose different paths.
#ifdef JSR_TEMPORAL_DETAIL
#define SAMPLE_HISTORY(tex, uv) textureLod(tex, uv, 0.0)
#else
#define SAMPLE_HISTORY(tex, uv) texture(tex, uv)
#endif

// Five bilinear samples approximate the clamped Catmull-Rom filter.
// On 2D isotropic spikes (binary foliage twigs differing from both axial pairs),
// smoothly damp the learned residual while preserving 1D edges, rocks and text.
#if defined(JSR_HTP_CELLS) && defined(JSR_TEMPORAL_DETAIL)
vec3 sample_cell5(sampler2D tex, highp vec2 p_src, highp vec2 inv_in, float delta, bool aligned) {
#else
vec3 sample_catmull5_grid(sampler2D tex, highp vec2 p_src, highp vec2 inv_in, float delta) {
#endif
    highp vec2 pos = p_src + 0.5;
    highp vec2 tc1 = floor(pos - 0.5) + 0.5;
    vec2 f = vec2(pos - tc1);
    vec2 f2 = f * f;
    vec2 f3 = f2 * f;

    vec2 w0 = f2 - 0.5 * (f3 + f);
    vec2 w1 = 1.5 * f3 - 2.5 * f2 + 1.0;
    vec2 w3 = 0.5 * (f3 - f2);
    vec2 w2 = 1.0 - w0 - w1 - w3;

    vec2 w12 = w1 + w2;
    vec2 off12 = w2 / max(w12, vec2(1e-4));
    highp vec2 tc0 = (tc1 - 1.0) * inv_in;
    highp vec2 tc3 = (tc1 + 2.0) * inv_in;
    highp vec2 tc12 = (tc1 + off12) * inv_in;

    highp vec2 uv0 = vec2(tc12.x, tc0.y);
    highp vec2 uv1 = vec2(tc0.x, tc12.y);
    highp vec2 uv2 = vec2(tc12.x, tc12.y);
    highp vec2 uv3 = vec2(tc3.x, tc12.y);
    highp vec2 uv4 = vec2(tc12.x, tc3.y);

    vec3 c0 = SAMPLE_HISTORY(tex, uv0).rgb;
    vec3 c1 = SAMPLE_HISTORY(tex, uv1).rgb;
    vec3 c2 = SAMPLE_HISTORY(tex, uv2).rgb;
    vec3 c3 = SAMPLE_HISTORY(tex, uv3).rgb;
    vec3 c4 = SAMPLE_HISTORY(tex, uv4).rgb;

    float s0 = w12.x * w0.y;
    float s1 = w0.x * w12.y;
    float s2 = w12.x * w12.y;
    float s3 = w3.x * w12.y;
    float s4 = w12.x * w3.y;

    vec3 sum = (c0 * s0 + c1 * s1 + c2 * s2 + c3 * s3 + c4 * s4) / max(s0 + s1 + s2 + s3 + s4, 1e-4);
    vec3 mn = min(c2, min(min(c0, c1), min(c3, c4)));
    vec3 mx = max(c2, max(max(c0, c1), max(c3, c4)));
#if defined(JSR_SPATIAL_ONLY) && !defined(JSR_HTP_CELLS)
    // The twig gate can amplify rounding of a bilinear sample between
    // axes. Only refine the centre for continuous Grid where the maximum
    // slope of the gated correction exceeds one. Leave the base and clamp
    // above intact. The gather footprint is centred between the four taps.
    if (pc.grid_cfg.x == 5.0 && abs(delta) > 0.06 / (1.5 * 0.95)) {
        highp vec2 uv = (tc1 + 0.5) * inv_in;
        highp vec2 w = vec2(1.0 - off12.x, off12.x);
        highp vec4 weights = vec4(w * off12.y, w.yx * (1.0 - off12.y));
        c2 = vec3(dot(textureGather(tex, uv, 0), weights),
                  dot(textureGather(tex, uv, 1), weights),
                  dot(textureGather(tex, uv, 2), weights));
    }
#endif
    float iso = min(max3(abs(c2 - 0.5 * (c1 + c3))), max3(abs(c2 - 0.5 * (c0 + c4))));
    float d = delta * (1.0 - 0.95 * smoothstep(0.025, 0.085, iso));
#if defined(JSR_HTP_CELLS) && defined(JSR_TEMPORAL_DETAIL)
    vec3 old = clamp(sum, mn, mx) + d;
    if (!aligned || d == 0.0) return old;

    // Allow a learned correction to cancel overshoot before clipping.
    // Only the side toward the correction may extend beyond the five taps.
    vec3 corrected = clamp(sum + d, mn + min(d, 0.0), mx + max(d, 0.0));
    // At a high-contrast edge or an isolated stroke with similar opposing
    // samples, halve any excursion instead. Use one blend weight for RGB.
    float span = max3(mx - mn);
    float opposite = max3(max(abs(c0 - c4), abs(c1 - c3)));
    float keep = clamp(min(3.5 - 4.0 * span, 16.0 * opposite), 0.0, 1.0);
    vec3 edge = 0.5 * (old + clamp(old, mn, mx));
    return mix(edge, corrected, keep);
}

vec3 sample_catmull5(sampler2D tex, highp vec2 p_src, highp vec2 inv_in) {
    return sample_cell5(tex, p_src, inv_in, 0.0, false);
}

vec3 sample_detail_grid(highp ivec2 op, highp vec2 pos, highp vec2 inv_in, int gside, bool aligned) {
    float delta = (gside == 3 || gside == 4 || gside == 5) ? fetch_grid_residual(op) : 0.0;
    return clamp(sample_cell5(u_h0, pos, inv_in, delta, aligned), 0.0, 1.0);
}
#else
    return clamp(clamp(sum, mn, mx) + vec3(d), 0.0, 1.0);
}

vec3 sample_catmull5(sampler2D tex, highp vec2 p_src, highp vec2 inv_in) {
    return sample_catmull5_grid(tex, p_src, inv_in, 0.0);
}
#endif

vec3 sample_spatial_grid(highp ivec2 op, highp vec2 p_src, highp vec2 inv_in, int gside) {
    float delta = (gside == 3 || gside == 4 || gside == 5) ? fetch_grid_residual(op) : 0.0;
#if defined(JSR_HTP_CELLS) && defined(JSR_TEMPORAL_DETAIL)
    return clamp(sample_cell5(u_h0, p_src, inv_in, delta, false), 0.0, 1.0);
#else
    return sample_catmull5_grid(u_h0, p_src, inv_in, delta);
#endif
}

// Collapse the separable 2x2 weights to one bilinear sample per phase.
// The rational kernel approximates the Gaussian with no exponential.
void accum_frame_fast(sampler2D tex, highp vec2 p, highp vec2 jk, highp vec2 inv_in,
                      float k_sharp,
                      inout vec3 sum_s, inout float w_s,
                      inout vec3 sum_b,
                      inout vec3 c_min, inout vec3 c_max) {
    highp vec2 pk = p + jk;
    highp vec2 b = floor(pk);
    vec2 f = vec2(pk - b);
    vec2 f1 = 1.0 - f;

    // Each axis has weights (1 + k * distance^2)^-2.
    vec2 t_x = 1.0 + k_sharp * vec2(f.x * f.x, f1.x * f1.x);
    vec2 t_y = 1.0 + k_sharp * vec2(f.y * f.y, f1.y * f1.y);
    vec2 sx = 1.0 / (t_x * t_x);
    vec2 sy = 1.0 / (t_y * t_y);

    float sum_x = sx.x + sx.y;
    float sum_y = sy.x + sy.y;
    vec2 frac_g = vec2(sx.y / max(sum_x, 1e-4), sy.y / max(sum_y, 1e-4));
    highp vec2 uv = (b + frac_g + 0.5) * inv_in;
    vec3 c = SAMPLE_HISTORY(tex, uv).rgb;

    float wk = sum_x * sum_y;
    sum_s += c * wk;
    w_s   += wk;
    sum_b += c;
    c_min = min(c_min, c);
    c_max = max(c_max, c);
}

// Symmetric 2-tap bilinear low-pass centered on integer source pixel c0
// (averages 7 texels in the 3x3 neighborhood around c0).
vec3 box_lowpass(sampler2D tex, highp vec2 pt, highp vec2 inv_in) {
    return 0.5 * (SAMPLE_HISTORY(tex, pt * inv_in).rgb +
                  SAMPLE_HISTORY(tex, (pt + 1.0) * inv_in).rgb);
}

void main() {
    highp vec2 one2 = vec2(1.0);
    highp vec2 inv_in = one2 / max(pc.in_size, one2);
    // Match the compute head, including exact pixel centers on an unchanged axis.
    highp vec2 p = gl_FragCoord.xy * (pc.in_size / pc.out_size) - 0.5;
    highp ivec2 in_max = ivec2(pc.in_size) - 1;
    highp ivec2 out_max = ivec2(pc.out_size) - 1;
    highp ivec2 op = clamp(ivec2(gl_FragCoord.xy), ivec2(0), out_max);
    int mode = int(pc.params.x + 0.5);
    int gside = int(pc.grid_cfg.x + 0.5);

#ifdef JSR_SPATIAL_ONLY
    outColor = vec4(sample_spatial_grid(op, p, inv_in, gside), 1.0);
#else
    // Pure spatial ZeroSR Grid when unlocked (2D game / TAA auto-skip / FSR4 / startup) or split left
    if (pc.gates.w < 0.5 || (mode == 2 && fragTexCoord.x < 0.499)) {
        outColor = vec4(sample_spatial_grid(op, p, inv_in, gside), 1.0);
        return;
    }
    if (mode == 2 && abs(fragTexCoord.x - 0.5) < (1.2 / max(pc.out_size.x, 1.0))) {
        outColor = vec4(0.15, 0.95, 0.45, 1.0);
        return;
    }

    // All fragments in this frame read the same camera gate.
    float g_cam = texelFetch(u_cam, ivec2(0), 0).r;
    highp ivec2 c0 = clamp(ivec2(round(p)), ivec2(0), in_max);
    highp ivec2 m_max = max((ivec2(pc.in_size) + 1) / 2 - 1, ivec2(0));
    highp ivec2 mc = clamp(c0 >> 1, ivec2(0), m_max);
    vec4 m0 = texelFetch(u_motion, mc, 0);

    float st_thr = max(float(pc.gates.x), 0.001);

    // During a turn the motion map and current frame are sufficient.
    if (g_cam >= 0.995) {
        float w_static = 1.0 - smoothstep(st_thr * 0.5, st_thr * 2.0, m0.g);
#ifdef JSR_TEMPORAL_DETAIL
        // A fixed stroke can share a 2x2 block with moving background.
        // Require both small changes and contrast that dominates them.
        float anchor = smoothstep(0.10, 0.23, m0.b - 2.0 * m0.g - m0.r);
        anchor *= 1.0 - smoothstep(0.034, 0.07, max(m0.g, m0.r));
        if (anchor > 0.0 && w_static <= 0.5) {
            // Repeating stripes can agree every cycle during a pan.
            // Look for at least one lower-contrast block beside this edge.
            vec4 b = vec4(
                texelFetch(u_motion, clamp(mc + ivec2(-1, 0), ivec2(0), m_max), 0).b,
                texelFetch(u_motion, clamp(mc + ivec2( 1, 0), ivec2(0), m_max), 0).b,
                texelFetch(u_motion, clamp(mc + ivec2( 0,-1), ivec2(0), m_max), 0).b,
                texelFetch(u_motion, clamp(mc + ivec2( 0, 1), ivec2(0), m_max), 0).b);
            anchor *= 1.0 - smoothstep(0.07, 0.17, min(min(b.x, b.y), min(b.z, b.w)));
        }
        highp vec2 p_use = (w_static > 0.5) ? p : p + (1.0 - anchor) * pc.params.w * pc.j0;
#else
        highp vec2 p_use = (w_static > 0.5) ? p : (p + pc.params.w * pc.j0);
#endif
#if defined(JSR_HTP_CELLS) && defined(JSR_TEMPORAL_DETAIL)
        // A full anchor also samples at p, even when the block itself moves.
        // Use the same bounds on both sides of the camera threshold.
        bool aligned = w_static > 0.5 || anchor >= 1.0;
        highp ivec2 op_u = aligned ? op : clamp(ivec2(round((p_use + 0.5) * (pc.out_size * inv_in) - 0.5)), ivec2(0), out_max);
        vec3 col = sample_detail_grid(op_u, p_use, inv_in, gside, aligned);
#else
        highp ivec2 op_u = (w_static > 0.5) ? op : clamp(ivec2(round((p_use + 0.5) * (pc.out_size * inv_in) - 0.5)), ivec2(0), out_max);
        vec3 col = sample_spatial_grid(op_u, p_use, inv_in, gside);
#endif
        if (mode == 3) {
            vec3 tint = (w_static > 0.5) ? vec3(0.15, 0.45, 1.0) : vec3(1.0, 0.2, 0.15);
#ifdef JSR_TEMPORAL_DETAIL
            tint = mix(tint, vec3(0.15, 0.45, 1.0), anchor);
#endif
            col = mix(col, tint, 0.45);
        }
        outColor = vec4(col, 1.0);
        return;
    }

    // Refine potentially fixed HUD borders at source pixel resolution.
    float d_cross = m0.g;
    if (d_cross > st_thr * 0.5) {
        vec3 a0 = texelFetch(u_h0, c0, 0).rgb;
        vec3 a1 = texelFetch(u_h1, c0, 0).rgb;
        vec3 a2 = texelFetch(u_h2, c0, 0).rgb;
        vec3 a3 = texelFetch(u_h3, c0, 0).rgb;
        d_cross = max(max3(abs(a0 - a1)), max(max3(abs(a0 - a2)), max3(abs(a0 - a3))));
    }
    float w_static = 1.0 - smoothstep(st_thr * 0.5, st_thr * 2.0, d_cross);

#ifdef JSR_TEMPORAL_DETAIL
    // R compares four same-phase pairs. G responds to subpixel offsets.
    // Both use the same center and four axial neighbors.
    vec2 change = m0.rg;
    change = max(change, texelFetch(u_motion, clamp(mc + ivec2(-1, 0), ivec2(0), m_max), 0).rg);
    change = max(change, texelFetch(u_motion, clamp(mc + ivec2( 1, 0), ivec2(0), m_max), 0).rg);
    change = max(change, texelFetch(u_motion, clamp(mc + ivec2( 0,-1), ivec2(0), m_max), 0).rg);
    change = max(change, texelFetch(u_motion, clamp(mc + ivec2( 0, 1), ivec2(0), m_max), 0).rg);

    float d_same = change.x;
#else
    float d_same = m0.r;
    d_same = max(d_same, texelFetch(u_motion, clamp(mc + ivec2(-1, 0), ivec2(0), m_max), 0).r);
    d_same = max(d_same, texelFetch(u_motion, clamp(mc + ivec2( 1, 0), ivec2(0), m_max), 0).r);
    d_same = max(d_same, texelFetch(u_motion, clamp(mc + ivec2( 0,-1), ivec2(0), m_max), 0).r);
    d_same = max(d_same, texelFetch(u_motion, clamp(mc + ivec2( 0, 1), ivec2(0), m_max), 0).r);
#endif

    float luma_scale = mix(0.65, 1.35, clamp(m0.a, 0.0, 1.0));
    float mo_lo = float(pc.gates.y) * luma_scale;
    float mo_hi = max(float(pc.gates.z) * luma_scale, mo_lo + 0.005);
    float w_move = max(smoothstep(mo_lo, mo_hi, d_same), g_cam);

#ifdef JSR_TEMPORAL_DETAIL
    // A fixed sky pixel beside a wire can still receive different filtered
    // colors each phase. Admit history when the neighborhood responds to
    // jitter and remains stable across cycles. Fade out as the camera moves.
    float stable = 1.0 - smoothstep(0.002, 0.009, d_same);
    float support = smoothstep(st_thr * 0.5, st_thr * 2.0, change.g);
    float correction = stable * support * (1.0 - g_cam);

    // Keep the spatial filter on sharp strokes with little phase response.
    // A strong response nearby can come from a thin wire, even if the
    // center stays fixed. In that case retain the four-phase correction.
    correction *= 1.0 - smoothstep(0.025, 0.12, m0.b - 2.0 * m0.g)
                      * (1.0 - smoothstep(0.035, 0.125, change.g));

    // Center the remaining history filter without changing motion offsets.
    float center_lock = correction * w_static * smoothstep(0.01, 0.08, m0.b - m0.g);
    w_static *= 1.0 - correction;
#endif

    float w_rest = (1.0 - w_static) * (1.0 - w_move);
    float w_motion = (1.0 - w_static) * w_move;

    highp float phase_scale = pc.params.w;
    vec3 c_jsr = vec3(0.0);
    if (w_rest > 0.001) {
        float k_sharp = max(float(pc.params.z), 1.0) * 0.5;
        float sharp_eff = float(pc.params.y);
#ifdef JSR_TEMPORAL_DETAIL
        k_sharp *= 1.0 + center_lock;
        phase_scale *= 1.0 - center_lock * 0.75;
#endif
        // On 2D isotropic high-frequency foliage speckles (0.5-px twigs differing
        // from both axial pairs), calm phase peaking and unsharp overshoot so
        // fine twigs neither sparkle at rest nor breathe across wind-sway gates.
        // 1D edges (rocks, roads, text, strokes) keep iso_h0 ~ 0 and stay 100% sharp.
        if (d_cross > 0.04) {
            vec3 hC = texelFetch(u_h0, c0, 0).rgb;
            vec3 hW = texelFetch(u_h0, clamp(c0 + ivec2(-1, 0), ivec2(0), in_max), 0).rgb;
            vec3 hE = texelFetch(u_h0, clamp(c0 + ivec2( 1, 0), ivec2(0), in_max), 0).rgb;
            vec3 hN = texelFetch(u_h0, clamp(c0 + ivec2( 0,-1), ivec2(0), in_max), 0).rgb;
            vec3 hS = texelFetch(u_h0, clamp(c0 + ivec2( 0, 1), ivec2(0), in_max), 0).rgb;
            float iso_h0 = min(max3(abs(hC - 0.5 * (hW + hE))),
                               max3(abs(hC - 0.5 * (hN + hS))));
            float w_fol = smoothstep(0.032, 0.085, iso_h0);
            k_sharp *= 1.0 - 0.85 * w_fol;
            sharp_eff *= 1.0 - w_fol;
        }
        vec3 sum_s = vec3(0.0), sum_b = vec3(0.0);
        float ws = 0.0;
        vec3 c_min = vec3(10.0), c_max = vec3(-10.0);
        accum_frame_fast(u_h0, p, phase_scale * pc.j0, inv_in, k_sharp, sum_s, ws, sum_b, c_min, c_max);
        accum_frame_fast(u_h1, p, phase_scale * pc.j1, inv_in, k_sharp, sum_s, ws, sum_b, c_min, c_max);
        accum_frame_fast(u_h2, p, phase_scale * pc.j2, inv_in, k_sharp, sum_s, ws, sum_b, c_min, c_max);
        accum_frame_fast(u_h3, p, phase_scale * pc.j3, inv_in, k_sharp, sum_s, ws, sum_b, c_min, c_max);
        vec3 base_c = sum_s / max(ws, 1e-4);
        vec3 broad_c = sum_b * 0.25;
        c_jsr = clamp(base_c + sharp_eff * (base_c - broad_c), c_min, c_max);
    }

#if defined(JSR_HTP_CELLS) && defined(JSR_TEMPORAL_DETAIL)
    vec3 c_static = (w_static > 0.001) ? sample_detail_grid(op, p, inv_in, gside, true) : vec3(0.0);
#else
    vec3 c_static = (w_static > 0.001) ? sample_spatial_grid(op, p, inv_in, gside) : vec3(0.0);
#endif
    vec3 c_motion = vec3(0.0);
    if (w_motion > 0.001) {
        // When the camera is not panning, local motion often comes from thin
        // swaying alpha-tested foliage rather than coherent object or UI travel.
        // Compare symmetric low-pass neighborhood averages across u_h0..u_h3:
        // coherent moving objects and changing HUD strokes shift the local mean
        // strongly (staying on single-frame c_motion), whereas jittered swaying
        // foliage keeps a steady local mean and resolves cleanly with 3x3
        // variance-clamped 4-phase accumulation. Fade cleanly to 0 before the
        // g_cam >= 0.995 turn branch so turn transitions stay continuous.
        float w_cam_allow = 1.0 - smoothstep(0.65, 0.92, g_cam);
        float w_t = 0.0;
        vec3 c_clamped = vec3(0.0);
        if (w_cam_allow > 0.001) {
            highp vec2 cf = vec2(c0);
            highp float ps = pc.params.w;
            vec3 b0 = box_lowpass(u_h0, cf + ps * pc.j0, inv_in);
            vec3 b1 = box_lowpass(u_h1, cf + ps * pc.j1, inv_in);
            vec3 b2 = box_lowpass(u_h2, cf + ps * pc.j2, inv_in);
            vec3 b3 = box_lowpass(u_h3, cf + ps * pc.j3, inv_in);
            vec3 b_avg = 0.25 * (b0 + b1 + b2 + b3);
            float d_low = max3(abs(b0 - b_avg));

            w_t = w_cam_allow * (1.0 - smoothstep(0.06, 0.17, d_low));
            if (w_t > 0.001) {
                // YCoCg 3x3 variance box + Salvi ray-to-AABB clip + Karis luma weighting
                // over pure bilinear 4-phase RGSS samples (no phase peaking or unsharp overshoot).
                vec3 n_sum = vec3(0.0), n_sq = vec3(0.0);
                vec3 n_min = vec3(10.0), n_max = vec3(-10.0);
                for (int dy = -1; dy <= 1; dy++) {
                    for (int dx = -1; dx <= 1; dx++) {
                        vec3 vc = rgb_to_ycocg(texelFetch(u_h0, clamp(c0 + ivec2(dx, dy), ivec2(0), in_max), 0).rgb);
                        n_sum += vc;
                        n_sq  += vc * vc;
                        n_min = min(n_min, vc);
                        n_max = max(n_max, vc);
                    }
                }
                vec3 n_mean = n_sum * (1.0 / 9.0);
                vec3 n_std = sqrt(max(n_sq * (1.0 / 9.0) - n_mean * n_mean, vec3(0.0)));
                vec3 lo = max(n_min, n_mean - 2.0 * n_std);
                vec3 hi = min(n_max, n_mean + 2.0 * n_std);

                vec3 s0 = SAMPLE_HISTORY(u_h0, (p + ps * pc.j0 + 0.5) * inv_in).rgb;
                vec3 s1 = clamp(ycocg_to_rgb(clip_aabb_ray(rgb_to_ycocg(SAMPLE_HISTORY(u_h1, (p + ps * pc.j1 + 0.5) * inv_in).rgb), lo, hi)), 0.0, 1.0);
                vec3 s2 = clamp(ycocg_to_rgb(clip_aabb_ray(rgb_to_ycocg(SAMPLE_HISTORY(u_h2, (p + ps * pc.j2 + 0.5) * inv_in).rgb), lo, hi)), 0.0, 1.0);
                vec3 s3 = clamp(ycocg_to_rgb(clip_aabb_ray(rgb_to_ycocg(SAMPLE_HISTORY(u_h3, (p + ps * pc.j3 + 0.5) * inv_in).rgb), lo, hi)), 0.0, 1.0);

                float k0 = 1.0 / (1.0 + luma_rgb(s0));
                float k1 = 1.0 / (1.0 + luma_rgb(s1));
                float k2 = 1.0 / (1.0 + luma_rgb(s2));
                float k3 = 1.0 / (1.0 + luma_rgb(s3));
                c_clamped = (s0 * k0 + s1 * k1 + s2 * k2 + s3 * k3) / max(k0 + k1 + k2 + k3, 1e-4);
            }
        }

        if (w_t >= 0.999) {
            c_motion = c_clamped;
        } else {
#ifdef JSR_TEMPORAL_DETAIL
            // Motion always uses the full current phase.
            highp vec2 pm = p + pc.params.w * pc.j0;
#else
            highp vec2 pm = p + phase_scale * pc.j0;
#endif
            highp ivec2 op_m = clamp(ivec2(round((pm + 0.5) * (pc.out_size * inv_in) - 0.5)), ivec2(0), out_max);
            vec3 bm = sample_spatial_grid(op_m, pm, inv_in, gside);
            c_motion = mix(bm, c_clamped, w_t);
        }
    }

    vec3 final_c = w_static * c_static + w_rest * c_jsr + w_motion * c_motion;

    if (mode == 3) {
        vec3 tint = w_static * vec3(0.15, 0.45, 1.0) + w_rest * vec3(0.15, 1.0, 0.35) + w_motion * vec3(1.0, 0.2, 0.15);
        final_c = mix(final_c, tint, 0.45);
    }

    outColor = vec4(clamp(final_c, 0.0, 1.0), 1.0);
#endif
}
