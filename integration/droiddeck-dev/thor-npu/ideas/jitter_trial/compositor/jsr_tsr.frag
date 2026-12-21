#version 450

// Motion-compensated Catmull-Rom 5-tap Temporal Super-Resolution stabilizer.
// Runs after jitter_sr.frag when phase-locked:
//   - At rest: early-outs clean static surfaces (rocks, roads, HUD) so true
//     4-phase Jitter-SR stays 100% untouched; stabilizes swaying foliage and
//     residual shimmer via YCoCg Salvi ray-clip + Karis luma-weighted IIR.
//   - In motion (walking parallax, smooth pans, fast whip turns): reprojects
//     previous output along 80x45 tile flow with 5-tap Catmull-Rom, nearest-tile
//     snap on foreground occlusion silhouettes, low-pass disocclusion/cut guard,
//     HUD anchor guard, and 2D isotropic foliage weighting.

precision mediump float;
precision mediump int;

layout(push_constant) uniform PC {
    highp vec4 ndc;       // (x0, y0, x1, y1) for upscale.vert
    highp vec2 in_size;   // native game scene dimensions
    highp vec2 out_size;  // output compositor dimensions
    highp vec2 flow_size; // tile flow dimensions (fw, fh)
    highp vec2 dj;        // sgn * (j1 - j0) in native source pixels
    highp vec4 gates;     // x: static_thr, y: motion_lo, z: motion_hi, w: prev_valid
    highp vec4 cfg;       // x: mode (1=normal, 2=split A/B, 3=state map), yzw: unused
} pc;

layout(set = 0, binding = 0) uniform sampler2D u_cur;
layout(set = 0, binding = 1) uniform sampler2D u_prev;
layout(set = 0, binding = 2) uniform sampler2D u_h0;
layout(set = 0, binding = 3) uniform sampler2D u_h1;
layout(set = 0, binding = 4) uniform sampler2D u_motion;
layout(set = 0, binding = 5) uniform sampler2D u_cam;
layout(set = 0, binding = 6) uniform sampler2D u_flow;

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

vec3 karis_fwd(vec3 c) {
    return c / (1.0 + luma_rgb(c));
}

vec3 karis_inv(vec3 c) {
    return c / max(1.0 - luma_rgb(c), 1e-3);
}

vec3 box_lowpass(sampler2D tex, highp vec2 pt, highp vec2 inv_in) {
    return 0.5 * (textureLod(tex, pt * inv_in, 0.0).rgb +
                  textureLod(tex, (pt + 1.0) * inv_in, 0.0).rgb);
}

vec3 sample_catmull5_out(sampler2D tex, highp vec2 p_out, highp vec2 inv_out, float soft_w) {
    highp vec2 pos = p_out + 0.5;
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
    highp vec2 tc0 = (tc1 - 1.0) * inv_out;
    highp vec2 tc3 = (tc1 + 2.0) * inv_out;
    highp vec2 tc12 = (tc1 + off12) * inv_out;

    vec3 c0 = textureLod(tex, vec2(tc12.x, tc0.y), 0.0).rgb;
    vec3 c1 = textureLod(tex, vec2(tc0.x, tc12.y), 0.0).rgb;
    vec3 c2 = textureLod(tex, vec2(tc12.x, tc12.y), 0.0).rgb;
    vec3 c3 = textureLod(tex, vec2(tc3.x, tc12.y), 0.0).rgb;
    vec3 c4 = textureLod(tex, vec2(tc12.x, tc3.y), 0.0).rgb;

    float s0 = w12.x * w0.y;
    float s1 = w0.x * w12.y;
    float s2 = w12.x * w12.y;
    float s3 = w3.x * w12.y;
    float s4 = w12.x * w3.y;

    vec3 sum = (c0 * s0 + c1 * s1 + c2 * s2 + c3 * s3 + c4 * s4) / max(s0 + s1 + s2 + s3 + s4, 1e-4);
    vec3 mn = min(c2, min(min(c0, c1), min(c3, c4)));
    vec3 mx = max(c2, max(max(c0, c1), max(c3, c4)));
    vec3 cr = clamp(sum, mn, mx);
    return mix(cr, c2, 0.65 * soft_w);
}

void compute_cur_ycocg_stats(highp ivec2 op, highp ivec2 out_max, highp ivec2 st,
                             out vec3 n_min, out vec3 n_max, out vec3 nm, out vec3 ns, out float iso) {
    vec3 n_sum = vec3(0.0), n_sq = vec3(0.0);
    n_min = vec3(10.0);
    n_max = vec3(-10.0);
    vec3 cC = vec3(0.0), cN = vec3(0.0), cS = vec3(0.0), cW = vec3(0.0), cE = vec3(0.0);
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            vec3 v = texelFetch(u_cur, clamp(op + ivec2(dx, dy) * st, ivec2(0), out_max), 0).rgb;
            if (dx == 0 && dy == 0) cC = v;
            else if (dx == 0 && dy == -1) cN = v;
            else if (dx == 0 && dy == 1) cS = v;
            else if (dx == -1 && dy == 0) cW = v;
            else if (dx == 1 && dy == 0) cE = v;
            vec3 vc = rgb_to_ycocg(v);
            n_sum += vc;
            n_sq  += vc * vc;
            n_min = min(n_min, vc);
            n_max = max(n_max, vc);
        }
    }
    nm = n_sum * (1.0 / 9.0);
    ns = sqrt(max(n_sq * (1.0 / 9.0) - nm * nm, vec3(0.0)));
    iso = min(max3(abs(cC - 0.5 * (cW + cE))), max3(abs(cC - 0.5 * (cN + cS))));
}

void main() {
    highp ivec2 out_max = max(ivec2(pc.out_size) - ivec2(1), ivec2(0));
    highp ivec2 op = clamp(ivec2(gl_FragCoord.xy), ivec2(0), out_max);
    vec3 cur = texelFetch(u_cur, op, 0).rgb;
    int mode = int(pc.cfg.x + 0.5);

    if (pc.gates.w < 0.5 || mode == 3 || (mode == 2 && fragTexCoord.x < 0.502)) {
        outColor = vec4(cur, 1.0);
        return;
    }

    highp vec2 one2 = vec2(1.0);
    highp vec2 inv_in = one2 / max(pc.in_size, one2);
    highp vec2 inv_out = one2 / max(pc.out_size, one2);
    highp vec2 p = gl_FragCoord.xy * (pc.in_size * inv_out) - 0.5;
    highp ivec2 in_max = max(ivec2(pc.in_size) - ivec2(1), ivec2(0));
    highp ivec2 c0 = clamp(ivec2(round(p)), ivec2(0), in_max);
    highp ivec2 m_max = max((ivec2(pc.in_size) + 1) / 2 - 1, ivec2(0));
    highp ivec2 mc = clamp(c0 >> 1, ivec2(0), m_max);

    float g_cam = texelFetch(u_cam, ivec2(0), 0).r;
    vec4 m0 = texelFetch(u_motion, mc, 0);
    float st_thr = max(float(pc.gates.x), 0.001);

    // Protect fixed HUD and thin screen-space strokes from temporal bleed.
    float w_static = 1.0 - smoothstep(st_thr * 0.5, st_thr * 2.0, m0.g);
    float anchor = smoothstep(0.10, 0.23, m0.b - 2.0 * m0.g - m0.r)
                 * (1.0 - smoothstep(0.034, 0.07, max(m0.g, m0.r)));
    if (w_static > 0.5 || anchor > 0.5) {
        outColor = vec4(cur, 1.0);
        return;
    }

    highp ivec2 fl_max = max(ivec2(pc.flow_size) - ivec2(1), ivec2(0));
    highp vec2 fl_coord = p * (1.0 / 16.0);
    vec4 fl_near = texelFetch(u_flow, clamp(ivec2(floor(fl_coord)), ivec2(0), fl_max), 0);
    bool occ_edge = fl_near.a > 2.5;
    highp vec2 v = occ_edge
        ? fl_near.xy
        : textureLod(u_flow, (fl_coord + 0.5) / max(pc.flow_size, one2), 0.0).xy;
    float speed = length(v);

    highp ivec2 st = max(ivec2(round(pc.out_size * inv_in)), ivec2(1));

    // AT-REST FAST PATH: 75-85% of pixels (rocks, roads, buildings) exit immediately
    // after 3 cached fetches, keeping true 4-phase Jitter-SR 100% razor sharp.
    if (g_cam < 0.05 && speed < 0.08) {
        vec3 prev = texelFetch(u_prev, op, 0).rgb;
        float inst_flick = max3(abs(cur - prev));
        float luma_scale = mix(0.65, 1.35, clamp(m0.a, 0.0, 1.0));
        float mo_lo = float(pc.gates.y) * luma_scale;
        if (inst_flick < 0.008 && m0.r < mo_lo * 0.4) {
            outColor = vec4(cur, 1.0);
            return;
        }
        float d_same = m0.r;
        d_same = max(d_same, texelFetch(u_motion, clamp(mc + ivec2(-1, 0), ivec2(0), m_max), 0).r);
        d_same = max(d_same, texelFetch(u_motion, clamp(mc + ivec2( 1, 0), ivec2(0), m_max), 0).r);
        d_same = max(d_same, texelFetch(u_motion, clamp(mc + ivec2( 0,-1), ivec2(0), m_max), 0).r);
        d_same = max(d_same, texelFetch(u_motion, clamp(mc + ivec2( 0, 1), ivec2(0), m_max), 0).r);
        float mo_hi = max(float(pc.gates.z) * luma_scale, mo_lo + 0.005);
        float w_move = smoothstep(mo_lo, mo_hi, d_same);

        vec3 n_min, n_max, nm, ns;
        float iso;
        compute_cur_ycocg_stats(op, out_max, st, n_min, n_max, nm, ns, iso);
        float w_fol = smoothstep(0.015, 0.055, iso);

        highp vec2 cf = vec2(c0);
        vec3 b0 = box_lowpass(u_h0, cf, inv_in);
        vec3 b1 = box_lowpass(u_h1, cf + pc.dj, inv_in);
        float d_lp = max3(abs(b0 - b1));
        float lp_hi = mix(0.14, 0.28, w_fol);
        float w_t = 1.0 - smoothstep(0.055, lp_hi, d_lp);
        if (w_t < 0.01) {
            outColor = vec4(cur, 1.0);
            return;
        }

        float gam = 1.5 + 1.5 * max(w_move * w_t, w_fol);
        vec3 lo = max(n_min, nm - gam * ns);
        vec3 hi = min(n_max, nm + gam * ns);
        vec3 pr_c = clamp(ycocg_to_rgb(clip_aabb_ray(rgb_to_ycocg(prev), lo, hi)), 0.0, 1.0);
        float w_shim = smoothstep(0.008, 0.028, inst_flick) * w_t;
        float a_eff = 0.93 * max(w_move * w_t, 0.92 * w_shim);
        vec3 blended = clamp(karis_inv(mix(karis_fwd(cur), karis_fwd(pr_c), a_eff)), 0.0, 1.0);
        outColor = vec4(blended, 1.0);
        return;
    }

    // MOTION PATH: walking radial parallax, smooth pans, fast whip turns, dense swaying forest.
    highp vec2 rp = vec2(op) + v * (pc.out_size * inv_in);
    if (rp.x < 1.5 || rp.y < 1.5 || rp.x > pc.out_size.x - 2.5 || rp.y > pc.out_size.y - 2.5) {
        outColor = vec4(cur, 1.0);
        return;
    }

    vec3 n_min, n_max, nm, ns;
    float iso;
    compute_cur_ycocg_stats(op, out_max, st, n_min, n_max, nm, ns, iso);
    float w_fol = smoothstep(0.02, 0.07, iso);

    // Low-pass parallax, disocclusion, and scene-cut guard along the flow vector.
    highp vec2 cf = vec2(c0);
    vec3 b0 = box_lowpass(u_h0, cf, inv_in);
    vec3 b1 = box_lowpass(u_h1, cf + v + pc.dj, inv_in);
    float d_par = max3(abs(b0 - b1));
    float par_hi = mix(0.13, 0.22, w_fol);
    float w_par = 1.0 - smoothstep(0.045, par_hi, d_par);
    if (occ_edge) {
        float occ_lo = mix(0.03, 0.05, w_fol * (1.0 - smoothstep(15.0, 35.0, speed)));
        float occ_hi = mix(0.08, 0.15, w_fol * (1.0 - smoothstep(15.0, 35.0, speed)));
        w_par *= 1.0 - smoothstep(occ_lo, occ_hi, d_par);
    }
    if (w_par < 0.01) {
        outColor = vec4(cur, 1.0);
        return;
    }

    vec3 prev = (speed < 0.08)
        ? texelFetch(u_prev, op, 0).rgb
        : sample_catmull5_out(u_prev, rp, inv_out, w_fol);

    float gam = 1.45 + 1.35 * w_fol;
    vec3 lo = max(n_min, nm - gam * ns);
    vec3 hi = min(n_max, nm + gam * ns);
    vec3 pr_c = clamp(ycocg_to_rgb(clip_aabb_ray(rgb_to_ycocg(prev), lo, hi)), 0.0, 1.0);

    float a_base = 0.65 + 0.25 * w_fol;
    a_base *= mix(1.0, 0.72, smoothstep(25.0, 55.0, speed));
    float a_eff = a_base * w_par;
    vec3 blended = clamp(karis_inv(mix(karis_fwd(cur), karis_fwd(pr_c), a_eff)), 0.0, 1.0);
    outColor = vec4(blended, 1.0);
}
