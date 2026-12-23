/*
 * jitter_neuron_bridge.h — 100% Vectorized Hexagon v73 HVX Jitter-Aware Neuron+ Motion Bridge.
 *
 * Pure integer (1/16-px exact, matching both jitter_shm.h and motion_pair.h ZSM1!).
 * Solves the two core interactions between RGSS4 sub-pixel jitter and Neuron+ FG:
 *   1. At rest: raw consecutive frames (A, B) differ by dJ = j_B - j_A (exact 1/16-px).
 *      Testing BOTH mv=(0,0) (HUD) and mv=dJ (static 3D) over 32x32 ZSM1 blocks using
 *      128-byte HVX SIMD (`Q6_Vuw_vrmpy_VubRub(Q6_Vub_vabsdiff_VubVub(...), 0x00010101)`)
 *      separates HUD from static-3D cleanly, zeroes true rest velocity, and tells Neuron+
 *      to emit the resolved Jitter-SR image for intermediate phases!
 *   2. In motion: subtracts dJ from raw optical flow mv_raw to recover exact de-jittered
 *      velocity v_true and algebraically de-jittered warp coordinates (p_A, p_B).
 */
#ifndef THOR_JITTER_NEURON_BRIDGE_H
#define THOR_JITTER_NEURON_BRIDGE_H

#include <stdint.h>
#include <string.h>
#include "hvx_jitter_core.h"

struct jhvx_bridge_stats {
    uint32_t hud_blocks;
    uint32_t rest3d_blocks;
    uint32_t move3d_blocks;
    uint32_t flat_blocks;
    uint32_t sum_sad_zero;
    uint32_t sum_sad_jit;
    uint32_t zsm1_flags;
};

static inline void jhvx_sample_q16(const uint8_t *img, int w, int h, int x, int y,
                                   int dx16, int dy16, uint8_t out_rgb[3]) {
    int qx = (x << 4) + dx16, qy = (y << 4) + dy16;
    int bx = jhvx_floor_div16(qx), by = jhvx_floor_div16(qy);
    int fx = qx - (bx << 4), fy = qy - (by << 4);
    int ix = 16 - fx, iy = 16 - fy;
    int w00 = ix * iy, w01 = fx * iy, w10 = ix * fy, w11 = fx * fy;
    int x0 = jhvx_clampi(bx, 0, w - 1), x1 = jhvx_clampi(bx + 1, 0, w - 1);
    int y0 = jhvx_clampi(by, 0, h - 1), y1 = jhvx_clampi(by + 1, 0, h - 1);
    const uint8_t *p00 = img + ((size_t)y0 * (size_t)w + (size_t)x0) * 4u;
    const uint8_t *p01 = img + ((size_t)y0 * (size_t)w + (size_t)x1) * 4u;
    const uint8_t *p10 = img + ((size_t)y1 * (size_t)w + (size_t)x0) * 4u;
    const uint8_t *p11 = img + ((size_t)y1 * (size_t)w + (size_t)x1) * 4u;
    out_rgb[0] = (uint8_t)((p00[0] * w00 + p01[0] * w01 + p10[0] * w10 + p11[0] * w11 + 128) >> 8);
    out_rgb[1] = (uint8_t)((p00[1] * w00 + p01[1] * w01 + p10[1] * w10 + p11[1] * w11 + 128) >> 8);
    out_rgb[2] = (uint8_t)((p00[2] * w00 + p01[2] * w01 + p10[2] * w10 + p11[2] * w11 + 128) >> 8);
}

static inline void jhvx_dejit_warp_q16(int raw_dx16, int raw_dy16,
                                       int ja_x16, int ja_y16, int jb_x16, int jb_y16,
                                       int alpha_q8,
                                       int *v_true_x16, int *v_true_y16,
                                       int *warp_a_dx16, int *warp_a_dy16,
                                       int *warp_b_dx16, int *warp_b_dy16) {
    int vx = raw_dx16 - (ja_x16 - jb_x16);
    int vy = raw_dy16 - (ja_y16 - jb_y16);
    *v_true_x16 = vx;
    *v_true_y16 = vy;
    *warp_a_dx16 = ja_x16 + ((alpha_q8 * vx + 128) >> 8);
    *warp_a_dy16 = ja_y16 + ((alpha_q8 * vy + 128) >> 8);
    *warp_b_dx16 = jb_x16 - (((256 - alpha_q8) * vx + 128) >> 8);
    *warp_b_dy16 = jb_y16 - (((256 - alpha_q8) * vy + 128) >> 8);
}

#ifdef __hexagon__
static inline uint32_t jhvx_hsum32_u32(HVX_Vector v) {
    v = Q6_Vw_vadd_VwVw(v, Q6_V_vror_VR(v, 64));
    v = Q6_Vw_vadd_VwVw(v, Q6_V_vror_VR(v, 32));
    v = Q6_Vw_vadd_VwVw(v, Q6_V_vror_VR(v, 16));
    v = Q6_Vw_vadd_VwVw(v, Q6_V_vror_VR(v, 8));
    v = Q6_Vw_vadd_VwVw(v, Q6_V_vror_VR(v, 4));
    uint32_t out[32] __attribute__((aligned(128)));
    *(HVX_Vector *)out = v;
    return out[0];
}
#endif

static inline void jhvx_bridge_rows(const uint8_t *frame_a, const uint8_t *frame_b,
                                    int w, int h,
                                    int ja_x16, int ja_y16, int jb_x16, int jb_y16,
                                    int by0, int by1,
                                    struct jhvx_zsm1_record *zsm1,
                                    struct jhvx_bridge_stats *st) {
    memset(st, 0, sizeof(*st));
    const int cols = (w + 31) / 32;
    const int rows = (h + 31) / 32;
    const int use_cols = cols < JHVX_ZSM1_COLS ? cols : JHVX_ZSM1_COLS;
    const int use_rows = rows < JHVX_ZSM1_ROWS ? rows : JHVX_ZSM1_ROWS;
    if (by1 > use_rows) by1 = use_rows;

    const int djx = jb_x16 - ja_x16;
    const int djy = jb_y16 - ja_y16;
    const int dbx = jhvx_floor_div16(djx), dby = jhvx_floor_div16(djy);
    uint8_t djw[4];
    jhvx_bilin_q8(djx - (dbx << 4), djy - (dby << 4), djw);

    for (int by = by0; by < by1; by++) {
        int y_start = by * 32;
        int y_end = y_start + 32;
        if (y_end > h - 1) y_end = h - 1;
        if (y_start < 1) y_start = 1;

        for (int bx = 0; bx < use_cols; bx++) {
            int x_start = bx * 32;
            uint32_t sad0 = 0, sadj = 0, grad = 0, n = 0;

#ifdef __hexagon__
            /* Full 32-pixel-wide HVX SIMD across the entire 32x32 block (stride-2 rows = 16 HVX ops/block!) */
            if (x_start >= 2 && x_start + 34 <= w) {
                HVX_Vector v_s0 = Q6_V_vzero();
                HVX_Vector v_sj = Q6_V_vzero();
                HVX_Vector v_gr = Q6_V_vzero();
                for (int y = y_start; y < y_end; y += 2) {
                    const uint8_t *pa  = frame_a + ((size_t)y * (size_t)w + (size_t)x_start) * 4u;
                    const uint8_t *pb0 = frame_b + ((size_t)y * (size_t)w + (size_t)x_start) * 4u;
                    HVX_Vector va  = jhvx_vloadu(pa);
                    HVX_Vector vb0 = jhvx_vloadu(pb0);
                    HVX_Vector vbj = jhvx_eval_bilin32(frame_b, w, h, x_start + dbx, y + dby, djw);
                    HVX_Vector val = jhvx_vloadu(pa - 4);
                    HVX_Vector var = jhvx_vloadu(pa + 4);
                    v_s0 = Q6_Vw_vadd_VwVw(v_s0, Q6_Vuw_vrmpy_VubRub(Q6_Vub_vabsdiff_VubVub(va, vb0), 0x00010101u));
                    v_sj = Q6_Vw_vadd_VwVw(v_sj, Q6_Vuw_vrmpy_VubRub(Q6_Vub_vabsdiff_VubVub(va, vbj), 0x00010101u));
                    v_gr = Q6_Vw_vadd_VwVw(v_gr, Q6_Vuw_vrmpy_VubRub(Q6_Vub_vabsdiff_VubVub(val, var), 0x00000100u));
                    n += 32;
                }
                sad0 = jhvx_hsum32_u32(v_s0);
                sadj = jhvx_hsum32_u32(v_sj);
                grad = jhvx_hsum32_u32(v_gr);
            } else
#endif
            {
                int x_end = x_start + 32;
                if (x_end > w - 1) x_end = w - 1;
                if (x_start < 1) x_start = 1;
                for (int y = y_start; y < y_end; y += 2) {
                    const uint8_t *ra = frame_a + (size_t)y * (size_t)w * 4u;
                    const uint8_t *rb = frame_b + (size_t)y * (size_t)w * 4u;
                    for (int x = x_start; x < x_end; x += 2) {
                        const uint8_t *pa = ra + (size_t)x * 4u;
                        const uint8_t *pb0 = rb + (size_t)x * 4u;
                        uint8_t pbj[3];
                        jhvx_sample_q16(frame_b, w, h, x, y, djx, djy, pbj);
                        int gx = (int)pa[5] - (int)pa[-3]; if (gx < 0) gx = -gx;
                        grad += (uint32_t)gx;
                        for (int c = 0; c < 3; c++) {
                            int d0 = (int)pa[c] - (int)pb0[c]; if (d0 < 0) d0 = -d0;
                            int dj = (int)pa[c] - (int)pbj[c]; if (dj < 0) dj = -dj;
                            sad0 += (uint32_t)d0;
                            sadj += (uint32_t)dj;
                        }
                        n++;
                    }
                }
            }
            if (!n) n = 1;
            uint32_t m_grad = grad / n;
            uint32_t m_sad0 = (sad0 * 100u) / (n * 3u);
            uint32_t m_sadj = (sadj * 100u) / (n * 3u);

            struct jhvx_zsm1_sample *smp = &zsm1->grid[by][bx];
            smp->camera_x = 0; smp->camera_y = 0;

            if (m_grad < 4u && m_sad0 < 200u && m_sadj < 200u) {
                st->flat_blocks++;
                smp->dx = 0; smp->dy = 0;
            } else {
                st->sum_sad_zero += m_sad0;
                st->sum_sad_jit  += m_sadj;
                uint32_t rest_thr = 350u + m_grad * 12u;
                if (m_sad0 <= 120u && (m_sad0 * 5u < m_sadj * 4u)) {
                    st->hud_blocks++;
                    smp->dx = 0; smp->dy = 0;
                } else if (m_sadj <= rest_thr && m_sadj <= m_sad0 + 60u) {
                    st->rest3d_blocks++;
                    smp->dx = 0; smp->dy = 0;
                } else {
                    st->move3d_blocks++;
                    smp->dx = (int16_t)(smp->dx + djx);
                    smp->dy = (int16_t)(smp->dy + djy);
                }
            }
        }
    }
}

#endif
