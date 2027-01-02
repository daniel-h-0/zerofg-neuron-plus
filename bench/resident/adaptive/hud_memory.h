// Cross-pair persistent screen-HUD and thin-letter memory on half-resolution luma.
// Implements ZeroFG 1.4's per-cell edge-stillness accumulation (ba5a38a),
// ambiguous periodic-pattern memory freeze (c7850d9), and per-pixel letter/world
// separation (e3a5c65) natively for Hexagon HVX.
#pragma once
#include "fixed.h"
#include "view.h"
#include "scroll.h"

#ifndef HUD_MEM_ENOUGH
#define HUD_MEM_ENOUGH 40
#endif

namespace zr::adaptive {
struct HudMemory {
    static constexpr int edge_min = 20;
    static constexpr int speed_min = 8;
    static constexpr int enough_q2 = HUD_MEM_ENOUGH;
    // Bit flags in State::hud_active[cy][cx]:
    //   bits 0..3: active 4x4 sub-cells inside this 8x8 cell
    //   bit 4 (0x10): dense / periodic HUD cell (solid translucent panel or minimap grid)
    static constexpr uint8_t dense_flag = 0x10;

    struct Context {
        const Job& job;
        const View& camera;
        const Scroll& scroll;
        bool use_camera;
        bool use_scroll;
        bool any_row[ny];
    };

    static inline int motion_x_tile(const Context& c, int tx, int ty, const View::Rays* rays, int& vy) {
        if (c.use_scroll) {
            vy = c.scroll.dy;
            return c.scroll.dx;
        }
        if (c.use_camera) {
            if (c.camera.translation) {
                vy = View::nearest(c.camera.model.p[1]);
                return View::nearest(c.camera.model.p[0]);
            }
            Move m = c.camera.rounded(*rays, tx * 32 + 16, ty * 32 + 16);
            vy = m.y;
            return m.x;
        }
        Move m = c.job.s->coarse[ty][tx];
        vy = m.y;
        return m.x;
    }

    static void update_tile_row(void* opaque, int ty, int) {
        auto& ctx = *static_cast<Context*>(opaque);
        State& s = *ctx.job.s;
        const Half& ha = s.h[ctx.job.src & 1];
        const Half& hb = s.h[(ctx.job.src + 1) & 1];
        const int cy0 = ty * 4;
        const int cy1 = low(eh, cy0 + 4);
        const View::Rays rays(ctx.camera.model);
        bool row_any = false;

        int tvx[nx], tvy[nx], tspd[nx];
        for (int tx = 0; tx < nx; tx++) {
            int vy = 0;
            int vx = motion_x_tile(ctx, tx, ty, &rays, vy);
            tvx[tx] = vx;
            tvy[tx] = vy;
            tspd[tx] = diff(vx, 0) + diff(vy, 0);
        }

        constexpr int row_pad = (hw + 127) & ~127;
        constexpr int cell_pad = (ew + 31) & ~31;
        alignas(128) uint8_t edge_buf[4][row_pad];
        alignas(128) uint8_t still_buf[4][row_pad];
        alignas(128) uint32_t cell_stood[cell_pad];

        for (int cy = cy0; cy < cy1; cy++) {
            const int hy0 = cy * 4;
            for (int r = 0; r < 4; r++) {
                const int hy = hy0 + r;
                const uint8_t* ra = ha.row(hy);
                const uint8_t* rb = hb.row(hy);
                const uint8_t* ra_u = ha.row(hy - 1);
                const uint8_t* ra_d = ha.row(hy + 1);
                const uint8_t* rb_u = hb.row(hy - 1);
                const uint8_t* rb_d = hb.row(hy + 1);
                uint8_t* eo = edge_buf[r];
                uint8_t* so = still_buf[r];
#ifdef __hexagon__
                // Half::row() is 128-byte aligned with hedge=128 padding on both sides.
                // Use aligned vector loads + 1-byte shifts instead of unaligned load().
                const V min_edge = Q6_V_vsplat_R((edge_min - 1) * 0x01010101);
                const V floor_tol = Q6_V_vsplat_R(0x04040404);
                const V mask3f = Q6_V_vsplat_R(0x3f3f3f3f);
                const V one = Q6_V_vsplat_R(0x01010101);
                const V zero = Q6_V_vzero();
                V a_prev = *reinterpret_cast<const V*>(ra - 128);
                V a_cur = *reinterpret_cast<const V*>(ra);
                V b_prev = *reinterpret_cast<const V*>(rb - 128);
                V b_cur = *reinterpret_cast<const V*>(rb);
                for (int x = 0; x < hw; x += 128) {
                    V a_next = *reinterpret_cast<const V*>(ra + x + 128);
                    V b_next = *reinterpret_cast<const V*>(rb + x + 128);
                    V a_l = Q6_V_vlalign_VVR(a_cur, a_prev, 1);
                    V a_r = Q6_V_valign_VVR(a_next, a_cur, 1);
                    V b_l = Q6_V_vlalign_VVR(b_cur, b_prev, 1);
                    V b_r = Q6_V_valign_VVR(b_next, b_cur, 1);
                    V a_u = *reinterpret_cast<const V*>(ra_u + x);
                    V a_d = *reinterpret_cast<const V*>(ra_d + x);
                    V b_u = *reinterpret_cast<const V*>(rb_u + x);
                    V b_d = *reinterpret_cast<const V*>(rb_d + x);
                    V ea = Q6_Vub_vmax_VubVub(
                        Q6_Vub_vmax_VubVub(Q6_Vub_vabsdiff_VubVub(a_cur, a_l),
                                           Q6_Vub_vabsdiff_VubVub(a_cur, a_r)),
                        Q6_Vub_vmax_VubVub(Q6_Vub_vabsdiff_VubVub(a_cur, a_u),
                                           Q6_Vub_vabsdiff_VubVub(a_cur, a_d)));
                    V eb = Q6_Vub_vmax_VubVub(
                        Q6_Vub_vmax_VubVub(Q6_Vub_vabsdiff_VubVub(b_cur, b_l),
                                           Q6_Vub_vabsdiff_VubVub(b_cur, b_r)),
                        Q6_Vub_vmax_VubVub(Q6_Vub_vabsdiff_VubVub(b_cur, b_u),
                                           Q6_Vub_vabsdiff_VubVub(b_cur, b_d)));
                    V e = Q6_Vub_vmin_VubVub(ea, eb);
                    *reinterpret_cast<V*>(eo + x) = e;
                    V e4 = Q6_V_vand_VV(Q6_Vuh_vlsr_VuhR(e, 2), mask3f);
                    V tol = Q6_Vub_vmax_VubVub(e4, floor_tol);
                    V d = Q6_Vub_vabsdiff_VubVub(a_cur, b_cur);
                    auto ok = Q6_Q_and_QQ(Q6_Q_vcmp_gt_VubVub(e, min_edge),
                                          Q6_Q_not_Q(Q6_Q_vcmp_gt_VubVub(d, tol)));
                    *reinterpret_cast<V*>(so + x) = Q6_V_vmux_QVV(ok, one, zero);
                    a_prev = a_cur; a_cur = a_next;
                    b_prev = b_cur; b_cur = b_next;
                }
#else
                for (int x = 0; x < hw; x++) {
                    int a = ra[x], b = rb[x];
                    int ea = high(high(diff(a, ra[x - 1]), diff(a, ra[x + 1])),
                                  high(diff(a, ra_u[x]), diff(a, ra_d[x])));
                    int eb = high(high(diff(b, rb[x - 1]), diff(b, rb[x + 1])),
                                  high(diff(b, rb_u[x]), diff(b, rb_d[x])));
                    int e = low(ea, eb);
                    eo[x] = uint8_t(e);
                    int tol = high(e >> 2, 4);
                    so[x] = uint8_t((e >= edge_min && diff(a, b) <= tol) ? 1 : 0);
                }
#endif
            }

#ifdef __hexagon__
            for (int cx = 0; cx < ew; cx += 32) {
                V sum = Q6_V_vzero();
                for (int r = 0; r < 4; r++) {
                    V st = *reinterpret_cast<const V*>(still_buf[r] + cx * 4);
                    sum = Q6_Vuw_vrmpyacc_VuwVubRub(sum, st, 0x01010101);
                }
                *reinterpret_cast<V*>(cell_stood + cx) = sum;
            }
#else
            for (int cx = 0; cx < ew; cx++) {
                uint32_t st = 0;
                for (int r = 0; r < 4; r++) {
                    const uint8_t* sp = still_buf[r] + cx * 4;
                    st += sp[0] + sp[1] + sp[2] + sp[3];
                }
                cell_stood[cx] = st;
            }
#endif
            uint8_t* dens_row = s.hud_dens[cy];
            uint8_t* cand_row = s.hud_active[cy];
            for (int cx = 0; cx < ew; cx++) {
                const int stood = int(cell_stood[cx]);
                const int prev = dens_row[cx];

                // Fast exit for ~89% of cells: stood < 2 can never reach n >= 2 or either (stood >= 4).
                if (stood < 2) {
                    if (prev) {
                        const int speed = tspd[cx >> 2];
                        dens_row[cx] = uint8_t(speed < speed_min ? ((prev * 3) >> 2)
                                                                 : (stood ? (prev >> 1) : 0));
                    }
                    cand_row[cx] = 0;
                    continue;
                }

                const int tx = cx >> 2;
                const int speed = tspd[tx];
                int n = stood;
                if (speed >= speed_min) {
                    const int hx0 = cx * 4;
                    const int vx = tvx[tx], vy = tvy[tx];
                    const int sx0 = vx >> 1, sy0 = vy >> 1;
                    const int fx = vx & 1, fy = vy & 1;
                    const int sx = rnd(vx, 2), sy = rnd(vy, 2);
                    // Aperture guard: during a dominant horizontal pan with small vertical wobble
                    // (|sy| <= 4, |sx| >= 3*|sy|), a distant horizontal horizon line matches along (sx, 0)
                    // even if the foreground camera model predicts small vertical tilt.
                    const bool horiz_pan = diff(sx, 0) >= 8 && diff(sy, 0) <= 4 && diff(sx, 0) >= 3 * diff(sy, 0);
                    const int bx0 = hx0 + sx0;
                    const int ax0 = hx0 - sx0 - fx;
                    const bool in_xb_all = unsigned(bx0) < unsigned(hw - 3 - fx);
                    const bool in_xa_all = unsigned(ax0) < unsigned(hw - 3 - fx);
                    n = 0;
                    for (int r = 0; r < 4 && n < 5; r++) {
                        const uint8_t* sp = still_buf[r] + hx0;
                        if (!(sp[0] | sp[1] | sp[2] | sp[3])) continue;
                        const uint8_t* ep = edge_buf[r] + hx0;
                        const int hy = hy0 + r;
                        const int by = hy + sy0;
                        const int ay = hy - sy0 - fy;
                        const bool in_yb = unsigned(by) < unsigned(hh - fy);
                        const bool in_ya = unsigned(ay) < unsigned(hh - fy);
                        const uint8_t* ra = ha.row(hy);
                        const uint8_t* rb = hb.row(hy);
                        const uint8_t* hb0 = in_yb ? hb.row(by) : nullptr;
                        const uint8_t* hb1 = (in_yb && fy) ? hb.row(by + 1) : nullptr;
                        const uint8_t* ha0 = in_ya ? ha.row(ay) : nullptr;
                        const uint8_t* ha1 = (in_ya && fy) ? ha.row(ay + 1) : nullptr;
                        for (int c = 0; c < 4; c++) {
                            if (!sp[c]) continue;
                            const int hx = hx0 + c;
                            const int av = ra[hx], bv = rb[hx];
                            const int mtol = high((int(ep[c]) * 77) >> 8, 6);
                            bool carried = false;
                            const int bx = bx0 + c;
                            if (hb0 && (in_xb_all || unsigned(bx) < unsigned(hw - fx))) {
                                int sb;
                                if (!fx && !fy) sb = hb0[bx];
                                else {
                                    int s0 = fx ? avg(hb0[bx], hb0[bx + 1]) : int(hb0[bx]);
                                    sb = hb1 ? avg(s0, fx ? avg(hb1[bx], hb1[bx + 1]) : int(hb1[bx])) : s0;
                                }
                                if (diff(av, sb) <= mtol) carried = true;
                            }
                            if (!carried) {
                                const int ax = ax0 + c;
                                if (ha0 && (in_xa_all || unsigned(ax) < unsigned(hw - fx))) {
                                    int sa;
                                    if (!fx && !fy) sa = ha0[ax];
                                    else {
                                        int s0 = fx ? avg(ha0[ax], ha0[ax + 1]) : int(ha0[ax]);
                                        sa = ha1 ? avg(s0, fx ? avg(ha1[ax], ha1[ax + 1]) : int(ha1[ax])) : s0;
                                    }
                                    if (diff(bv, sa) <= mtol) carried = true;
                                }
                            }
                            if (horiz_pan && !carried) {
                                int hgrad = high(diff(av, ra[hx - 1]), diff(av, ra[hx + 1]));
                                if (hgrad * 3 < int(ep[c])) {
                                    if ((unsigned(hx + sx) < unsigned(hw) && diff(av, rb[hx + sx]) <= mtol) ||
                                        (unsigned(hx - sx) < unsigned(hw) && diff(bv, ra[hx - sx]) <= mtol))
                                        carried = true;
                                }
                            }
                            if (!carried) {
                                n++;
                                if (n >= 5) break;
                            }
                        }
                    }
                }

                // ZeroFG 1.4 (c7850d9): ambiguous periodic match leaves memory unchanged.
                const bool either = (speed >= speed_min) && (stood >= 4) && (n * 4 <= stood);
                int sum;
                if (either) {
                    sum = prev;
                } else if (speed < speed_min) {
                    sum = (stood >= 3) ? prev : ((prev * 3) >> 2);
                } else if (n < 2) {
                    sum = prev >> 1;
                } else {
                    // Max single-pair addition = 30 (< enough_q2=40): requires >= 2 consecutive pairs,
                    // eliminating cold pair-0 scenery hits while n=3 reaches 42 on pair 2 and n=4+ on pair 1.
                    const int add = low(n, 5) * 6;
                    sum = low(255, ((prev * 3 + 2) >> 2) + add);
                }
                dens_row[cx] = uint8_t(sum);

                const bool hit = (speed >= speed_min) && (n >= 2 || either) && (sum >= enough_q2);
                if (hit) {
                    uint8_t flags;
                    if (either) {
                        flags = uint8_t(0x0f | dense_flag);
                    } else {
                        const int hx0 = cx * 4;
                        uint8_t qmask = 0;
                        for (int r = 0; r < 4; r++) {
                            const uint8_t* sp = still_buf[r] + hx0;
                            if (sp[0] | sp[1]) qmask |= uint8_t(1u << (r & 2));
                            if (sp[2] | sp[3]) qmask |= uint8_t(1u << ((r & 2) + 1));
                        }
                        flags = uint8_t(qmask | (stood >= 10 ? dense_flag : 0));
                    }
                    cand_row[cx] = flags;
                    row_any = true;
                } else {
                    cand_row[cx] = 0;
                }
            }
        }
        ctx.any_row[ty] = row_any;
    }

    template<class Run>
    static int update(const Job& job, const View& camera, const Scroll& scroll, bool& active_out, Run run) {
        active_out = false;
        State& s = *job.s;
        if (!job.src || job.src != s.hud_next) {
            memset(s.hud_dens, 0, sizeof(s.hud_dens));
        }
        s.hud_next = job.src + 1;

        Context ctx{job, camera, scroll,
                    camera.valid && camera.guide,
                    scroll.active, {}};
        int rc = run(update_tile_row, &ctx, ny);
        if (rc) return rc;

        bool any_cand = false;
        for (int ty = 0; ty < ny; ty++) any_cand |= ctx.any_row[ty];
        if (!any_cand) {
            memset(s.hud_tile, 0, sizeof(s.hud_tile));
            return 0;
        }

        // 3x3 neighbor support filter (in-place using 2-row rolling copy, zero large stack buffer).
        bool any = false;
        uint8_t prev_raw[ew]{}, cur_raw[ew]{};
        for (int cy = 0; cy < eh; cy++) {
            const int ty = cy >> 2;
            uint8_t* act = s.hud_active[cy];
            memcpy(cur_raw, act, ew);
            if (!ctx.any_row[ty]) {
                memcpy(prev_raw, cur_raw, ew);
                continue;
            }
            for (int cx = 0; cx < ew; cx++) {
                uint8_t qm = cur_raw[cx];
                if (!qm) continue;
                bool supported = false;
                for (int dy = -1; dy <= 1 && !supported; dy++) {
                    int ny_c = cy + dy;
                    if (unsigned(ny_c) >= unsigned(eh)) continue;
                    const uint8_t* rrow = (dy == -1) ? prev_raw : (dy == 0) ? cur_raw : s.hud_active[ny_c];
                    for (int dx = -1; dx <= 1; dx++) {
                        if (!dx && !dy) continue;
                        int nx_c = cx + dx;
                        if (unsigned(nx_c) >= unsigned(ew)) continue;
                        if (rrow[nx_c]) {
                            supported = true;
                            break;
                        }
                    }
                }
                act[cx] = supported ? qm : 0;
                if (supported) any = true;
            }
            memcpy(prev_raw, cur_raw, ew);
        }

        // Build per-tile quick-skip mask (bit 0 = this tile has HUD, bit 1 = 3x3 neighborhood has HUD).
        memset(s.hud_tile, 0, sizeof(s.hud_tile));
        if (!any) return 0;
        for (int ty = 0; ty < ny; ty++) {
            if (!ctx.any_row[ty]) continue;
            const int cy0 = ty * 4, cy1 = low(eh, cy0 + 4);
            for (int cy = cy0; cy < cy1; cy++) {
                const uint8_t* act = s.hud_active[cy];
                for (int cx = 0; cx < ew; cx++) {
                    if (act[cx]) s.hud_tile[ty][cx >> 2] |= 1;
                }
            }
        }
        for (int ty = 0; ty < ny; ty++) {
            for (int tx = 0; tx < nx; tx++) {
                if (!(s.hud_tile[ty][tx] & 1)) continue;
                for (int dy = -1; dy <= 1; dy++) {
                    int r = ty + dy;
                    if (unsigned(r) >= unsigned(ny)) continue;
                    for (int dx = -1; dx <= 1; dx++) {
                        int c = tx + dx;
                        if (unsigned(c) >= unsigned(nx)) continue;
                        s.hud_tile[r][c] |= 2;
                    }
                }
            }
        }
        active_out = true;
        return 0;
    }

    static inline bool has_cell(const State& s, int x, int y) {
        if (unsigned(x) >= unsigned(W) || unsigned(y) >= unsigned(H)) return false;
        uint8_t m = s.hud_active[y >> 3][x >> 3];
        if (!m) return false;
        int bit = ((x >> 2) & 1) + 2 * ((y >> 2) & 1);
        return (m >> bit) & 1;
    }
    static inline bool near_tile(const State& s, int x, int y) {
        return (s.hud_tile[bound(y, H - 1) >> 5][bound(x, W - 1) >> 5] & 2) != 0;
    }

    // Per-pixel HVX-vectorized screen HUD restoration.
    // Runs ONLY on tiles with hud_tile[row][tile] & 1 (zero cycles on clean tiles).
    //   - Dense cells (0x10: translucent minimap/panel): restore if gap < 150 and 2*dist > gap + 46.
    //   - Sparse cells (thin 1-2px letters): restore ONLY if gap <= 36 (opaque/AA stroke) OR
    //     (gap < 120 && pixel stands out from its 4 full-res neighbors by >= 2*gap), preserving
    //     moving background pixels right beside thin strokes!
    template<int Count>
    static void paint_tile(const Job& j, int tx, int row) {
        const State& s = *j.s;
        if (!(s.hud_tile[row][tx] & 1)) return;
        const int x0 = tx * 32;
        const int y_global0 = row * 32;
        const int y_global1 = low(H, y_global0 + 32);
        const int cy0 = row * 4;
        const int cy1 = low(eh, cy0 + 4);
        const int cx0 = tx * 4;

        for (int cy = cy0; cy < cy1; cy++) {
            uint8_t m0 = s.hud_active[cy][cx0];
            uint8_t m1 = s.hud_active[cy][cx0 + 1];
            uint8_t m2 = s.hud_active[cy][cx0 + 2];
            uint8_t m3 = s.hud_active[cy][cx0 + 3];
            if (!(m0 | m1 | m2 | m3)) continue;
            const uint8_t cm[4] = {m0, m1, m2, m3};
            for (int half_y = 0; half_y < 2; half_y++) {
                const int gy0 = cy * 8 + half_y * 4;
                if (gy0 >= y_global1) break;
                const int gy1 = low(y_global1, gy0 + 4);
                uint32_t active_mask = 0, dense_mask = 0;
                for (int q = 0; q < 4; q++) {
                    if (!cm[q]) continue;
                    const bool is_dense = (cm[q] & dense_flag) != 0;
                    if (cm[q] & (1u << (2 * half_y))) {
                        active_mask |= 0x0fu << (q * 8);
                        if (is_dense) dense_mask |= 0x0fu << (q * 8);
                    }
                    if (cm[q] & (1u << (2 * half_y + 1))) {
                        active_mask |= 0xf0u << (q * 8);
                        if (is_dense) dense_mask |= 0xf0u << (q * 8);
                    }
                }
                if (!active_mask) continue;

                for (int gy = gy0; gy < gy1; gy++) {
                    const int ly = gy - j.first_row;
                    const int at = ly * pitch + x0 * 4;
#ifdef __hexagon__
                    V a = *reinterpret_cast<const V*>(j.a + at);
                    V b = *reinterpret_cast<const V*>(j.b + at);
                    V gap = sad(a, b);
                    auto in_act = Foreground::mask_pred(active_mask);
                    auto in_dense = Foreground::mask_pred(dense_mask);
                    // Dense cells: gap < 150. Sparse cells: gap <= 36, or translucent stroke (gap < 120 && local_edge >= 2*gap).
                    auto ok_dense = Q6_Q_and_QQ(in_dense, Q6_Q_vcmp_gt_VwVw(Q6_V_vsplat_R(150), gap));
                    auto ok_opaque = Q6_Q_vcmp_gt_VwVw(Q6_V_vsplat_R(37), gap);
                    auto ok_sparse = ok_opaque;
                    if (active_mask & ~dense_mask) {
                        // Compute horizontal + vertical local contrast in A and B (4-neighbor max SAD).
                        V al = (x0 > 0) ? load(j.a + at - 4)
                                        : Q6_V_vmux_QVV(Q6_Q_vsetq_R(4), a, Q6_V_vlalign_VVR(a, a, 4));
                        V ar = (x0 + 32 < W) ? load(j.a + at + 4)
                                             : Q6_V_vmux_QVV(Q6_Q_vsetq_R(124), Q6_V_valign_VVR(a, a, 4), a);
                        V bl = (x0 > 0) ? load(j.b + at - 4)
                                        : Q6_V_vmux_QVV(Q6_Q_vsetq_R(4), b, Q6_V_vlalign_VVR(b, b, 4));
                        V br = (x0 + 32 < W) ? load(j.b + at + 4)
                                             : Q6_V_vmux_QVV(Q6_Q_vsetq_R(124), Q6_V_valign_VVR(b, b, 4), b);
                        V ca = Q6_Vw_vmax_VwVw(sad(a, al), sad(a, ar));
                        V cb = Q6_Vw_vmax_VwVw(sad(b, bl), sad(b, br));
                        if (ly > 0) {
                            ca = Q6_Vw_vmax_VwVw(ca, sad(a, *reinterpret_cast<const V*>(j.a + at - pitch)));
                            cb = Q6_Vw_vmax_VwVw(cb, sad(b, *reinterpret_cast<const V*>(j.b + at - pitch)));
                        }
                        if (gy + 1 < H && ly + 1 < Project::window_rows) {
                            ca = Q6_Vw_vmax_VwVw(ca, sad(a, *reinterpret_cast<const V*>(j.a + at + pitch)));
                            cb = Q6_Vw_vmax_VwVw(cb, sad(b, *reinterpret_cast<const V*>(j.b + at + pitch)));
                        }
                        V edge_px = Q6_Vw_vmin_VwVw(ca, cb);
                        V two_gap = add(gap, gap);
                        auto trans_stroke = Q6_Q_and_QQ(
                            Q6_Q_vcmp_gt_VwVw(Q6_V_vsplat_R(120), gap),
                            Q6_Q_and_QQ(Q6_Q_vcmp_gt_VwVw(edge_px, Q6_V_vsplat_R(80)),
                                        Q6_Q_not_Q(Q6_Q_vcmp_gt_VwVw(two_gap, edge_px))));
                        ok_sparse = Q6_Q_or_QQ(ok_opaque, trans_stroke);
                    }
                    auto close = Q6_Q_and_QQ(in_act, Q6_Q_or_QQ(ok_dense, ok_sparse));
                    V limit = add(gap, Q6_V_vsplat_R(46));
                    for (int k = 0; k < Count; k++) {
                        V* output = reinterpret_cast<V*>(j.output(k) + at);
                        V v = *output;
                        V still = lerp(a, b, phase(j, Count, k));
                        V dist = sad(v, still);
                        auto far = Q6_Q_vcmp_gt_VwVw(add(dist, dist), limit);
                        *output = Q6_V_vmux_QVV(Q6_Q_and_QQ(close, far), still, v);
                    }
#else
                    const bool any_sparse = (active_mask & ~dense_mask) != 0;
                    for (int i = 0; i < 32; i++) {
                        if (!((active_mask >> i) & 1u)) continue;
                        const int p = at + 4 * i;
                        int gap = 0;
                        for (int c = 0; c < 4; c++) gap += diff(j.a[p + c], j.b[p + c]);
                        const bool is_dense = ((dense_mask >> i) & 1u) != 0;
                        bool close = false;
                        if (is_dense) {
                            close = gap < 150;
                        } else if (gap <= 36) {
                            close = true;
                        } else if (any_sparse && gap < 120) {
                            auto sad4 = [](const uint8_t* u, const uint8_t* v) {
                                return diff(u[0],v[0]) + diff(u[1],v[1]) + diff(u[2],v[2]) + diff(u[3],v[3]);
                            };
                            const int gx = x0 + i;
                            int ca = 0, cb = 0;
                            if (gx > 0) { ca = high(ca, sad4(j.a+p, j.a+p-4)); cb = high(cb, sad4(j.b+p, j.b+p-4)); }
                            if (gx + 1 < W) { ca = high(ca, sad4(j.a+p, j.a+p+4)); cb = high(cb, sad4(j.b+p, j.b+p+4)); }
                            if (ly > 0) { ca = high(ca, sad4(j.a+p, j.a+p-pitch)); cb = high(cb, sad4(j.b+p, j.b+p-pitch)); }
                            if (gy + 1 < H && ly + 1 < Project::window_rows) {
                                ca = high(ca, sad4(j.a+p, j.a+p+pitch));
                                cb = high(cb, sad4(j.b+p, j.b+p+pitch));
                            }
                            int edge_px = low(ca, cb);
                            close = edge_px > 80 && edge_px >= 2 * gap;
                        }
                        if (!close) continue;
                        for (int k = 0; k < Count; k++) {
                            uint8_t* out = j.output(k) + p;
                            uint8_t still[4];
                            int dist = 0;
                            for (int c = 0; c < 4; c++) {
                                still[c] = lerp(j.a[p + c], j.b[p + c], phase(j, Count, k));
                                dist += diff(still[c], out[c]);
                            }
                            if (2 * dist > gap + 46) memcpy(out, still, 4);
                        }
                    }
#endif
                }
            }
        }
    }

    static void paint(const Job& j, int count, int k) {
        const int i0 = (k % (nx / group)) * group;
        const int row = k / (nx / group);
        for (int t = 0; t < group; t++) {
            if (count == 1) paint_tile<1>(j, i0 + t, row);
            else if (count == 2) paint_tile<2>(j, i0 + t, row);
            else paint_tile<3>(j, i0 + t, row);
        }
    }
};
} // namespace zr::adaptive
