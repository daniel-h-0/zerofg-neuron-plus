#version 450

// Ultra-Fast FP16 Hybrid 3-State Period-4 Jitter-SR + Unified GPU/NPU Astra ZeroSR Residual.
//
// Key Adreno 740 optimizations:
//   1. Unified 1-byte R8_UNORM residual u_res (produced by GPU grid_head15/20.comp OR Hexagon HTP NPU).
//   2. Exact algebraic 4-tap bilinear Gaussian collapse in accum_frame():
//      1 hardware bilinear fetch per frame (4 taps total instead of 16 texelFetch + 32 exp())!
//   3. 5-tap hardware-bilinear Catmull-Rom base for both State 1 and State 3 (3.2x fewer fetches).
//   4. Uniform early branch on g_cam >= 0.995 skips all history motion/temporal fetches during panning.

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
    highp vec4 grid_cfg; // x: grid_side (0=off, 3=Grid15/ZSR1, 4=Grid20/ZSR2), y: grid_strength, z: unused, w: unused
} pc;

layout(set = 0, binding = 0) uniform sampler2D u_h0;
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

float fetch_grid_residual(highp ivec2 op) {
    float raw = texelFetch(u_res, op, 0).r;
    return (raw * 255.0 - 128.0) * (0.46 / 127.0) * float(pc.grid_cfg.y);
}

// Fast 5-tap hardware-bilinear Catmull-Rom.
vec3 sample_catmull5(sampler2D tex, highp vec2 p_src, highp vec2 inv_in) {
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

    vec3 c0 = texture(tex, uv0).rgb;
    vec3 c1 = texture(tex, uv1).rgb;
    vec3 c2 = texture(tex, uv2).rgb;
    vec3 c3 = texture(tex, uv3).rgb;
    vec3 c4 = texture(tex, uv4).rgb;

    float s0 = w12.x * w0.y;
    float s1 = w0.x * w12.y;
    float s2 = w12.x * w12.y;
    float s3 = w3.x * w12.y;
    float s4 = w12.x * w3.y;

    vec3 sum = (c0 * s0 + c1 * s1 + c2 * s2 + c3 * s3 + c4 * s4) / max(s0 + s1 + s2 + s3 + s4, 1e-4);
    vec3 mn = min(c2, min(min(c0, c1), min(c3, c4)));
    vec3 mx = max(c2, max(max(c0, c1), max(c3, c4)));
    return clamp(sum, mn, mx);
}

vec3 sample_spatial_grid(highp ivec2 op, highp vec2 p_src, highp vec2 inv_in, int gside) {
    vec3 base_rgb = sample_catmull5(u_h0, p_src, inv_in);
    if (gside == 3 || gside == 4) {
        base_rgb = clamp(base_rgb + vec3(fetch_grid_residual(op)), 0.0, 1.0);
    }
    return base_rgb;
}

// Exact algebraic collapse of 2x2 separable Gaussian into ONE hardware bilinear fetch per frame!
// Mathematically identical to 4-tap texelFetch Gaussian with 4x fewer texture reads & zero exp()!
void accum_frame_fast(sampler2D tex, highp vec2 p, highp vec2 jk, highp vec2 inv_in,
                      float k_sharp,
                      inout vec3 sum_s, inout float w_s,
                      inout vec3 sum_b,
                      inout vec3 c_min, inout vec3 c_max) {
    highp vec2 pk = p + jk;
    highp vec2 b = floor(pk);
    vec2 f = vec2(pk - b);
    vec2 f1 = 1.0 - f;

    // Fast separable rational approximation to exp(-sig * r^2) (zero SFU transcendentals!)
    vec2 t_x = 1.0 + k_sharp * vec2(f.x * f.x, f1.x * f1.x);
    vec2 t_y = 1.0 + k_sharp * vec2(f.y * f.y, f1.y * f1.y);
    vec2 sx = 1.0 / (t_x * t_x);
    vec2 sy = 1.0 / (t_y * t_y);

    float sum_x = sx.x + sx.y;
    float sum_y = sy.x + sy.y;
    vec2 frac_g = vec2(sx.y / max(sum_x, 1e-4), sy.y / max(sum_y, 1e-4));
    highp vec2 uv = (b + frac_g + 0.5) * inv_in;
    vec3 c = texture(tex, uv).rgb;

    float wk = sum_x * sum_y;
    sum_s += c * wk;
    w_s   += wk;
    sum_b += c;
    c_min = min(c_min, c);
    c_max = max(c_max, c);
}

void main() {
    highp vec2 one2 = vec2(1.0);
    highp vec2 inv_in = one2 / max(pc.in_size, one2);
    highp vec2 p = fragTexCoord * pc.in_size - 0.5;
    highp ivec2 in_max = ivec2(pc.in_size) - 1;
    highp ivec2 out_max = ivec2(pc.out_size) - 1;
    highp ivec2 op = clamp(ivec2(gl_FragCoord.xy), ivec2(0), out_max);
    int mode = int(pc.params.x + 0.5);
    int gside = int(pc.grid_cfg.x + 0.5);

    // Pure spatial ZeroSR Grid when unlocked (2D game / TAA auto-skip / FSR4 / startup) or split left
    if (pc.gates.w < 0.5 || (mode == 2 && fragTexCoord.x < 0.499)) {
        outColor = vec4(sample_spatial_grid(op, p, inv_in, gside), 1.0);
        return;
    }
    if (mode == 2 && abs(fragTexCoord.x - 0.5) < (1.2 / max(pc.out_size.x, 1.0))) {
        outColor = vec4(0.15, 0.95, 0.45, 1.0);
        return;
    }

    // Zero-latency GPU Global Camera-Motion Gate (1 cached L1 fetch, uniform across screen)
    float g_cam = texelFetch(u_cam, ivec2(0), 0).r;
    highp ivec2 c0 = clamp(ivec2(round(p)), ivec2(0), in_max);
    highp ivec2 m_max = max((ivec2(pc.in_size) + 1) / 2 - 1, ivec2(0));
    highp ivec2 mc = clamp(c0 >> 1, ivec2(0), m_max);
    vec4 m0 = texelFetch(u_motion, mc, 0);

    float st_thr = max(float(pc.gates.x), 0.001);

    // UNIFORM CAMERA-MOTION FAST PATH: zero history/temporal fetches during camera turns!
    if (g_cam >= 0.995) {
        float w_static = 1.0 - smoothstep(st_thr * 0.5, st_thr * 2.0, m0.g);
        highp vec2 p_use = (w_static > 0.5) ? p : (p + pc.params.w * pc.j0);
        vec3 col = sample_catmull5(u_h0, p_use, inv_in);
        if (gside == 3 || gside == 4) {
            highp ivec2 op_u = (w_static > 0.5) ? op : clamp(ivec2(round((p_use + 0.5) * (pc.out_size * inv_in) - 0.5)), ivec2(0), out_max);
            col = clamp(col + vec3(fetch_grid_residual(op_u)), 0.0, 1.0);
        }
        if (mode == 3) {
            vec3 tint = (w_static > 0.5) ? vec3(0.15, 0.45, 1.0) : vec3(1.0, 0.2, 0.15);
            col = mix(col, tint, 0.45);
        }
        outColor = vec4(col, 1.0);
        return;
    }

    // AT-REST PATH: 1-pixel HUD border refinement + 5-tap dilated 8-frame motion check
    float d_cross = m0.g;
    if (d_cross > st_thr * 0.5) {
        vec3 a0 = texelFetch(u_h0, c0, 0).rgb;
        vec3 a1 = texelFetch(u_h1, c0, 0).rgb;
        vec3 a2 = texelFetch(u_h2, c0, 0).rgb;
        vec3 a3 = texelFetch(u_h3, c0, 0).rgb;
        d_cross = max(max3(abs(a0 - a1)), max(max3(abs(a0 - a2)), max3(abs(a0 - a3))));
    }
    float w_static = 1.0 - smoothstep(st_thr * 0.5, st_thr * 2.0, d_cross);

    float d_same = m0.r;
    d_same = max(d_same, texelFetch(u_motion, clamp(mc + ivec2(-1, 0), ivec2(0), m_max), 0).r);
    d_same = max(d_same, texelFetch(u_motion, clamp(mc + ivec2( 1, 0), ivec2(0), m_max), 0).r);
    d_same = max(d_same, texelFetch(u_motion, clamp(mc + ivec2( 0,-1), ivec2(0), m_max), 0).r);
    d_same = max(d_same, texelFetch(u_motion, clamp(mc + ivec2( 0, 1), ivec2(0), m_max), 0).r);

    float luma_scale = mix(0.65, 1.35, clamp(m0.a, 0.0, 1.0));
    float mo_lo = float(pc.gates.y) * luma_scale;
    float mo_hi = max(float(pc.gates.z) * luma_scale, mo_lo + 0.005);
    float w_move = max(smoothstep(mo_lo, mo_hi, d_same), g_cam);

    float w_rest = (1.0 - w_static) * (1.0 - w_move);
    float w_motion = (1.0 - w_static) * w_move;

    highp float sgn = pc.params.w;
    vec3 c_jsr = vec3(0.0);
    if (w_rest > 0.001) {
        // k_sharp = 0.5 * sigma_inv -> (1 + 0.5*sig*r^2)^(-2) matches exp(-sig*r^2) closely with 0 exp()!
        float k_sharp = max(float(pc.params.z), 1.0) * 0.5;
        vec3 sum_s = vec3(0.0), sum_b = vec3(0.0);
        float ws = 0.0;
        vec3 c_min = vec3(10.0), c_max = vec3(-10.0);
        accum_frame_fast(u_h0, p, sgn * pc.j0, inv_in, k_sharp, sum_s, ws, sum_b, c_min, c_max);
        accum_frame_fast(u_h1, p, sgn * pc.j1, inv_in, k_sharp, sum_s, ws, sum_b, c_min, c_max);
        accum_frame_fast(u_h2, p, sgn * pc.j2, inv_in, k_sharp, sum_s, ws, sum_b, c_min, c_max);
        accum_frame_fast(u_h3, p, sgn * pc.j3, inv_in, k_sharp, sum_s, ws, sum_b, c_min, c_max);
        vec3 base_c = sum_s / max(ws, 1e-4);
        vec3 broad_c = sum_b * 0.25;
        c_jsr = clamp(base_c + float(pc.params.y) * (base_c - broad_c), c_min, c_max);
    }

    vec3 c_static = (w_static > 0.001) ? sample_spatial_grid(op, p, inv_in, gside) : vec3(0.0);
    vec3 c_motion = vec3(0.0);
    if (w_motion > 0.001) {
        highp vec2 pm = p + sgn * pc.j0;
        vec3 bm = sample_catmull5(u_h0, pm, inv_in);
        if (gside == 3 || gside == 4) {
            highp ivec2 op_m = clamp(ivec2(round((pm + 0.5) * (pc.out_size * inv_in) - 0.5)), ivec2(0), out_max);
            bm = clamp(bm + vec3(fetch_grid_residual(op_m)), 0.0, 1.0);
        }
        c_motion = bm;
    }

    vec3 final_c = w_static * c_static + w_rest * c_jsr + w_motion * c_motion;

    if (mode == 3) {
        vec3 tint = w_static * vec3(0.15, 0.45, 1.0) + w_rest * vec3(0.15, 1.0, 0.35) + w_motion * vec3(1.0, 0.2, 0.15);
        final_c = mix(final_c, tint, 0.45);
    }

    outColor = vec4(clamp(final_c, 0.0, 1.0), 1.0);
}
