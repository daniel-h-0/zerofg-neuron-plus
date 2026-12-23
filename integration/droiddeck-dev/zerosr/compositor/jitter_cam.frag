#version 450

// 1x1 GPU Global Camera-Motion Gate (zero frames of latency, 1 fragment thread!).
// Samples 16x10 = 160 stratified interior cells of u_motion (640x360 RGBA8) and computes:
//   - frac_tex: fraction of textured/edge cells with 4-pair same-phase motion (catches 90%-black caves!)
//   - frac_raw: fraction of all 160 cells with motion (catches smooth fog/gradient walls!)
// Outputs vec4(g_cam, frac_tex, frac_raw, 1.0).

layout(push_constant) uniform PC {
    vec4 ndc;
    vec4 cfg; // x: mot_w, y: mot_h, z: cam_lo (default 0.22; >=1.5 disables gate), w: cam_hi (default 0.38)
} pc;

layout(set = 0, binding = 0) uniform sampler2D u_motion;

layout(location = 0) in vec2 fragTexCoord;
layout(location = 0) out vec4 outColor;

void main() {
    if (pc.cfg.z >= 1.5) {
        outColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    ivec2 mmax = max(ivec2(pc.cfg.xy) - 1, ivec2(0));
    float mw = max(pc.cfg.x, 1.0);
    float mh = max(pc.cfg.y, 1.0);

    float tex_cnt = 0.0;
    float mov_cnt = 0.0;
    float raw_mov = 0.0;

    for (int iy = 0; iy < 10; iy++) {
        float fy = mix(0.08, 0.92, float(iy) / 9.0);
        int py = clamp(int(fy * mh), 0, mmax.y);
        for (int ix = 0; ix < 16; ix++) {
            float fx = mix(0.08, 0.92, float(ix) / 15.0);
            int px = clamp(int(fx * mw), 0, mmax.x);
            vec4 m = texelFetch(u_motion, ivec2(px, py), 0);
            float is_tex = step(0.015, max(m.b, m.g));
            float thr = mix(0.012, 0.028, clamp(m.a, 0.0, 1.0));
            float is_mov = step(thr, m.r);
            tex_cnt += is_tex;
            mov_cnt += is_tex * is_mov;
            raw_mov += is_mov;
        }
    }

    float frac_tex = mov_cnt / max(tex_cnt, 10.0);
    float frac_raw = raw_mov / 160.0;
    float g_cam = smoothstep(pc.cfg.z, max(pc.cfg.w, pc.cfg.z + 0.02), max(frac_tex, frac_raw));
    outColor = vec4(clamp(g_cam, 0.0, 1.0), clamp(frac_tex, 0.0, 1.0), clamp(frac_raw, 0.0, 1.0), 1.0);
}
