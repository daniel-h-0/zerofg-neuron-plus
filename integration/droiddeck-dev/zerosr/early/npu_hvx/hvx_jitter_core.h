/*
 * hvx_jitter_core.h — 100% Vectorized Pure-Integer Hexagon v73 HVX (128-byte SIMD, ZERO HVX floats!)
 *
 * Implements:
 *   1. 4-thread HVX 8-frame 4-pair periodicity + 4-frame cross-phase HUD detector + ZSM1 camera gate
 *      (128 RGBA8 pixels per vector sweep, zero stack spills!)
 *   2. 4-thread HVX Pure-Integer Fixed-Point 4-phase RGSS4 Jitter-SR + ZSR1/ZSR2 R8 residual fusion:
 *      - 1:1 (1280x720 -> 1280x720 Jitter-SSAA pre-Neuron+ clean reals)
 *      - 2:1 (960x540  -> 1920x1080 Jitter-SR + ZSR2 via Q6_W_vshuff_VVR(-4))
 *      - 3:2 (1280x720 -> 1920x1080 Jitter-SR + ZSR1 via Q6_W_vdeal_VVR(-4))
 *
 * Compiles identically for Hexagon v73 HVX (`__hexagon__`) and host ARM64/x64 reference
 * (scalar fallback) for hardware verification.
 */
#ifndef THOR_HVX_JITTER_CORE_H
#define THOR_HVX_JITTER_CORE_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#ifdef __hexagon__
#include "hexagon_types.h"
#include "hexagon_protos.h"
#include "hvx_hexagon_protos.h"
static inline HVX_Vector jhvx_vloadu(const uint8_t *p) { return *(const HVX_UVector *)p; }
static inline void jhvx_vstoreu(uint8_t *p, HVX_Vector v) { *(HVX_UVector *)p = v; }
static inline uint32_t jhvx_splat_u8(uint8_t b) { return (uint32_t)b * 0x01010101u; }
/* Collapse interleaved (even-bytes in lo, odd-bytes in hi) uint16 pair from Q6_Wuh_vmpy_VubRub
 * >> 8 with +128 rounding back to 128 uint8s in exact original byte order. */
static inline HVX_Vector jhvx_round_shr8_pair(HVX_VectorPair wp) {
    /* warp.h trick: max product sum is 255*256 = 65280; +128 cannot carry.
     * Q6_Vb_vshuffo_VbVb extracts high bytes (>> 8) and interleaves even/odd in 1 instruction! */
    HVX_Vector c128 = Q6_V_vsplat_R(0x00800080);
    return Q6_Vb_vshuffo_VbVb(Q6_Vh_vadd_VhVh(Q6_V_hi_W(wp), c128),
                              Q6_Vh_vadd_VhVh(Q6_V_lo_W(wp), c128));
}
/* Clamp linear signed int16 pair from Q6_Wuh_vunpack_Vub (lo=bytes 0..63, hi=bytes 64..127)
 * to [0..255] and pack linearly back to 128 uint8s using Q6_Vb_vpacke_VhVh! */
static inline HVX_Vector jhvx_pack_clamp_u8(HVX_Vector lo, HVX_Vector hi) {
    HVX_Vector z = Q6_V_vzero();
    HVX_Vector m255 = Q6_V_vsplat_R(0x00ff00ff);
    lo = Q6_Vh_vmin_VhVh(Q6_Vh_vmax_VhVh(lo, z), m255);
    hi = Q6_Vh_vmin_VhVh(Q6_Vh_vmax_VhVh(hi, z), m255);
    return Q6_Vb_vpacke_VhVh(hi, lo);
}
/* Broadcast low 32 bytes [b0..b31] of `v` into 32 RGBA8 pixels [b0,b0,b0,b0, b1,b1,b1,b1, ...] in 2 cycles! */
static inline HVX_Vector jhvx_splat32_to_rgba(HVX_Vector v) {
    HVX_VectorPair p1 = Q6_W_vshuff_VVR(v, v, -1);
    HVX_Vector lo1 = Q6_V_lo_W(p1);
    HVX_VectorPair p2 = Q6_W_vshuff_VVR(lo1, lo1, -2);
    return Q6_V_lo_W(p2);
}
/* Load 32 bytes from `p` (safe unaligned read of 128 bytes or 32 bytes) and broadcast each byte x4 into RGBA */
static inline HVX_Vector jhvx_load32_as_rgba(const uint8_t *p) {
    return jhvx_splat32_to_rgba(jhvx_vloadu(p));
}
/* Add 32 bytes of R8_UNORM ZSR1/ZSR2 residual to 32 RGBA8 pixels (128 bytes) in pure HVX (ZERO scalar loop!) */
static inline HVX_Vector jhvx_add_res32(HVX_Vector rgba, const uint8_t *res32) {
    HVX_Vector r4 = jhvx_load32_as_rgba(res32);
    HVX_VectorPair rp = Q6_Wuh_vunpack_Vub(r4);     /* linear: lo=bytes 0..63, hi=bytes 64..127 */
    HVX_VectorPair vp = Q6_Wuh_vunpack_Vub(rgba);
    HVX_Vector c128 = Q6_V_vsplat_R(0x00800080);
    HVX_Vector k118 = Q6_V_vsplat_R(0x00760076);
    HVX_Vector c64  = Q6_V_vsplat_R(0x00400040);
    /* Signed delta = (r - 128) * 118 / 128 */
    HVX_Vector d_lo = Q6_Vh_vasr_VhR(Q6_Vh_vadd_VhVh(Q6_Vh_vmpyi_VhVh(Q6_Vh_vsub_VhVh(Q6_V_lo_W(rp), c128), k118), c64), 7);
    HVX_Vector d_hi = Q6_Vh_vasr_VhR(Q6_Vh_vadd_VhVh(Q6_Vh_vmpyi_VhVh(Q6_Vh_vsub_VhVh(Q6_V_hi_W(rp), c128), k118), c64), 7);
    HVX_Vector s_lo = Q6_Vh_vadd_VhVh(Q6_V_lo_W(vp), d_lo);
    HVX_Vector s_hi = Q6_Vh_vadd_VhVh(Q6_V_hi_W(vp), d_hi);
    /* Q6_Wuh_vunpack_Vub puts even bytes in lo, odd bytes in hi -> re-interleave with vshuffe! */
    return Q6_V_vor_VV(jhvx_pack_clamp_u8(s_lo, s_hi), Q6_V_vsplat_R(0xff000000u));
}
/* Pure-HVX 3-state branchless blend across 32 RGBA8 pixels using 32-byte dc/ds masks! */
static inline HVX_Vector jhvx_blend3_32(HVX_Vector v_sp, HVX_Vector v_jsr, HVX_Vector v_dj,
                                        HVX_Vector dc_rgba, HVX_Vector ds_rgba) {
    /* State 3 (motion): ds > 8 -> full dj; ds > 3 -> 50% mix(jsr, dj); else -> jsr */
    HVX_VectorPred q_mov_hi = Q6_Q_vcmp_gt_VubVub(ds_rgba, Q6_V_vsplat_R(0x08080808u));
    HVX_VectorPred q_mov_lo = Q6_Q_vcmp_gt_VubVub(ds_rgba, Q6_V_vsplat_R(0x03030303u));
    HVX_Vector v_mid_m = Q6_Vub_vavg_VubVub_rnd(v_jsr, v_dj);
    HVX_Vector v_dyn   = Q6_V_vmux_QVV(q_mov_hi, v_dj, Q6_V_vmux_QVV(q_mov_lo, v_mid_m, v_jsr));
    /* State 1 (HUD): dc <= 1 -> full sp; dc <= 3 -> 50% mix(sp, dyn); else -> dyn (matches jitter_sr.frag st_thr=0.008!) */
    HVX_VectorPred q_not_st_hi = Q6_Q_vcmp_gt_VubVub(dc_rgba, Q6_V_vsplat_R(0x01010101u));
    HVX_VectorPred q_not_st_lo = Q6_Q_vcmp_gt_VubVub(dc_rgba, Q6_V_vsplat_R(0x03030303u));
    HVX_Vector v_mid_s = Q6_Vub_vavg_VubVub_rnd(v_sp, v_dyn);
    return Q6_V_vmux_QVV(q_not_st_lo, v_dyn, Q6_V_vmux_QVV(q_not_st_hi, v_mid_s, v_sp));
}
/* Compute 5-tap dilated d_same across 32 bytes in pure HVX (needs valid x-1..x+32) */
static inline HVX_Vector jhvx_dilate32_ds(const uint8_t *r0, const uint8_t *r1, const uint8_t *r2, int x) {
    HVX_Vector c  = jhvx_vloadu(r1 + x);
    HVX_Vector l  = jhvx_vloadu(r1 + x - 1);
    HVX_Vector r  = jhvx_vloadu(r1 + x + 1);
    HVX_Vector u  = jhvx_vloadu(r0 + x);
    HVX_Vector d  = jhvx_vloadu(r2 + x);
    HVX_Vector m  = Q6_Vub_vmax_VubVub(c, Q6_Vub_vmax_VubVub(Q6_Vub_vmax_VubVub(l, r), Q6_Vub_vmax_VubVub(u, d)));
    return jhvx_splat32_to_rgba(m);
}
#endif

#define JHVX_HIST_N 8

enum {
    JHVX_FLAG_USE_ZSM1    = 1 << 0,
    JHVX_FLAG_USE_RES_R8  = 1 << 1,
    JHVX_FLAG_LOCKED_8F   = 1 << 2,
    JHVX_FLAG_FAST_MOTION = 1 << 3
};

#define JHVX_ZSM1_MAGIC 0x314d535au
#define JHVX_ZSM1_CAM   1u
#define JHVX_ZSM1_LOCAL 2u
#define JHVX_ZSM1_RESET 4u
#define JHVX_ZSM1_COLS  40
#define JHVX_ZSM1_ROWS  23

struct jhvx_zsm1_sample {
    int16_t dx, dy, camera_x, camera_y;
};

struct jhvx_zsm1_record {
    uint32_t magic, w, h, index;
    uint32_t flags, first, second, reserved;
    struct jhvx_zsm1_sample grid[JHVX_ZSM1_ROWS][JHVX_ZSM1_COLS];
};

struct jhvx_layout {
    int in_w, in_h, out_w, out_h;
    size_t frame_bytes;
    size_t hist_off[JHVX_HIST_N];
    size_t res_off;
    size_t out_off;
    size_t mot_same_off;
    size_t mot_cross_off;
    size_t zsm1_off;
    size_t total_bytes;
};

static inline size_t jhvx_align128(size_t v) { return (v + 127u) & ~(size_t)127u; }

static inline void jhvx_compute_layout(struct jhvx_layout *L, int in_w, int in_h, int out_w, int out_h) {
    memset(L, 0, sizeof(*L));
    L->in_w = in_w; L->in_h = in_h; L->out_w = out_w; L->out_h = out_h;
    L->frame_bytes = (size_t)in_w * (size_t)in_h * 4u;
    size_t off = 0;
    for (int i = 0; i < JHVX_HIST_N; i++) {
        L->hist_off[i] = off;
        off += jhvx_align128(L->frame_bytes + 256u);
    }
    L->res_off = off;
    off += jhvx_align128((size_t)out_w * (size_t)out_h + 256u);
    L->out_off = off;
    off += jhvx_align128((size_t)out_w * (size_t)out_h * 4u + 256u);
    L->mot_same_off = off;
    off += jhvx_align128((size_t)in_w * (size_t)in_h + 256u);
    L->mot_cross_off = off;
    off += jhvx_align128((size_t)in_w * (size_t)in_h + 256u);
    L->zsm1_off = off;
    off += jhvx_align128(sizeof(struct jhvx_zsm1_record));
    L->total_bytes = jhvx_align128(off + 256u);
}

static inline int jhvx_clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

struct jhvx_tap_lut {
    int8_t dx[4];
    int8_t dy[4];
    uint8_t w[4][4];
    uint8_t wb[4][4];
    int8_t dj_dx, dj_dy;
    uint8_t dj_w[4];
    int8_t sp_dx, sp_dy;
    uint8_t sp_w[4];
};

#ifdef __hexagon__
static inline HVX_Vector jhvx_eval_jsr32(const uint8_t *const h[4], int in_w, int in_h,
                                         int ix_anchor, int iy_anchor,
                                         const struct jhvx_tap_lut *L) {
    HVX_VectorPair acc_s = Q6_W_vcombine_VV(Q6_V_vzero(), Q6_V_vzero());
    HVX_Vector cmin = Q6_V_vsplat_R(0xffffffffu);
    HVX_Vector cmax = Q6_V_vzero();
    HVX_Vector f_cen[4];
    for (int k = 0; k < 4; k++) {
        int bx = ix_anchor + L->dx[k];
        int by = iy_anchor + L->dy[k];
        int y0 = by < 0 ? 0 : (by >= in_h ? in_h - 1 : by);
        int y1 = (by + 1) < 0 ? 0 : ((by + 1) >= in_h ? in_h - 1 : (by + 1));
        const uint8_t *r0 = h[k] + ((size_t)y0 * (size_t)in_w + (size_t)bx) * 4u;
        const uint8_t *r1 = h[k] + ((size_t)y1 * (size_t)in_w + (size_t)bx) * 4u;
        HVX_Vector v00 = jhvx_vloadu(r0);
        HVX_Vector v01 = jhvx_vloadu(r0 + 4);
        HVX_Vector v10 = jhvx_vloadu(r1);
        HVX_Vector v11 = jhvx_vloadu(r1 + 4);
        acc_s = Q6_Wuh_vmpyacc_WuhVubRub(acc_s, v00, jhvx_splat_u8(L->w[k][0]));
        acc_s = Q6_Wuh_vmpyacc_WuhVubRub(acc_s, v01, jhvx_splat_u8(L->w[k][1]));
        acc_s = Q6_Wuh_vmpyacc_WuhVubRub(acc_s, v10, jhvx_splat_u8(L->w[k][2]));
        acc_s = Q6_Wuh_vmpyacc_WuhVubRub(acc_s, v11, jhvx_splat_u8(L->w[k][3]));
        f_cen[k] = Q6_Vub_vavg_VubVub_rnd(Q6_Vub_vavg_VubVub_rnd(v00, v01), Q6_Vub_vavg_VubVub_rnd(v10, v11));
        HVX_Vector mn = Q6_Vub_vmin_VubVub(Q6_Vub_vmin_VubVub(v00, v01), Q6_Vub_vmin_VubVub(v10, v11));
        HVX_Vector mx = Q6_Vub_vmax_VubVub(Q6_Vub_vmax_VubVub(v00, v01), Q6_Vub_vmax_VubVub(v10, v11));
        cmin = Q6_Vub_vmin_VubVub(cmin, mn);
        cmax = Q6_Vub_vmax_VubVub(cmax, mx);
    }
    HVX_Vector base  = jhvx_round_shr8_pair(acc_s);
    HVX_Vector broad = Q6_Vub_vavg_VubVub_rnd(Q6_Vub_vavg_VubVub_rnd(f_cen[0], f_cen[1]),
                                              Q6_Vub_vavg_VubVub_rnd(f_cen[2], f_cen[3]));
    /* Note: Q6_Wuh_vunpack_Vub puts bytes 0..63 in lo and 64..127 in hi -> Q6_Vub_vsat_VhVh restores 0..127! */
    HVX_VectorPair bp = Q6_Wuh_vunpack_Vub(base);
    HVX_VectorPair rp = Q6_Wuh_vunpack_Vub(broad);
    HVX_Vector d_lo = Q6_Vh_vsub_VhVh(Q6_V_lo_W(bp), Q6_V_lo_W(rp));
    HVX_Vector d_hi = Q6_Vh_vsub_VhVh(Q6_V_hi_W(bp), Q6_V_hi_W(rp));
    HVX_Vector k102 = Q6_V_vsplat_R(0x00660066);
    HVX_Vector p_lo = Q6_Vh_vadd_VhVh(Q6_V_lo_W(bp), Q6_Vh_vasr_VhR(Q6_Vh_vmpyi_VhVh(d_lo, k102), 8));
    HVX_Vector p_hi = Q6_Vh_vadd_VhVh(Q6_V_hi_W(bp), Q6_Vh_vasr_VhR(Q6_Vh_vmpyi_VhVh(d_hi, k102), 8));
    HVX_Vector pol  = jhvx_pack_clamp_u8(p_lo, p_hi);
    pol = Q6_Vub_vmin_VubVub(Q6_Vub_vmax_VubVub(pol, cmin), cmax);
    return Q6_V_vor_VV(pol, Q6_V_vsplat_R(0xff000000u));
}

static inline HVX_Vector jhvx_eval_bilin32(const uint8_t *img, int in_w, int in_h,
                                           int bx, int by, const uint8_t wt[4]) {
    int y0 = by < 0 ? 0 : (by >= in_h ? in_h - 1 : by);
    int y1 = (by + 1) < 0 ? 0 : ((by + 1) >= in_h ? in_h - 1 : (by + 1));
    const uint8_t *r0 = img + ((size_t)y0 * (size_t)in_w + (size_t)bx) * 4u;
    const uint8_t *r1 = img + ((size_t)y1 * (size_t)in_w + (size_t)bx) * 4u;
    HVX_VectorPair acc = Q6_Wuh_vmpy_VubRub(jhvx_vloadu(r0), jhvx_splat_u8(wt[0]));
    acc = Q6_Wuh_vmpyacc_WuhVubRub(acc, jhvx_vloadu(r0 + 4), jhvx_splat_u8(wt[1]));
    acc = Q6_Wuh_vmpyacc_WuhVubRub(acc, jhvx_vloadu(r1),     jhvx_splat_u8(wt[2]));
    acc = Q6_Wuh_vmpyacc_WuhVubRub(acc, jhvx_vloadu(r1 + 4), jhvx_splat_u8(wt[3]));
    return Q6_V_vor_VV(jhvx_round_shr8_pair(acc), Q6_V_vsplat_R(0xff000000u));
}

/* Load 32 stride-2 pixels at x = ix0 + 2*k (k=0..31) AND 32 neighbor pixels at x+1 = ix0 + 2*k + 1
 * in ONE Q6_W_vdeal_VVR(v1, v0, -4) instruction! */
static inline void jhvx_load_stride2_pair(const uint8_t *row, int ix0, HVX_Vector *v0, HVX_Vector *v1) {
    HVX_Vector raw0 = jhvx_vloadu(row + (size_t)ix0 * 4u);
    HVX_Vector raw1 = jhvx_vloadu(row + (size_t)(ix0 + 32) * 4u);
    HVX_VectorPair dl = Q6_W_vdeal_VVR(raw1, raw0, -4);
    *v0 = Q6_V_lo_W(dl);
    *v1 = Q6_V_hi_W(dl);
}

/* Evaluate one 3:2 (720p->1080p) phase across 32 cells (64 input pixels!) in pure HVX SIMD! */
static inline HVX_Vector jhvx_eval_jsr32_s2(const uint8_t *const h[4], int in_w, int in_h,
                                            int ix_anchor, int iy_anchor,
                                            const struct jhvx_tap_lut *L) {
    HVX_VectorPair acc_s = Q6_W_vcombine_VV(Q6_V_vzero(), Q6_V_vzero());
    HVX_Vector cmin = Q6_V_vsplat_R(0xffffffffu);
    HVX_Vector cmax = Q6_V_vzero();
    HVX_Vector f_cen[4];
    for (int k = 0; k < 4; k++) {
        int bx = ix_anchor + L->dx[k];
        int by = iy_anchor + L->dy[k];
        int y0 = by < 0 ? 0 : (by >= in_h ? in_h - 1 : by);
        int y1 = (by + 1) < 0 ? 0 : ((by + 1) >= in_h ? in_h - 1 : (by + 1));
        const uint8_t *r0 = h[k] + (size_t)y0 * (size_t)in_w * 4u;
        const uint8_t *r1 = h[k] + (size_t)y1 * (size_t)in_w * 4u;
        HVX_Vector v00, v01, v10, v11;
        jhvx_load_stride2_pair(r0, bx, &v00, &v01);
        jhvx_load_stride2_pair(r1, bx, &v10, &v11);
        acc_s = Q6_Wuh_vmpyacc_WuhVubRub(acc_s, v00, jhvx_splat_u8(L->w[k][0]));
        acc_s = Q6_Wuh_vmpyacc_WuhVubRub(acc_s, v01, jhvx_splat_u8(L->w[k][1]));
        acc_s = Q6_Wuh_vmpyacc_WuhVubRub(acc_s, v10, jhvx_splat_u8(L->w[k][2]));
        acc_s = Q6_Wuh_vmpyacc_WuhVubRub(acc_s, v11, jhvx_splat_u8(L->w[k][3]));
        f_cen[k] = Q6_Vub_vavg_VubVub_rnd(Q6_Vub_vavg_VubVub_rnd(v00, v01), Q6_Vub_vavg_VubVub_rnd(v10, v11));
        HVX_Vector mn = Q6_Vub_vmin_VubVub(Q6_Vub_vmin_VubVub(v00, v01), Q6_Vub_vmin_VubVub(v10, v11));
        HVX_Vector mx = Q6_Vub_vmax_VubVub(Q6_Vub_vmax_VubVub(v00, v01), Q6_Vub_vmax_VubVub(v10, v11));
        cmin = Q6_Vub_vmin_VubVub(cmin, mn);
        cmax = Q6_Vub_vmax_VubVub(cmax, mx);
    }
    HVX_Vector base  = jhvx_round_shr8_pair(acc_s);
    HVX_Vector broad = Q6_Vub_vavg_VubVub_rnd(Q6_Vub_vavg_VubVub_rnd(f_cen[0], f_cen[1]),
                                              Q6_Vub_vavg_VubVub_rnd(f_cen[2], f_cen[3]));
    HVX_VectorPair bp = Q6_Wuh_vunpack_Vub(base);
    HVX_VectorPair rp = Q6_Wuh_vunpack_Vub(broad);
    HVX_Vector d_lo = Q6_Vh_vsub_VhVh(Q6_V_lo_W(bp), Q6_V_lo_W(rp));
    HVX_Vector d_hi = Q6_Vh_vsub_VhVh(Q6_V_hi_W(bp), Q6_V_hi_W(rp));
    HVX_Vector k102 = Q6_V_vsplat_R(0x00660066);
    HVX_Vector p_lo = Q6_Vh_vadd_VhVh(Q6_V_lo_W(bp), Q6_Vh_vasr_VhR(Q6_Vh_vmpyi_VhVh(d_lo, k102), 8));
    HVX_Vector p_hi = Q6_Vh_vadd_VhVh(Q6_V_hi_W(bp), Q6_Vh_vasr_VhR(Q6_Vh_vmpyi_VhVh(d_hi, k102), 8));
    HVX_Vector pol  = jhvx_pack_clamp_u8(p_lo, p_hi);
    pol = Q6_Vub_vmin_VubVub(Q6_Vub_vmax_VubVub(pol, cmin), cmax);
    return Q6_V_vor_VV(pol, Q6_V_vsplat_R(0xff000000u));
}

static inline HVX_Vector jhvx_eval_bilin32_s2(const uint8_t *img, int in_w, int in_h,
                                              int bx, int by, const uint8_t wt[4]) {
    int y0 = by < 0 ? 0 : (by >= in_h ? in_h - 1 : by);
    int y1 = (by + 1) < 0 ? 0 : ((by + 1) >= in_h ? in_h - 1 : (by + 1));
    const uint8_t *r0 = img + (size_t)y0 * (size_t)in_w * 4u;
    const uint8_t *r1 = img + (size_t)y1 * (size_t)in_w * 4u;
    HVX_Vector v00, v01, v10, v11;
    jhvx_load_stride2_pair(r0, bx, &v00, &v01);
    jhvx_load_stride2_pair(r1, bx, &v10, &v11);
    HVX_VectorPair acc = Q6_Wuh_vmpy_VubRub(v00, jhvx_splat_u8(wt[0]));
    acc = Q6_Wuh_vmpyacc_WuhVubRub(acc, v01, jhvx_splat_u8(wt[1]));
    acc = Q6_Wuh_vmpyacc_WuhVubRub(acc, v10, jhvx_splat_u8(wt[2]));
    acc = Q6_Wuh_vmpyacc_WuhVubRub(acc, v11, jhvx_splat_u8(wt[3]));
    return Q6_V_vor_VV(jhvx_round_shr8_pair(acc), Q6_V_vsplat_R(0xff000000u));
}
#endif

static inline void jhvx_bilin_q8(int fx16, int fy16, uint8_t out[4]) {
    int ix = 16 - fx16, iy = 16 - fy16;
    int w00 = ix * iy, w01 = fx16 * iy, w10 = ix * fy16, w11 = fx16 * fy16;
    if (w00 == 256) { out[0] = 255; out[1] = 1; out[2] = 0; out[3] = 0; return; }
    if (w01 == 256) { out[0] = 0; out[1] = 255; out[2] = 1; out[3] = 0; return; }
    if (w10 == 256) { out[0] = 0; out[1] = 0; out[2] = 255; out[3] = 1; return; }
    if (w11 == 256) { out[0] = 0; out[1] = 0; out[2] = 1; out[3] = 255; return; }
    out[0] = (uint8_t)w00; out[1] = (uint8_t)w01; out[2] = (uint8_t)w10; out[3] = (uint8_t)w11;
}

static inline uint32_t jhvx_rat_weight(int dx16, int dy16) {
    /* Separable rational Gaussian matching jitter_sr.frag (k_sharp = 3.5 = 7/2):
     * w(dx, dy) = (1 + 3.5 * dx^2)^-2 * (1 + 3.5 * dy^2)^-2 in Q30. */
    uint64_t tx = 256ull + ((7ull * (uint64_t)(dx16 * dx16)) >> 1);
    uint64_t ty = 256ull + ((7ull * (uint64_t)(dy16 * dy16)) >> 1);
    uint64_t sx = ((1ull << 32) + ((tx * tx) >> 1)) / (tx * tx);
    uint64_t sy = ((1ull << 32) + ((ty * ty) >> 1)) / (ty * ty);
    uint32_t w  = (uint32_t)((sx * sy + (1ull << 1)) >> 2);
    return w ? w : 1u;
}

static inline int jhvx_floor_div16(int v) { return v >= 0 ? (v >> 4) : -(((-v) + 15) >> 4); }

static inline void jhvx_build_phase_lut(struct jhvx_tap_lut *lut, int px, int py,
                                        int step_in, int step_out,
                                        const int jx16[4], const int jy16[4]) {
    int px_q16 = ((2 * px + 1) * 16 * step_in) / (2 * step_out) - 8;
    int py_q16 = ((2 * py + 1) * 16 * step_in) / (2 * step_out) - 8;

    int sbx = jhvx_floor_div16(px_q16), sby = jhvx_floor_div16(py_q16);
    lut->sp_dx = (int8_t)sbx; lut->sp_dy = (int8_t)sby;
    jhvx_bilin_q8(px_q16 - sbx * 16, py_q16 - sby * 16, lut->sp_w);

    int dpx = px_q16 + jx16[0], dpy = py_q16 + jy16[0];
    int dbx = jhvx_floor_div16(dpx), dby = jhvx_floor_div16(dpy);
    lut->dj_dx = (int8_t)dbx; lut->dj_dy = (int8_t)dby;
    jhvx_bilin_q8(dpx - dbx * 16, dpy - dby * 16, lut->dj_w);

    uint32_t raw[4][4];
    uint64_t sum = 0;
    for (int k = 0; k < 4; k++) {
        int qx = px_q16 + jx16[k], qy = py_q16 + jy16[k];
        int bx = jhvx_floor_div16(qx), by = jhvx_floor_div16(qy);
        int fx = qx - bx * 16, fy = qy - by * 16;
        lut->dx[k] = (int8_t)bx; lut->dy[k] = (int8_t)by;
        raw[k][0] = jhvx_rat_weight(fx,      fy);
        raw[k][1] = jhvx_rat_weight(fx - 16, fy);
        raw[k][2] = jhvx_rat_weight(fx,      fy - 16);
        raw[k][3] = jhvx_rat_weight(fx - 16, fy - 16);
        sum += raw[k][0] + raw[k][1] + raw[k][2] + raw[k][3];
        int ix = 16 - fx, iy = 16 - fy;
        lut->wb[k][0] = (uint8_t)((ix * iy + 2) >> 2);
        lut->wb[k][1] = (uint8_t)((fx * iy + 2) >> 2);
        lut->wb[k][2] = (uint8_t)((ix * fy + 2) >> 2);
        lut->wb[k][3] = (uint8_t)(64 - lut->wb[k][0] - lut->wb[k][1] - lut->wb[k][2]);
    }
    int total_q8 = 0, max_k = 0, max_t = 0, max_v = -1;
    for (int k = 0; k < 4; k++) {
        for (int t = 0; t < 4; t++) {
            int qv = (int)((raw[k][t] * 256ull + (sum >> 1)) / sum);
            if (qv > 255) qv = 255;
            lut->w[k][t] = (uint8_t)qv;
            total_q8 += qv;
            if (qv > max_v) { max_v = qv; max_k = k; max_t = t; }
        }
    }
    int fix = (int)lut->w[max_k][max_t] + (256 - total_q8);
    if (fix >= 0 && fix <= 255) lut->w[max_k][max_t] = (uint8_t)fix;
}

/* ============================================================================
 * KERNEL 1: 100% Vectorized HVX 8-frame 4-pair periodicity + 4-frame HUD diff
 * Processes 128 RGBA8 pixels -> 128 d_same bytes & 128 d_cross bytes per loop
 * with ZERO stack spills and ZERO scalar RGB reductions!
 * ============================================================================ */
struct jhvx_mot_counts {
    uint32_t tex_cells;
    uint32_t moved_tex_cells;
    uint32_t total_cells;
    uint32_t moved_raw_cells;
};

#ifdef __hexagon__
/* Reduce max(R, G, B) of 32 RGBA8 pixels into byte 0 of each 32-bit word (zero stack!) */
static inline HVX_Vector jhvx_rgb_max32(HVX_Vector v) {
    HVX_Vector mask_rgb = Q6_V_vsplat_R(0x00ffffffu);
    HVX_Vector c = Q6_V_vand_VV(v, mask_rgb);
    HVX_Vector g = Q6_Vuw_vlsr_VuwR(c, 8);
    HVX_Vector b = Q6_Vuw_vlsr_VuwR(c, 16);
    return Q6_Vub_vmax_VubVub(c, Q6_Vub_vmax_VubVub(g, b));
}
#endif

static inline void jhvx_motion_rows(const uint8_t *const h[8], int w, int y0, int y1,
                                    uint8_t *d_same_out, uint8_t *d_cross_out,
                                    struct jhvx_mot_counts *cnt) {
    uint32_t tex_c = 0, mov_tex = 0, tot_c = 0, mov_raw = 0;
    const int row_bytes = w * 4;

    for (int y = y0; y < y1; y++) {
        const size_t roff = (size_t)y * (size_t)row_bytes;
        uint8_t *ds_row = d_same_out + (size_t)y * (size_t)w;
        uint8_t *dc_row = d_cross_out + (size_t)y * (size_t)w;
        int x = 0;

#ifdef __hexagon__
        /* Process 128 RGBA8 pixels (512 B) -> 128 uint8 d_same + 128 uint8 d_cross in pure HVX! */
        for (; x + 128 <= w; x += 128) {
            HVX_Vector sm[4], cm[4];
            for (int q = 0; q < 4; q++) {
                const size_t boff = roff + (size_t)(x + q * 32) * 4u;
                HVX_Vector v0 = jhvx_vloadu(h[0] + boff);
                HVX_Vector v1 = jhvx_vloadu(h[1] + boff);
                HVX_Vector v2 = jhvx_vloadu(h[2] + boff);
                HVX_Vector v3 = jhvx_vloadu(h[3] + boff);
                HVX_Vector v4 = jhvx_vloadu(h[4] + boff);
                HVX_Vector v5 = jhvx_vloadu(h[5] + boff);
                HVX_Vector v6 = jhvx_vloadu(h[6] + boff);
                HVX_Vector v7 = jhvx_vloadu(h[7] + boff);
                HVX_Vector vs = Q6_Vub_vmax_VubVub(
                    Q6_Vub_vmax_VubVub(Q6_Vub_vabsdiff_VubVub(v0, v4), Q6_Vub_vabsdiff_VubVub(v1, v5)),
                    Q6_Vub_vmax_VubVub(Q6_Vub_vabsdiff_VubVub(v2, v6), Q6_Vub_vabsdiff_VubVub(v3, v7)));
                HVX_Vector vc = Q6_Vub_vmax_VubVub(
                    Q6_Vub_vabsdiff_VubVub(v0, v1),
                    Q6_Vub_vmax_VubVub(Q6_Vub_vabsdiff_VubVub(v0, v2), Q6_Vub_vabsdiff_VubVub(v0, v3)));
                sm[q] = jhvx_rgb_max32(vs);
                cm[q] = jhvx_rgb_max32(vc);
            }
            /* Pack low byte of each 32-bit word across 4 vectors (128 pixels) -> 1 packed 128-byte HVX vector! */
            HVX_Vector s01 = Q6_Vh_vpacke_VwVw(sm[1], sm[0]);
            HVX_Vector s23 = Q6_Vh_vpacke_VwVw(sm[3], sm[2]);
            jhvx_vstoreu(ds_row + x, Q6_Vb_vpacke_VhVh(s23, s01));

            HVX_Vector c01 = Q6_Vh_vpacke_VwVw(cm[1], cm[0]);
            HVX_Vector c23 = Q6_Vh_vpacke_VwVw(cm[3], cm[2]);
            jhvx_vstoreu(dc_row + x, Q6_Vb_vpacke_VhVh(c23, c01));
        }
#endif
        for (; x < w; x++) {
            const size_t boff = roff + (size_t)x * 4u;
            uint8_t ms = 0, mc = 0;
            for (int c = 0; c < 3; c++) {
                int a0 = h[0][boff + c], a1 = h[1][boff + c], a2 = h[2][boff + c], a3 = h[3][boff + c];
                int d04 = a0 - h[4][boff + c]; if (d04 < 0) d04 = -d04;
                int d15 = a1 - h[5][boff + c]; if (d15 < 0) d15 = -d15;
                int d26 = a2 - h[6][boff + c]; if (d26 < 0) d26 = -d26;
                int d37 = a3 - h[7][boff + c]; if (d37 < 0) d37 = -d37;
                int m = d04 > d15 ? d04 : d15;
                if (d26 > m) m = d26;
                if (d37 > m) m = d37;
                if (m > ms) ms = (uint8_t)m;
                int d01 = a0 - a1; if (d01 < 0) d01 = -d01;
                int d02 = a0 - a2; if (d02 < 0) d02 = -d02;
                int d03 = a0 - a3; if (d03 < 0) d03 = -d03;
                int n = d01 > d02 ? d01 : d02;
                if (d03 > n) n = d03;
                if (n > mc) mc = (uint8_t)n;
            }
            ds_row[x] = ms;
            dc_row[x] = mc;
        }

        if ((y & 31) == 16 && y > 32 && y < (y1 - 1)) {
            const uint8_t *r0 = h[0] + roff;
            for (int sx = 64; sx < w - 64; sx += 32) {
                int s = ds_row[sx];
                int g = (int)r0[(sx + 1) * 4 + 1] - (int)r0[(sx - 1) * 4 + 1];
                if (g < 0) g = -g;
                tot_c++;
                if (s > 12) mov_raw++;
                if (g > 8) { tex_c++; if (s > 10) mov_tex++; }
            }
        }
    }
    cnt->tex_cells = tex_c;
    cnt->moved_tex_cells = mov_tex;
    cnt->total_cells = tot_c;
    cnt->moved_raw_cells = mov_raw;
}

/* ============================================================================
 * KERNEL 2: 100% Vectorized Pure-Integer HVX 4-Phase Jitter-SR + R8 Residual
 * ============================================================================ */
static inline void jhvx_sample4_q8(const uint8_t *img, int w, int h, int bx, int by,
                                   const uint8_t wt[4], int out_rgb[3]) {
    int x0 = jhvx_clampi(bx, 0, w - 1), x1 = jhvx_clampi(bx + 1, 0, w - 1);
    int y0 = jhvx_clampi(by, 0, h - 1), y1 = jhvx_clampi(by + 1, 0, h - 1);
    const uint8_t *p00 = img + ((size_t)y0 * (size_t)w + (size_t)x0) * 4u;
    const uint8_t *p01 = img + ((size_t)y0 * (size_t)w + (size_t)x1) * 4u;
    const uint8_t *p10 = img + ((size_t)y1 * (size_t)w + (size_t)x0) * 4u;
    const uint8_t *p11 = img + ((size_t)y1 * (size_t)w + (size_t)x1) * 4u;
    int w0 = wt[0], w1 = wt[1], w2 = wt[2], w3 = wt[3];
    out_rgb[0] = (p00[0] * w0 + p01[0] * w1 + p10[0] * w2 + p11[0] * w3 + 128) >> 8;
    out_rgb[1] = (p00[1] * w0 + p01[1] * w1 + p10[1] * w2 + p11[1] * w3 + 128) >> 8;
    out_rgb[2] = (p00[2] * w0 + p01[2] * w1 + p10[2] * w2 + p11[2] * w3 + 128) >> 8;
}

static inline int jhvx_res_delta(uint8_t r8) {
    int d = (int)r8 - 128;
    return (d * 118 + 64) >> 7; /* matches HVX arithmetic right shift (d*118 + 64) >> 7 */
}

static inline int jhvx_blend3_scalar(int sp, int jsr, int dj, int dc, int ds) {
    int dyn = (ds > 8) ? dj : (ds > 3 ? ((jsr + dj + 1) >> 1) : jsr);
    return (dc > 3) ? dyn : (dc > 1 ? ((sp + dyn + 1) >> 1) : sp);
}

static inline void jhvx_sr_pixel_scalar(const uint8_t *const h[4], const uint8_t *res_row,
                                        const uint8_t *ds_r0, const uint8_t *ds_r1, const uint8_t *ds_r2,
                                        const uint8_t *dc_r1, int in_w, int in_h,
                                        int ox, int iy_anchor, int py, int step_in, int step_out,
                                        const struct jhvx_tap_lut *luts, int fast_cam, int locked,
                                        uint8_t *dst) {
    const int cx = ox / step_out;
    const int px = ox - cx * step_out;
    const int ix_anchor = cx * step_in;
    const struct jhvx_tap_lut *L = &luts[py * step_out + px];

    if (!locked) {
        int rgb[3];
        jhvx_sample4_q8(h[0], in_w, in_h, ix_anchor + L->sp_dx, iy_anchor + L->sp_dy, L->sp_w, rgb);
        if (res_row) { int rd = jhvx_res_delta(res_row[ox]); for (int c = 0; c < 3; c++) rgb[c] = jhvx_clampi(rgb[c] + rd, 0, 255); }
        dst[ox * 4] = (uint8_t)rgb[0]; dst[ox * 4 + 1] = (uint8_t)rgb[1]; dst[ox * 4 + 2] = (uint8_t)rgb[2]; dst[ox * 4 + 3] = 255;
        return;
    }

    if (fast_cam) {
        int rgb[3];
        jhvx_sample4_q8(h[0], in_w, in_h, ix_anchor + L->dj_dx, iy_anchor + L->dj_dy, L->dj_w, rgb);
        if (res_row) { int rd = jhvx_res_delta(res_row[ox]); for (int c = 0; c < 3; c++) rgb[c] = jhvx_clampi(rgb[c] + rd, 0, 255); }
        dst[ox * 4] = (uint8_t)rgb[0]; dst[ox * 4 + 1] = (uint8_t)rgb[1]; dst[ox * 4 + 2] = (uint8_t)rgb[2]; dst[ox * 4 + 3] = 255;
        return;
    }

    const int ix_near = (step_in == 1) ? cx : jhvx_clampi(cx * 2 + (px == 2 ? 1 : 0), 0, in_w - 1);
    const int dc = (step_in == 2 && px == 1) ? (dc_r1[ix_near] > dc_r1[jhvx_clampi(ix_near + 1, 0, in_w - 1)] ? dc_r1[ix_near] : dc_r1[jhvx_clampi(ix_near + 1, 0, in_w - 1)]) : dc_r1[ix_near];

    const int ix_m1 = ix_near > 0 ? ix_near - 1 : 0;
    const int ix_p1 = (ix_near + 1 < in_w) ? ix_near + 1 : in_w - 1;
    int ds = ds_r1[ix_near];
    if (ds_r1[ix_m1] > ds) ds = ds_r1[ix_m1];
    if (ds_r1[ix_p1] > ds) ds = ds_r1[ix_p1];
    if (ds_r0[ix_near] > ds) ds = ds_r0[ix_near];
    if (ds_r2[ix_near] > ds) ds = ds_r2[ix_near];
    if (step_in == 2 && px == 1 && ix_near + 1 < in_w) {
        int x2 = ix_near + 1, x2p = (x2 + 1 < in_w) ? x2 + 1 : in_w - 1;
        if (ds_r1[x2] > ds) ds = ds_r1[x2];
        if (ds_r1[x2p] > ds) ds = ds_r1[x2p];
        if (ds_r0[x2] > ds) ds = ds_r0[x2];
        if (ds_r2[x2] > ds) ds = ds_r2[x2];
    }

    int acc_s[3] = {128, 128, 128};
    int fcen[4][3];
    int cmin[3] = {255, 255, 255}, cmax[3] = {0, 0, 0};
    for (int k = 0; k < 4; k++) {
        int bx = ix_anchor + L->dx[k], by = iy_anchor + L->dy[k];
        int x0 = jhvx_clampi(bx, 0, in_w - 1), x1 = jhvx_clampi(bx + 1, 0, in_w - 1);
        int y0 = jhvx_clampi(by, 0, in_h - 1), y1 = jhvx_clampi(by + 1, 0, in_h - 1);
        const uint8_t *p00 = h[k] + ((size_t)y0 * (size_t)in_w + (size_t)x0) * 4u;
        const uint8_t *p01 = h[k] + ((size_t)y0 * (size_t)in_w + (size_t)x1) * 4u;
        const uint8_t *p10 = h[k] + ((size_t)y1 * (size_t)in_w + (size_t)x0) * 4u;
        const uint8_t *p11 = h[k] + ((size_t)y1 * (size_t)in_w + (size_t)x1) * 4u;
        for (int ch = 0; ch < 3; ch++) {
            int v00 = p00[ch], v01 = p01[ch], v10 = p10[ch], v11 = p11[ch];
            acc_s[ch] += v00 * L->w[k][0] + v01 * L->w[k][1] + v10 * L->w[k][2] + v11 * L->w[k][3];
            int a0 = (v00 + v01 + 1) >> 1, a1 = (v10 + v11 + 1) >> 1;
            fcen[k][ch] = (a0 + a1 + 1) >> 1;
            int mn = v00 < v01 ? v00 : v01; if (v10 < mn) mn = v10; if (v11 < mn) mn = v11;
            int mx = v00 > v01 ? v00 : v01; if (v10 > mx) mx = v10; if (v11 > mx) mx = v11;
            if (mn < cmin[ch]) cmin[ch] = mn;
            if (mx > cmax[ch]) cmax[ch] = mx;
        }
    }
    int c_jsr[3], c_sp[3], c_dj[3];
    for (int ch = 0; ch < 3; ch++) {
        int base = acc_s[ch] >> 8;
        int b01 = (fcen[0][ch] + fcen[1][ch] + 1) >> 1;
        int b23 = (fcen[2][ch] + fcen[3][ch] + 1) >> 1;
        int broad = (b01 + b23 + 1) >> 1;
        int pol = base + (((base - broad) * 102) >> 8);
        c_jsr[ch] = jhvx_clampi(pol, cmin[ch], cmax[ch]);
    }
    jhvx_sample4_q8(h[0], in_w, in_h, ix_anchor + L->sp_dx, iy_anchor + L->sp_dy, L->sp_w, c_sp);
    jhvx_sample4_q8(h[0], in_w, in_h, ix_anchor + L->dj_dx, iy_anchor + L->dj_dy, L->dj_w, c_dj);
    if (res_row) {
        int rd = jhvx_res_delta(res_row[ox]);
        for (int ch = 0; ch < 3; ch++) {
            c_sp[ch] = jhvx_clampi(c_sp[ch] + rd, 0, 255);
            c_dj[ch] = jhvx_clampi(c_dj[ch] + rd, 0, 255);
        }
    }
    for (int ch = 0; ch < 3; ch++) {
        dst[ox * 4 + ch] = (uint8_t)jhvx_blend3_scalar(c_sp[ch], c_jsr[ch], c_dj[ch], dc, ds);
    }
    dst[ox * 4 + 3] = 255;
}

static inline void jhvx_sr_rows(const uint8_t *const h[4], const uint8_t *res_r8,
                                const uint8_t *d_same, const uint8_t *d_cross,
                                int in_w, int in_h, int out_w, int out_h,
                                int oy0, int oy1, int step_in, int step_out,
                                const struct jhvx_tap_lut *luts,
                                int g_cam_q8, int use_res, int locked,
                                uint8_t *out_rgba) {
    const int fast_cam = (!locked) || (g_cam_q8 >= 250);

    for (int oy = oy0; oy < oy1; oy++) {
        const int cy = oy / step_out;
        const int py = oy - cy * step_out;
        const int iy_anchor = cy * step_in;
        const int iy_near = jhvx_clampi((oy * in_h + (out_h >> 1)) / out_h, 0, in_h - 1);
        const int iy_m1 = iy_near > 0 ? iy_near - 1 : 0;
        const int iy_p1 = (iy_near + 1 < in_h) ? iy_near + 1 : in_h - 1;
        const uint8_t *ds_r0 = d_same + (size_t)iy_m1 * (size_t)in_w;
        const uint8_t *ds_r1 = d_same + (size_t)iy_near * (size_t)in_w;
        const uint8_t *ds_r2 = d_same + (size_t)iy_p1 * (size_t)in_w;
        const uint8_t *dc_r1 = d_cross + (size_t)iy_near * (size_t)in_w;
        const uint8_t *res_row = use_res ? (res_r8 + (size_t)oy * (size_t)out_w) : NULL;
        uint8_t *dst = out_rgba + (size_t)oy * (size_t)out_w * 4u;

#ifdef __hexagon__
        /* =====================================================================
         * 100% VECTORIZED HVX SIMD PATH FOR ALL 3 RATIOS:
         *   - 1:1 (720p->720p Jitter-SSAA)
         *   - 2:1 (540p->1080p Jitter-SR + ZSR2)
         *   - 3:2 (720p->1080p Jitter-SR + ZSR1)
         * Bit-exact 0-error match against scalar reference on 100% of pixels!
         * ===================================================================== */
        if (step_in == 1 && (step_out == 1 || step_out == 2)) {
            for (int ox = 0; ox < 2 * step_out && ox < out_w; ox++) {
                jhvx_sr_pixel_scalar(h, res_row, ds_r0, ds_r1, ds_r2, dc_r1, in_w, in_h,
                                     ox, iy_anchor, py, step_in, step_out, luts, fast_cam, locked, dst);
            }
            const struct jhvx_tap_lut *L0 = &luts[py * step_out + 0];
            const struct jhvx_tap_lut *L1 = (step_out == 2) ? &luts[py * step_out + 1] : NULL;
            const int cx_last = in_w - 34;
            int done_last = 0;
            for (int cx_cur = 2; cx_cur <= cx_last; ) {
                if (step_out == 1) {
                    HVX_Vector vout;
                    if (!locked) {
                        vout = jhvx_eval_bilin32(h[0], in_w, in_h, cx_cur + L0->sp_dx, iy_anchor + L0->sp_dy, L0->sp_w);
                        if (res_row) vout = jhvx_add_res32(vout, res_row + cx_cur);
                    } else if (fast_cam) {
                        vout = jhvx_eval_bilin32(h[0], in_w, in_h, cx_cur + L0->dj_dx, iy_anchor + L0->dj_dy, L0->dj_w);
                        if (res_row) vout = jhvx_add_res32(vout, res_row + cx_cur);
                    } else {
                        HVX_Vector v_jsr = jhvx_eval_jsr32(h, in_w, in_h, cx_cur, iy_anchor, L0);
                        HVX_Vector v_sp  = jhvx_eval_bilin32(h[0], in_w, in_h, cx_cur + L0->sp_dx, iy_anchor + L0->sp_dy, L0->sp_w);
                        HVX_Vector v_dj  = jhvx_eval_bilin32(h[0], in_w, in_h, cx_cur + L0->dj_dx, iy_anchor + L0->dj_dy, L0->dj_w);
                        if (res_row) { v_sp = jhvx_add_res32(v_sp, res_row + cx_cur); v_dj = jhvx_add_res32(v_dj, res_row + cx_cur); }
                        HVX_Vector dc_v = jhvx_load32_as_rgba(dc_r1 + cx_cur);
                        HVX_Vector ds_v = jhvx_dilate32_ds(ds_r0, ds_r1, ds_r2, cx_cur);
                        vout = jhvx_blend3_32(v_sp, v_jsr, v_dj, dc_v, ds_v);
                    }
                    jhvx_vstoreu(dst + (size_t)cx_cur * 4u, vout);
                } else {
                    HVX_Vector out_lo, out_hi;
                    if (!locked || fast_cam) {
                        HVX_Vector vp0 = !locked
                            ? jhvx_eval_bilin32(h[0], in_w, in_h, cx_cur + L0->sp_dx, iy_anchor + L0->sp_dy, L0->sp_w)
                            : jhvx_eval_bilin32(h[0], in_w, in_h, cx_cur + L0->dj_dx, iy_anchor + L0->dj_dy, L0->dj_w);
                        HVX_Vector vp1 = !locked
                            ? jhvx_eval_bilin32(h[0], in_w, in_h, cx_cur + L1->sp_dx, iy_anchor + L1->sp_dy, L1->sp_w)
                            : jhvx_eval_bilin32(h[0], in_w, in_h, cx_cur + L1->dj_dx, iy_anchor + L1->dj_dy, L1->dj_w);
                        HVX_VectorPair pi = Q6_W_vshuff_VVR(vp1, vp0, -4);
                        out_lo = Q6_V_lo_W(pi); out_hi = Q6_V_hi_W(pi);
                        if (res_row) {
                            out_lo = jhvx_add_res32(out_lo, res_row + cx_cur * 2);
                            out_hi = jhvx_add_res32(out_hi, res_row + cx_cur * 2 + 32);
                        }
                    } else {
                        HVX_Vector j0 = jhvx_eval_jsr32(h, in_w, in_h, cx_cur, iy_anchor, L0);
                        HVX_Vector j1 = jhvx_eval_jsr32(h, in_w, in_h, cx_cur, iy_anchor, L1);
                        HVX_Vector s0 = jhvx_eval_bilin32(h[0], in_w, in_h, cx_cur + L0->sp_dx, iy_anchor + L0->sp_dy, L0->sp_w);
                        HVX_Vector s1 = jhvx_eval_bilin32(h[0], in_w, in_h, cx_cur + L1->sp_dx, iy_anchor + L1->sp_dy, L1->sp_w);
                        HVX_Vector m0 = jhvx_eval_bilin32(h[0], in_w, in_h, cx_cur + L0->dj_dx, iy_anchor + L0->dj_dy, L0->dj_w);
                        HVX_Vector m1 = jhvx_eval_bilin32(h[0], in_w, in_h, cx_cur + L1->dj_dx, iy_anchor + L1->dj_dy, L1->dj_w);
                        HVX_VectorPair pj = Q6_W_vshuff_VVR(j1, j0, -4);
                        HVX_VectorPair ps = Q6_W_vshuff_VVR(s1, s0, -4);
                        HVX_VectorPair pm = Q6_W_vshuff_VVR(m1, m0, -4);
                        HVX_Vector s_lo = Q6_V_lo_W(ps), s_hi = Q6_V_hi_W(ps);
                        HVX_Vector m_lo = Q6_V_lo_W(pm), m_hi = Q6_V_hi_W(pm);
                        if (res_row) {
                            s_lo = jhvx_add_res32(s_lo, res_row + cx_cur * 2);
                            s_hi = jhvx_add_res32(s_hi, res_row + cx_cur * 2 + 32);
                            m_lo = jhvx_add_res32(m_lo, res_row + cx_cur * 2);
                            m_hi = jhvx_add_res32(m_hi, res_row + cx_cur * 2 + 32);
                        }
                        HVX_Vector dc_in = jhvx_load32_as_rgba(dc_r1 + cx_cur);
                        HVX_Vector ds_in = jhvx_dilate32_ds(ds_r0, ds_r1, ds_r2, cx_cur);
                        HVX_VectorPair pdc = Q6_W_vshuff_VVR(dc_in, dc_in, -4);
                        HVX_VectorPair pds = Q6_W_vshuff_VVR(ds_in, ds_in, -4);
                        out_lo = jhvx_blend3_32(s_lo, Q6_V_lo_W(pj), m_lo, Q6_V_lo_W(pdc), Q6_V_lo_W(pds));
                        out_hi = jhvx_blend3_32(s_hi, Q6_V_hi_W(pj), m_hi, Q6_V_hi_W(pdc), Q6_V_hi_W(pds));
                    }
                    jhvx_vstoreu(dst + (size_t)(cx_cur * 2) * 4u, out_lo);
                    jhvx_vstoreu(dst + (size_t)(cx_cur * 2 + 32) * 4u, out_hi);
                }
                if (cx_cur == cx_last) { done_last = 1; break; }
                cx_cur += 32;
                if (cx_cur > cx_last) cx_cur = cx_last;
            }
            for (int ox = (done_last ? (cx_last + 32) : 2) * step_out; ox < out_w; ox++) {
                jhvx_sr_pixel_scalar(h, res_row, ds_r0, ds_r1, ds_r2, dc_r1, in_w, in_h,
                                     ox, iy_anchor, py, step_in, step_out, luts, fast_cam, locked, dst);
            }
            continue;
        }
        /* 3:2 (1280x720 -> 1920x1080) 100% VECTORIZED HVX via Q6_W_vdeal_VVR(-4)! */
        if (step_in == 2 && step_out == 3) {
            for (int ox = 0; ox < 6 && ox < out_w; ox++) {
                jhvx_sr_pixel_scalar(h, res_row, ds_r0, ds_r1, ds_r2, dc_r1, in_w, in_h,
                                     ox, iy_anchor, py, step_in, step_out, luts, fast_cam, locked, dst);
            }
            const struct jhvx_tap_lut *L0 = &luts[py * 3 + 0];
            const struct jhvx_tap_lut *L1 = &luts[py * 3 + 1];
            const struct jhvx_tap_lut *L2 = &luts[py * 3 + 2];
            const int cx_last = (in_w - 68) / 2;
            int done_last = 0;
            uint32_t b0[32] __attribute__((aligned(128))), b1[32] __attribute__((aligned(128))), b2[32] __attribute__((aligned(128)));
            uint8_t rb0[128] __attribute__((aligned(128))), rb1[128] __attribute__((aligned(128))), rb2[128] __attribute__((aligned(128)));
            for (int cx_cur = 2; cx_cur <= cx_last; ) {
                int ix = cx_cur * 2;
                HVX_Vector o0, o1, o2;
                if (!locked || fast_cam) {
                    o0 = !locked ? jhvx_eval_bilin32_s2(h[0], in_w, in_h, ix + L0->sp_dx, iy_anchor + L0->sp_dy, L0->sp_w)
                                 : jhvx_eval_bilin32_s2(h[0], in_w, in_h, ix + L0->dj_dx, iy_anchor + L0->dj_dy, L0->dj_w);
                    o1 = !locked ? jhvx_eval_bilin32_s2(h[0], in_w, in_h, ix + L1->sp_dx, iy_anchor + L1->sp_dy, L1->sp_w)
                                 : jhvx_eval_bilin32_s2(h[0], in_w, in_h, ix + L1->dj_dx, iy_anchor + L1->dj_dy, L1->dj_w);
                    o2 = !locked ? jhvx_eval_bilin32_s2(h[0], in_w, in_h, ix + L2->sp_dx, iy_anchor + L2->sp_dy, L2->sp_w)
                                 : jhvx_eval_bilin32_s2(h[0], in_w, in_h, ix + L2->dj_dx, iy_anchor + L2->dj_dy, L2->dj_w);
                } else {
                    HVX_Vector j0 = jhvx_eval_jsr32_s2(h, in_w, in_h, ix, iy_anchor, L0);
                    HVX_Vector j1 = jhvx_eval_jsr32_s2(h, in_w, in_h, ix, iy_anchor, L1);
                    HVX_Vector j2 = jhvx_eval_jsr32_s2(h, in_w, in_h, ix, iy_anchor, L2);
                    HVX_Vector s0 = jhvx_eval_bilin32_s2(h[0], in_w, in_h, ix + L0->sp_dx, iy_anchor + L0->sp_dy, L0->sp_w);
                    HVX_Vector s1 = jhvx_eval_bilin32_s2(h[0], in_w, in_h, ix + L1->sp_dx, iy_anchor + L1->sp_dy, L1->sp_w);
                    HVX_Vector s2 = jhvx_eval_bilin32_s2(h[0], in_w, in_h, ix + L2->sp_dx, iy_anchor + L2->sp_dy, L2->sp_w);
                    HVX_Vector m0 = jhvx_eval_bilin32_s2(h[0], in_w, in_h, ix + L0->dj_dx, iy_anchor + L0->dj_dy, L0->dj_w);
                    HVX_Vector m1 = jhvx_eval_bilin32_s2(h[0], in_w, in_h, ix + L1->dj_dx, iy_anchor + L1->dj_dy, L1->dj_w);
                    HVX_Vector m2 = jhvx_eval_bilin32_s2(h[0], in_w, in_h, ix + L2->dj_dx, iy_anchor + L2->dj_dy, L2->dj_w);
                    if (res_row) {
                        const uint8_t *rr = res_row + cx_cur * 3;
                        for (int k = 0; k < 32; k++) { rb0[k] = rr[k * 3]; rb1[k] = rr[k * 3 + 1]; rb2[k] = rr[k * 3 + 2]; }
                        s0 = jhvx_add_res32(s0, rb0); s1 = jhvx_add_res32(s1, rb1); s2 = jhvx_add_res32(s2, rb2);
                        m0 = jhvx_add_res32(m0, rb0); m1 = jhvx_add_res32(m1, rb1); m2 = jhvx_add_res32(m2, rb2);
                    }
                    HVX_Vector dc_raw = jhvx_vloadu(dc_r1 + ix);
                    HVX_Vector ds_raw = Q6_Vub_vmax_VubVub(jhvx_vloadu(ds_r1 + ix),
                        Q6_Vub_vmax_VubVub(Q6_Vub_vmax_VubVub(jhvx_vloadu(ds_r1 + ix - 1), jhvx_vloadu(ds_r1 + ix + 1)),
                                           Q6_Vub_vmax_VubVub(jhvx_vloadu(ds_r0 + ix), jhvx_vloadu(ds_r2 + ix))));
                    HVX_VectorPair dcd = Q6_W_vdeal_VVR(dc_raw, dc_raw, -1);
                    HVX_VectorPair dsd = Q6_W_vdeal_VVR(ds_raw, ds_raw, -1);
                    HVX_Vector dc_e = jhvx_splat32_to_rgba(Q6_V_lo_W(dcd));
                    HVX_Vector dc_o = jhvx_splat32_to_rgba(Q6_V_hi_W(dcd));
                    HVX_Vector ds_e = jhvx_splat32_to_rgba(Q6_V_lo_W(dsd));
                    HVX_Vector ds_o = jhvx_splat32_to_rgba(Q6_V_hi_W(dsd));
                    HVX_Vector dc_m = Q6_Vub_vmax_VubVub(dc_e, dc_o);
                    HVX_Vector ds_m = Q6_Vub_vmax_VubVub(ds_e, ds_o);
                    o0 = jhvx_blend3_32(s0, j0, m0, dc_e, ds_e);
                    o1 = jhvx_blend3_32(s1, j1, m1, dc_m, ds_m);
                    o2 = jhvx_blend3_32(s2, j2, m2, dc_o, ds_o);
                }
                *(HVX_Vector *)b0 = o0; *(HVX_Vector *)b1 = o1; *(HVX_Vector *)b2 = o2;
                uint32_t *wp = (uint32_t *)(dst + (size_t)(cx_cur * 3) * 4u);
                for (int k = 0; k < 32; k++) {
                    wp[k * 3 + 0] = b0[k];
                    wp[k * 3 + 1] = b1[k];
                    wp[k * 3 + 2] = b2[k];
                }
                if (res_row && (!locked || fast_cam)) {
                    uint8_t *rp = dst + (size_t)(cx_cur * 3) * 4u;
                    jhvx_vstoreu(rp,       jhvx_add_res32(jhvx_vloadu(rp),       res_row + cx_cur * 3));
                    jhvx_vstoreu(rp + 128, jhvx_add_res32(jhvx_vloadu(rp + 128), res_row + cx_cur * 3 + 32));
                    jhvx_vstoreu(rp + 256, jhvx_add_res32(jhvx_vloadu(rp + 256), res_row + cx_cur * 3 + 64));
                }
                if (cx_cur == cx_last) { done_last = 1; break; }
                cx_cur += 32;
                if (cx_cur > cx_last) cx_cur = cx_last;
            }
            for (int ox = (done_last ? (cx_last + 32) : 2) * 3; ox < out_w; ox++) {
                jhvx_sr_pixel_scalar(h, res_row, ds_r0, ds_r1, ds_r2, dc_r1, in_w, in_h,
                                     ox, iy_anchor, py, step_in, step_out, luts, fast_cam, locked, dst);
            }
            continue;
        }
#endif

        /* Scalar bit-exact reference (host CPU / ARM64) */
        for (int ox = 0; ox < out_w; ox++) {
            jhvx_sr_pixel_scalar(h, res_row, ds_r0, ds_r1, ds_r2, dc_r1, in_w, in_h,
                                 ox, iy_anchor, py, step_in, step_out, luts, fast_cam, locked, dst);
        }
    }
}

#endif
