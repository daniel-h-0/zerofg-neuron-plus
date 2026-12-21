// Detect near-stationary 3D foreground objects (e.g. first-person viewmodels,
// held weapons, hands) over a moving camera background, and render them with
// pixel-exact silhouettes and disocclusion instead of 32x32 tile seams.
#pragma once
#include "fixed.h"
namespace zr::adaptive {

struct Foreground {
    static constexpr int jobs = 4;
    static constexpr int max_labels = 1024;
    static constexpr int max_comps = 8;
    static constexpr int min_cells = 6;
    static constexpr int min_seeds = 3;

    bool active;
    // Eighth-res (8x8 px) mask:
    //   0 = background
    //   1 = 8px border band outside silhouette (pixel-exact check / disocclusion border)
    //   2 = 8px core rim along silhouette (pixel-exact check / Held disocclusion)
    //   3 = eroded core interior (unconditional fg / Held disocclusion)
    uint8_t mask[eh][ew];
    uint8_t tile_fg[ny][nx];
    uint8_t tile_halo[ny][nx];
    int16_t vx16[ny][nx];
    int16_t vy16[ny][nx];

    // Compact scratch buffers live inside Plans (never on the DSP worker stack).
    union {
        struct {
            uint8_t a[eh][ew];
            uint8_t b[eh][ew];
        } s;
        uint16_t labels[eh][ew];
    } u;
    uint8_t comp[eh][ew];
    int fwd_x[ny + 1][nx + 1], fwd_y[ny + 1][nx + 1];
    int bwd_x[ny + 1][nx + 1], bwd_y[ny + 1][nx + 1];
    uint16_t uf_parent[max_labels];
    uint32_t uf_size[max_labels];
    uint32_t uf_seeds[max_labels];
    uint8_t uf_keep[max_labels];

    static int samp_e(const Eighth& e, int x16, int y16) {
        int x = x16 >> 4, y = y16 >> 4;
        int fx = x16 & 15, fy = y16 & 15;
        if (x < 0) { x = 0; fx = 0; }
        else if (x >= ew - 1) { x = ew - 2; fx = 15; }
        if (y < 0) { y = 0; fy = 0; }
        else if (y >= eh - 1) { y = eh - 2; fy = 15; }
        const uint8_t* r0 = e.row(y);
        const uint8_t* r1 = e.row(y + 1);
        int top = r0[x] * (16 - fx) + r0[x + 1] * fx;
        int bot = r1[x] * (16 - fx) + r1[x + 1] * fx;
        return (top * (16 - fy) + bot * fy + 128) >> 8;
    }

    static int samp_q(const Grid& g, int x16, int y16) {
        int x = x16 >> 4, y = y16 >> 4;
        int fx = x16 & 15, fy = y16 & 15;
        if (x < 0) { x = 0; fx = 0; }
        else if (x >= qw - 1) { x = qw - 2; fx = 15; }
        if (y < 0) { y = 0; fy = 0; }
        else if (y >= qh - 1) { y = qh - 2; fy = 15; }
        const uint8_t* r0 = g.row(y);
        const uint8_t* r1 = g.row(y + 1);
        int top = r0[x] * (16 - fx) + r0[x + 1] * fx;
        int bot = r1[x] * (16 - fx) + r1[x + 1] * fx;
        return (top * (16 - fy) + bot * fy + 128) >> 8;
    }

    uint8_t at_quarter(int uq, int vq) const {
        if (!active || unsigned(uq) >= qw || unsigned(vq) >= qh) return 0;
        return mask[vq >> 1][uq >> 1];
    }

    fixed::Overlay::Coverage region(int x, int y) const {
        if (!active || unsigned(x) >= W || unsigned(y) >= H) return fixed::Overlay::Empty;
        uint8_t m = mask[y >> 3][x >> 3];
        if (m >= 2) return fixed::Overlay::Held;
        return m ? fixed::Overlay::Nearby : fixed::Overlay::Empty;
    }

    bool near_tile(int tx, int ty) const {
        if (!active) return false;
        for (int r = high(0, ty - 1); r <= low(ny - 1, ty + 1); r++)
            for (int c = high(0, tx - 1); c <= low(nx - 1, tx + 1); c++)
                if (tile_fg[r][c]) return true;
        return false;
    }

    uint16_t uf_find(uint16_t x) {
        while (uf_parent[x] != x) {
            uf_parent[x] = uf_parent[uf_parent[x]];
            x = uf_parent[x];
        }
        return x;
    }

    void uf_union(uint16_t a, uint16_t b) {
        a = uf_find(a);
        b = uf_find(b);
        if (a == b) return;
        if (a > b) { uint16_t t = a; a = b; b = t; }
        uf_parent[b] = a;
        uf_size[a] += uf_size[b];
        uf_seeds[a] += uf_seeds[b];
    }

    struct BandCtx {
        Foreground* self;
        const Job* job;
        const Eighth* levels;
        int counts[jobs];
    };

    static void scan_band(void* opaque, int index, int) {
        auto& ctx = *static_cast<BandCtx*>(opaque);
        auto& f = *ctx.self;
        const auto& j = *ctx.job;
        const auto& ea = ctx.levels[j.src & 1];
        const auto& eb = ctx.levels[(j.src + 1) & 1];
        int v0 = (index * eh) / jobs;
        int v1 = ((index + 1) * eh) / jobs;
        for (int v = v0; v < v1; v++) {
            int ty = v >> 2, fy = v & 3;
            const uint8_t* ra = ea.row(v);
            const uint8_t* ra_up = ea.row(v > 0 ? v - 1 : 0);
            const uint8_t* ra_dn = ea.row(v + 1 < eh ? v + 1 : eh - 1);
            const uint8_t* rb = eb.row(v);
            const uint8_t* rb_up = eb.row(v > 0 ? v - 1 : 0);
            const uint8_t* rb_dn = eb.row(v + 1 < eh ? v + 1 : eh - 1);
            for (int tx = 0; tx < nx; tx++) {
                // Tile-corner vertical interpolation once per tile column
                int fxl = (f.fwd_x[ty][tx] * (4 - fy) + f.fwd_x[ty + 1][tx] * fy + 2) >> 2;
                int fxr = (f.fwd_x[ty][tx + 1] * (4 - fy) + f.fwd_x[ty + 1][tx + 1] * fy + 2) >> 2;
                int fyl = (f.fwd_y[ty][tx] * (4 - fy) + f.fwd_y[ty + 1][tx] * fy + 2) >> 2;
                int fyr = (f.fwd_y[ty][tx + 1] * (4 - fy) + f.fwd_y[ty + 1][tx + 1] * fy + 2) >> 2;
                int bxl = (f.bwd_x[ty][tx] * (4 - fy) + f.bwd_x[ty + 1][tx] * fy + 2) >> 2;
                int bxr = (f.bwd_x[ty][tx + 1] * (4 - fy) + f.bwd_x[ty + 1][tx + 1] * fy + 2) >> 2;
                int byl = (f.bwd_y[ty][tx] * (4 - fy) + f.bwd_y[ty + 1][tx] * fy + 2) >> 2;
                int byr = (f.bwd_y[ty][tx + 1] * (4 - fy) + f.bwd_y[ty + 1][tx + 1] * fy + 2) >> 2;
                int u0 = tx * 4, u1 = low(ew, u0 + 4);
                for (int u = u0; u < u1; u++) {
                    int fx = u - u0;
                    int dfx = (fxl * (4 - fx) + fxr * fx + 2) >> 2;
                    int dfy = (fyl * (4 - fx) + fyr * fx + 2) >> 2;
                    int dbx = (bxl * (4 - fx) + bxr * fx + 2) >> 2;
                    int dby = (byl * (4 - fx) + byr * fx + 2) >> 2;
                    int s = (diff(dfx, 0) + diff(dfy, 0)) >> 1; // approx full-res |dx|+|dy|

                    int fu = u * 16 + dfx, fv = v * 16 + dfy;
                    int bu = u * 16 + dbx, bv = v * 16 + dby;
                    bool ok_f = fu >= 16 && fu <= (ew - 2) * 16 && fv >= 16 && fv <= (eh - 2) * 16;
                    bool ok_b = bu >= 16 && bu <= (ew - 2) * 16 && bv >= 16 && bv <= (eh - 2) * 16;
                    int a0 = ra[u], b0 = rb[u];
                    int ef = ok_f ? diff(a0, samp_e(eb, fu, fv)) : 255;
                    int eb_err = ok_b ? diff(b0, samp_e(ea, bu, bv)) : 255;
                    int ec = (ok_f && ok_b) ? low(ef, eb_err) : ok_f ? ef : ok_b ? eb_err : 0;
                    f.u.s.a[v][u] = uint8_t(ec);

                    int en = diff(a0, b0);
                    if (s >= 6) {
                        int ul = u > 0 ? u - 1 : 0;
                        int ur = u + 1 < ew ? u + 1 : ew - 1;
                        int bl = rb[ul], br = rb[ur], bu0 = rb_up[u], bd0 = rb_dn[u];
                        int al = ra[ul], ar = ra[ur], au0 = ra_up[u], ad0 = ra_dn[u];
                        en = low(en, diff(a0, (3 * b0 + bl + 2) >> 2));
                        en = low(en, diff(a0, (3 * b0 + br + 2) >> 2));
                        en = low(en, diff(a0, (3 * b0 + bu0 + 2) >> 2));
                        en = low(en, diff(a0, (3 * b0 + bd0 + 2) >> 2));
                        en = low(en, diff(b0, (3 * a0 + al + 2) >> 2));
                        en = low(en, diff(b0, (3 * a0 + ar + 2) >> 2));
                        en = low(en, diff(b0, (3 * a0 + au0 + 2) >> 2));
                        en = low(en, diff(b0, (3 * a0 + ad0 + 2) >> 2));
                        if (s >= 10) {
                            en = low(en, diff(a0, (b0 + bl + 1) >> 1));
                            en = low(en, diff(a0, (b0 + br + 1) >> 1));
                            en = low(en, diff(a0, (b0 + bu0 + 1) >> 1));
                            en = low(en, diff(a0, (b0 + bd0 + 1) >> 1));
                        }
                    }
                    f.u.s.b[v][u] = uint8_t(low(127, en) | (s >= 7 ? 128 : 0));
                }
            }
        }
    }

    static void seed_band(void* opaque, int index, int) {
        auto& ctx = *static_cast<BandCtx*>(opaque);
        auto& f = *ctx.self;
        int v0 = (index * eh) / jobs;
        int v1 = ((index + 1) * eh) / jobs;
        int cnt = 0;
        auto good_cell = [&](int vy, int vx) {
            uint8_t b = f.u.s.b[vy][vx];
            if (!(b & 128)) return false;
            int en = b & 127;
            int ec = f.u.s.a[vy][vx];
            return ec >= 9 && en <= 10 && en * 2 + 5 < ec;
        };
        for (int v = v0; v < v1; v++) {
            memset(f.mask[v], 0, ew);
            if (v == 0 || v == eh - 1) continue;
            for (int u = 1; u < ew - 1; u++) {
                if (!good_cell(v, u)) continue;
                int n = int(good_cell(v, u - 1)) + int(good_cell(v, u + 1))
                      + int(good_cell(v - 1, u)) + int(good_cell(v + 1, u))
                      + int(good_cell(v - 1, u - 1)) + int(good_cell(v - 1, u + 1))
                      + int(good_cell(v + 1, u - 1)) + int(good_cell(v + 1, u + 1));
                if (n >= 2) {
                    f.mask[v][u] = 1;
                    cnt++;
                }
            }
        }
        ctx.counts[index] = cnt;
    }

    static void grow_band(void* opaque, int index, int) {
        auto& ctx = *static_cast<BandCtx*>(opaque);
        auto& f = *ctx.self;
        int v0 = (index * eh) / jobs;
        int v1 = ((index + 1) * eh) / jobs;
        for (int v = v0; v < v1; v++) {
            memcpy(f.comp[v], f.mask[v], ew);
            if (v == 0 || v == eh - 1) continue;
            const uint8_t* m0 = f.mask[v - 1];
            const uint8_t* m1 = f.mask[v];
            const uint8_t* m2 = f.mask[v + 1];
            for (int u = 1; u < ew - 1; u++) {
                if (m1[u]) continue;
                uint8_t b = f.u.s.b[v][u];
                if (!(b & 128)) continue;
                int en = b & 127;
                int ec = f.u.s.a[v][u];
                if (ec < 6 || en > 6 || en * 2 + 3 >= ec) continue;
                if (m0[u - 1] | m0[u] | m0[u + 1] | m1[u - 1] | m1[u + 1] | m2[u - 1] | m2[u] | m2[u + 1]) {
                    f.comp[v][u] = 1;
                }
            }
        }
    }

    static void bridge_gaps(Foreground& f, const Eighth& ea) {
        for (int v = 0; v < eh; v++) memcpy(f.u.s.a[v], f.mask[v], ew);
        // Horizontal + tilted two-sided bridge (up to 12 cells, slopes dy/dx in [-3/8, +3/8])
        constexpr int max_h = 8;
        for (int v = 1; v < eh - 1; v++) {
            const uint8_t* mr = f.mask[v];
            for (int u = 1; u < ew - 2; u++) {
                if (!mr[u] || mr[u + 1]) continue;
                int a0 = ea.row(v)[u];
                for (int sl = -3; sl <= 3; sl++) {
                    for (int d = 2; d <= max_h; d++) {
                        int x1 = u + d;
                        if (x1 >= ew - 1) break;
                        int y1 = v + ((sl * d + (sl >= 0 ? 4 : -4)) / 8);
                        if (y1 <= 0 || y1 >= eh - 1) break;
                        if (!f.mask[y1][x1]) continue;
                        int ref = (a0 + ea.row(y1)[x1] + 1) >> 1;
                        bool ok = true;
                        for (int k = 1; k < d; k++) {
                            int x = u + k;
                            int y = v + ((sl * k + (sl >= 0 ? 4 : -4)) / 8);
                            if ((f.u.s.b[y][x] & 127) > 6 || diff(ea.row(y)[x], ref) > 26) { ok = false; break; }
                        }
                        if (ok) {
                            for (int k = 1; k < d; k++) {
                                int x = u + k;
                                int y = v + ((sl * k + (sl >= 0 ? 4 : -4)) / 8);
                                f.u.s.a[y][x] = 1;
                            }
                        }
                        break;
                    }
                }
            }
        }
        // Vertical + tilted two-sided bridge (up to 16 cells, slopes dx/dy in [-3/8, +3/8])
        constexpr int max_v = 16;
        for (int v = 1; v < eh - 2; v++) {
            const uint8_t* mr = f.mask[v];
            const uint8_t* mn = f.mask[v + 1];
            for (int u = 1; u < ew - 1; u++) {
                if (!mr[u] || mn[u]) continue;
                int a0 = ea.row(v)[u];
                for (int sl = -3; sl <= 3; sl++) {
                    for (int d = 2; d <= max_v; d++) {
                        int y1 = v + d;
                        if (y1 >= eh - 1) break;
                        int x1 = u + ((sl * d + (sl >= 0 ? 4 : -4)) / 8);
                        if (x1 <= 0 || x1 >= ew - 1) break;
                        if (!f.mask[y1][x1]) continue;
                        int ref = (a0 + ea.row(y1)[x1] + 1) >> 1;
                        bool ok = true;
                        for (int k = 1; k < d; k++) {
                            int y = v + k;
                            int x = u + ((sl * k + (sl >= 0 ? 4 : -4)) / 8);
                            if ((f.u.s.b[y][x] & 127) > 6 || diff(ea.row(y)[x], ref) > 26) { ok = false; break; }
                        }
                        if (ok) {
                            for (int k = 1; k < d; k++) {
                                int y = v + k;
                                int x = u + ((sl * k + (sl >= 0 ? 4 : -4)) / 8);
                                f.u.s.a[y][x] = 1;
                            }
                        }
                        break;
                    }
                }
            }
        }
    }

    template<bool Dilate, bool SrcIsMask>
    static void morph_band(void* opaque, int index, int) {
        auto& ctx = *static_cast<BandCtx*>(opaque);
        auto& f = *ctx.self;
        const uint8_t (*src)[ew] = SrcIsMask ? f.mask : (Dilate ? f.u.s.a : f.u.s.b);
        uint8_t (*dst)[ew] = SrcIsMask ? (Dilate ? f.u.s.b : f.u.s.a) : (Dilate ? f.u.s.b : f.u.s.a);
        int v0 = (index * eh) / jobs;
        int v1 = ((index + 1) * eh) / jobs;
        for (int v = v0; v < v1; v++) {
            const uint8_t* r0 = src[v > 0 ? v - 1 : 0];
            const uint8_t* r1 = src[v];
            const uint8_t* r2 = src[v + 1 < eh ? v + 1 : eh - 1];
            uint8_t* out = dst[v];
            for (int u = 0; u < ew; u++) {
                int um = u > 0 ? u - 1 : 0;
                int up = u + 1 < ew ? u + 1 : ew - 1;
                if constexpr (Dilate) {
                    out[u] = (r0[um] | r0[u] | r0[up] | r1[um] | r1[u] | r1[up] | r2[um] | r2[u] | r2[up]) ? 1 : 0;
                } else {
                    out[u] = (r0[um] & r0[u] & r0[up] & r1[um] & r1[u] & r1[up] & r2[um] & r2[u] & r2[up]) ? 1 : 0;
                }
            }
        }
    }

    static constexpr int nearest(float u) { return int(u + (u >= 0 ? .5f : -.5f)); }

    template<class ProjectType, class ViewModel>
    struct CornerCtx {
        Foreground* self;
        const ViewModel* model;
        static void work(void* opaque, int index, int) {
            auto& ctx = *static_cast<CornerCtx*>(opaque);
            auto& f = *ctx.self;
            const auto& model = *ctx.model;
            int ty0 = (index * (ny + 1)) / jobs;
            int ty1 = ((index + 1) * (ny + 1)) / jobs;
            for (int ty = ty0; ty < ty1; ty++) {
                int py = low(H, ty * 32);
                float cy = ProjectType::coord(py - H / 2);
                for (int tx = 0; tx <= nx; tx++) {
                    int px = low(W, tx * 32);
                    float cx = ProjectType::coord(px - W / 2);
                    typename ProjectType::Step st{cx, cy, model};
                    auto tf = st.tap(0, 1.f);
                    auto tb = st.tap(0, -1.f);
                    f.fwd_x[ty][tx] = (16 * tf.x + tf.fx) >> 3;
                    f.fwd_y[ty][tx] = (16 * tf.y + tf.fy) >> 3;
                    f.bwd_x[ty][tx] = (16 * tb.x + tb.fx) >> 3;
                    f.bwd_y[ty][tx] = (16 * tb.y + tb.fy) >> 3;
                }
            }
        }
    };

    template<class ProjectType, class ViewType, class Run>
    static int prepare(Foreground& f, const Job& j, const Eighth* levels, const ViewType& view, Run run) {
        f.active = false;
        if (!levels || !view.valid || !view.guide) return 0;

        using ModelT = decltype(view.model);
        CornerCtx<ProjectType, ModelT> cctx{&f, &view.model};
        int rc = run(CornerCtx<ProjectType, ModelT>::work, &cctx, jobs);
        if (rc) return rc;

        BandCtx ctx{&f, &j, levels, {0, 0, 0, 0}};
        rc = run(scan_band, &ctx, jobs);
        if (rc) return rc;
        rc = run(seed_band, &ctx, jobs);
        if (rc) return rc;

        int seed_cnt = ctx.counts[0] + ctx.counts[1] + ctx.counts[2] + ctx.counts[3];
        if (seed_cnt < min_seeds) return 0;

        rc = run(grow_band, &ctx, jobs);
        if (rc) return rc;
        memcpy(f.mask, f.comp, sizeof(f.mask));
        bridge_gaps(f, levels[j.src & 1]);
        rc = run(morph_band<true, false>, &ctx, jobs);
        if (rc) return rc;
        rc = run(morph_band<false, false>, &ctx, jobs);
        if (rc) return rc;

        // Pack bit0=closed, bit1=seed into f.mask so u.labels can reuse u.s.{a,b}
        for (int v = 0; v < eh; v++)
            for (int u = 0; u < ew; u++)
                f.mask[v][u] = uint8_t((f.u.s.a[v][u] ? 1 : 0) | (f.mask[v][u] ? 2 : 0));

        // Two-pass 8-connected component filter on compact eighth-res grid
        uint16_t next_lbl = 1;
        f.uf_parent[0] = 0; f.uf_size[0] = 0; f.uf_seeds[0] = 0;
        for (int v = 0; v < eh; v++) {
            const uint8_t* mr = f.mask[v];
            uint16_t* lr = f.u.labels[v];
            for (int u = 0; u < ew; u++) {
                uint8_t mv = mr[u];
                if (!(mv & 1)) { lr[u] = 0; continue; }
                uint16_t best = 0;
                auto check_nb = [&](int ny2, int nx2) {
                    if (ny2 < 0 || nx2 < 0 || nx2 >= ew) return;
                    uint16_t l = f.u.labels[ny2][nx2];
                    if (!l) return;
                    l = f.uf_find(l);
                    if (!best) best = l;
                    else if (l != best) {
                        f.uf_union(best, l);
                        best = f.uf_find(best);
                    }
                };
                check_nb(v - 1, u - 1);
                check_nb(v - 1, u);
                check_nb(v - 1, u + 1);
                check_nb(v, u - 1);
                if (!best) {
                    if (next_lbl < max_labels) {
                        best = next_lbl++;
                        f.uf_parent[best] = best;
                        f.uf_size[best] = 0;
                        f.uf_seeds[best] = 0;
                    } else {
                        best = max_labels - 1;
                    }
                }
                lr[u] = best;
                f.uf_size[best]++;
                f.uf_seeds[best] += (mv >> 1) & 1;
            }
        }

        // Assign compact component IDs (1..max_comps) to kept components
        int kept = 0, n_comps = 0;
        uint16_t comp_root[max_comps + 1]{};
        f.uf_keep[0] = 0;
        for (uint16_t i = 1; i < next_lbl; i++) {
            uint16_t r = f.uf_find(i);
            if (f.uf_size[r] >= min_cells && f.uf_seeds[r] >= min_seeds) {
                uint8_t cid = 0;
                for (int c = 1; c <= n_comps; c++) {
                    if (comp_root[c] == r) { cid = uint8_t(c); break; }
                }
                if (!cid) {
                    if (n_comps < max_comps) {
                        cid = uint8_t(++n_comps);
                        comp_root[cid] = r;
                    } else {
                        cid = uint8_t(max_comps);
                    }
                }
                f.uf_keep[i] = cid;
            } else {
                f.uf_keep[i] = 0;
            }
        }
        for (int v = 0; v < eh; v++) {
            const uint16_t* lr = f.u.labels[v];
            uint8_t* mr = f.mask[v];
            uint8_t* cr = f.comp[v];
            for (int u = 0; u < ew; u++) {
                uint16_t l = lr[u];
                uint8_t cid = l ? f.uf_keep[l] : 0;
                cr[u] = cid;
                uint8_t k = cid ? 1 : 0;
                mr[u] = k;
                kept += k;
            }
        }
        if (kept < min_cells || kept > (ew * eh) / 3) return 0;

        // Classify interior (3), rim (2), 1-cell border (1), bg (0)
        rc = run(morph_band<false, true>, &ctx, jobs);
        if (rc) return rc;
        rc = run(morph_band<true, true>, &ctx, jobs);
        if (rc) return rc;
        for (int v = 0; v < eh; v++) {
            for (int u = 0; u < ew; u++) {
                if (f.u.s.a[v][u]) f.mask[v][u] = 3;
                else if (f.mask[v][u]) f.mask[v][u] = 2;
                else if (f.u.s.b[v][u]) f.mask[v][u] = 1;
                else f.mask[v][u] = 0;
            }
        }

        // Fit one small foreground sway vector (vx16, vy16) per kept component (<= 8 components)
        // using strided quarter-res samples for half-pixel full-res accuracy at minimal cost.
        int16_t comp_vx[max_comps + 1]{};
        int16_t comp_vy[max_comps + 1]{};
        const auto& ga = j.s->g[j.src & 1];
        const auto& gb = j.s->g[(j.src + 1) & 1];

        // Collect high-gradient quarter-res sample coordinates per component (up to 64 pts each)
        constexpr int max_pts = 64;
        uint16_t pt_u[max_comps + 1][max_pts];
        uint16_t pt_v[max_comps + 1][max_pts];
        int pt_n[max_comps + 1]{};
        int comp_spd_sum[max_comps + 1]{};
        int comp_cnt[max_comps + 1]{};

        for (int v = 1; v < eh - 1; v++) {
            for (int u = 1; u < ew - 1; u++) {
                uint8_t cid = f.comp[v][u];
                if (!cid || f.mask[v][u] < 2) continue;
                comp_cnt[cid]++;
            }
        }
        int step_c[max_comps + 1]{};
        int seen_c[max_comps + 1]{};
        for (int c = 1; c <= n_comps; c++) {
            step_c[c] = high(1, comp_cnt[c] / max_pts);
        }
        for (int v = 1; v < eh - 1; v++) {
            int ty = v >> 2;
            for (int u = 1; u < ew - 1; u++) {
                uint8_t cid = f.comp[v][u];
                if (!cid || f.mask[v][u] < 2) continue;
                int idx = seen_c[cid]++;
                if (idx % step_c[cid] == 0 && pt_n[cid] < max_pts) {
                    // Pick the highest-gradient quarter-res subcell inside this 8x8 cell
                    int best_qu = u * 2, best_qv = v * 2, best_g = -1;
                    for (int dq = 0; dq < 4; dq++) {
                        int qu = u * 2 + (dq & 1), qv = v * 2 + (dq >> 1);
                        if (qu < 1 || qu >= qw - 1 || qv < 1 || qv >= qh - 1) continue;
                        int g = diff(ga.row(qv)[qu + 1], ga.row(qv)[qu - 1])
                              + diff(ga.row(qv + 1)[qu], ga.row(qv - 1)[qu]);
                        if (g > best_g) { best_g = g; best_qu = qu; best_qv = qv; }
                    }
                    int k = pt_n[cid]++;
                    pt_u[cid][k] = uint16_t(best_qu);
                    pt_v[cid][k] = uint16_t(best_qv);
                    int tx = u >> 2;
                    comp_spd_sum[cid] += (diff(f.fwd_x[ty][tx], 0) + diff(f.fwd_y[ty][tx], 0)) >> 1;
                }
            }
        }

        for (int c = 1; c <= n_comps; c++) {
            int npts = pt_n[c];
            if (npts < 4) continue;
            int err0 = 0;
            for (int k = 0; k < npts; k++) {
                err0 += diff(ga.row(pt_v[c][k])[pt_u[c][k]], gb.row(pt_v[c][k])[pt_u[c][k]]);
            }
            int cspd = comp_spd_sum[c] / npts; // approx full-res camera speed
            int best_err = err0, best_dx2 = 0, best_dy2 = 0; // half-pixel full-res units
            auto eval = [&](int dx2, int dy2) {
                int qdx = dx2 * 2, qdy = dy2 * 2;
                int err = (diff(dx2, 0) + diff(dy2, 0)) * (npts >> 3);
                for (int k = 0; k < npts; k++) {
                    int qu = pt_u[c][k], qv = pt_v[c][k];
                    err += diff(ga.row(qv)[qu], samp_q(gb, qu * 16 + qdx, qv * 16 + qdy));
                }
                return err;
            };
            if (cspd >= 10) {
                int lim2 = low(8, high(4, (cspd >> 1) - 2)); // max +/- 4px (+/- 8 half-px)
                for (int dy = -lim2; dy <= lim2; dy += 4)
                    for (int dx = -lim2; dx <= lim2; dx += 4) {
                        if (!dx && !dy) continue;
                        int e = eval(dx, dy);
                        if (e < best_err) { best_err = e; best_dx2 = dx; best_dy2 = dy; }
                    }
                int bx = best_dx2, by = best_dy2;
                for (int dy = by - 2; dy <= by + 2; dy += 2)
                    for (int dx = bx - 2; dx <= bx + 2; dx += 2) {
                        if (diff(dx, 0) > lim2 || diff(dy, 0) > lim2) continue;
                        int e = eval(dx, dy);
                        if (e < best_err) { best_err = e; best_dx2 = dx; best_dy2 = dy; }
                    }
                bx = best_dx2; by = best_dy2;
                for (int dy = by - 1; dy <= by + 1; dy++)
                    for (int dx = bx - 1; dx <= bx + 1; dx++) {
                        if (diff(dx, 0) > lim2 || diff(dy, 0) > lim2) continue;
                        int e = eval(dx, dy);
                        if (e < best_err) { best_err = e; best_dx2 = dx; best_dy2 = dy; }
                    }
            }
            if (err0 * 10 <= best_err * 11 + npts * 6) {
                best_dx2 = 0; best_dy2 = 0;
            }
            comp_vx[c] = int16_t(best_dx2 * 8);
            comp_vy[c] = int16_t(best_dy2 * 8);
        }

        // Populate tile_fg, tile_halo, vx16, vy16 from eighth-res mask and per-component sway
        memset(f.tile_fg, 0, sizeof(f.tile_fg));
        memset(f.tile_halo, 0, sizeof(f.tile_halo));
        memset(f.vx16, 0, sizeof(f.vx16));
        memset(f.vy16, 0, sizeof(f.vy16));

        for (int ty = 0; ty < ny; ty++) {
            int v0 = ty * 4, v1 = low(eh, v0 + 4);
            for (int tx = 0; tx < nx; tx++) {
                int u0 = tx * 4, u1 = low(ew, u0 + 4);
                bool any = false;
                uint8_t dom = 0;
                for (int v = v0; v < v1; v++)
                    for (int u = u0; u < u1; u++) {
                        if (f.mask[v][u]) any = true;
                        if (!dom && f.comp[v][u]) dom = f.comp[v][u];
                    }
                if (any) {
                    f.tile_fg[ty][tx] = 1;
                    // For border-only tiles (mask==1, comp==0), look at 1-cell dilated neighbor for component sway
                    if (!dom) {
                        for (int v = high(0, v0 - 1); v < low(eh, v1 + 1) && !dom; v++)
                            for (int u = high(0, u0 - 1); u < low(ew, u1 + 1); u++)
                                if (f.comp[v][u]) { dom = f.comp[v][u]; break; }
                    }
                    f.vx16[ty][tx] = comp_vx[dom];
                    f.vy16[ty][tx] = comp_vy[dom];
                }

                // Check if midpoint camera taps from this tile hit the foreground mask
                int mx = (f.fwd_x[ty][tx] + f.fwd_x[ty][tx + 1] + f.fwd_x[ty + 1][tx] + f.fwd_x[ty + 1][tx + 1]) >> 3;
                int my = (f.fwd_y[ty][tx] + f.fwd_y[ty][tx + 1] + f.fwd_y[ty + 1][tx] + f.fwd_y[ty + 1][tx + 1]) >> 3;
                int du = (mx + 8) >> 4, dv = (my + 8) >> 4;
                bool halo = false;
                for (int v = v0; v < v1 && !halo; v += 2) {
                    for (int u = u0; u < u1; u += 2) {
                        int au = u - du, av = v - dv, bu = u + du, bv = v + dv;
                        if ((unsigned(au) < ew && unsigned(av) < eh && f.mask[av][au]) ||
                            (unsigned(bu) < ew && unsigned(bv) < eh && f.mask[bv][bu])) {
                            halo = true;
                            break;
                        }
                    }
                }
                if (halo) f.tile_halo[ty][tx] = 1;
            }
        }
        f.active = true;
        return 0;
    }

#ifdef __hexagon__
    struct alignas(128) Lanes {
        uint32_t bit[32]{};
        constexpr Lanes() { for (int i = 0; i < 32; i++) bit[i] = 1u << i; }
    };
    static const Lanes& lanes() {
        static constexpr Lanes table{};
        return table;
    }
    static HVX_VectorPred mask_pred(uint32_t m) {
        V b = *reinterpret_cast<const V*>(lanes().bit);
        return Q6_Q_vcmp_eq_VwVw(Q6_V_vand_VV(Q6_V_vsplat_R(int(m)), b), b);
    }
#endif

    template<int Count, class OffsetType>
    void paint_tiles(const Job& window, const Job* source, int i0, int row) const {
        if (!active) return;
        const int y0 = row * 32, y1 = low(H, y0 + 32);
        for (int tx = i0; tx < i0 + group; tx++) {
            if (!tile_fg[row][tx]) continue;
            const int x0 = tx * 32;
            const int fvx = vx16[row][tx], fvy = vy16[row][tx];
            for (int slot = 0; slot < Count; slot++) {
                const float t = window.schedule.time(Count, slot);
                const int part = phase(window, Count, slot);
                const OffsetType oa(x0, nearest(-t * fvx), nearest(-t * fvy));
                const OffsetType ob(x0, nearest((1.f - t) * fvx), nearest((1.f - t) * fvy));
                const bool here = oa.local(y0, y1, window.first_row) && ob.local(y0, y1, window.first_row);
                const Job& j = (source && !here) ? *source : window;
                const int last = H - 1 - j.first_row;
                for (int y = y0; y < y1; y++) {
                    const uint8_t* mr = mask[y >> 3] + tx * 4;
                    uint32_t m_int = 0, m_rim = 0, m_bdr = 0;
                    for (int c = 0; c < 4; c++) {
                        uint8_t mv = mr[c];
                        if (mv == 3) m_int |= 0xffu << (8 * c);
                        else if (mv == 2) m_rim |= 0xffu << (8 * c);
                        else if (mv == 1) m_bdr |= 0xffu << (8 * c);
                    }
                    if (!(m_int | m_rim | m_bdr)) continue;
                    const int ry = y - j.first_row;
                    uint8_t* out = j.output(slot) + ry * pitch + x0 * 4;
#ifdef __hexagon__
                    V fa = oa.read(j.a, ry, last);
                    V fb = ob.read(j.b, ry, last);
                    V fg_col = lerp(fa, fb, part);
                    V bg = *reinterpret_cast<const V*>(out);
                    V fg_sad = sad(fa, fb);
                    V fg_vs_bg = sad(fg_col, bg);
                    V fg2 = add(fg_sad, fg_sad);
                    V lim_vs = add(fg_vs_bg, Q6_V_vsplat_R(12));
                    auto good_vs = Q6_Q_not_Q(Q6_Q_vcmp_gt_VwVw(fg2, lim_vs));
                    auto rim_take = Q6_Q_and_QQ(
                        Q6_Q_not_Q(Q6_Q_vcmp_gt_VwVw(fg_sad, Q6_V_vsplat_R(36))),
                        Q6_Q_or_QQ(Q6_Q_not_Q(Q6_Q_vcmp_gt_VwVw(fg_sad, Q6_V_vsplat_R(18))), good_vs));
                    auto rim_soft = Q6_Q_and_QQ(
                        Q6_Q_not_Q(Q6_Q_vcmp_gt_VwVw(fg_sad, Q6_V_vsplat_R(52))),
                        Q6_Q_not_Q(Q6_Q_vcmp_gt_VwVw(fg_sad, fg_vs_bg)));
                    auto bdr_take = Q6_Q_and_QQ(
                        Q6_Q_not_Q(Q6_Q_vcmp_gt_VwVw(fg_sad, Q6_V_vsplat_R(24))),
                        good_vs);
                    auto p_int = mask_pred(m_int);
                    auto p_rim = mask_pred(m_rim);
                    auto p_bdr = mask_pred(m_bdr);
                    auto full = Q6_Q_or_QQ(p_int, Q6_Q_or_QQ(Q6_Q_and_QQ(p_rim, rim_take),
                                                             Q6_Q_and_QQ(p_bdr, bdr_take)));
                    auto soft = Q6_Q_and_QQ(p_rim, rim_soft);
                    V res = Q6_V_vmux_QVV(soft, mean(bg, fg_col), bg);
                    res = Q6_V_vmux_QVV(full, fg_col, res);
                    *reinterpret_cast<V*>(out) = res;
#else
                    for (int i = 0; i < 32; i++) {
                        uint8_t mv = mr[i >> 3];
                        if (!mv) continue;
                        int fg_c[4], fg_sad = 0, fg_vs_bg = 0;
                        for (int c = 0; c < 4; c++) {
                            int a_c = oa.read(j.a, ry, last, i, c);
                            int b_c = ob.read(j.b, ry, last, i, c);
                            fg_c[c] = lerp(a_c, b_c, part);
                            fg_sad += diff(a_c, b_c);
                            fg_vs_bg += diff(fg_c[c], out[4 * i + c]);
                        }
                        bool take = (mv == 3);
                        bool soft = false;
                        if (mv == 2) {
                            take = fg_sad <= 36 && (fg_sad <= 18 || 2 * fg_sad <= fg_vs_bg + 12);
                            soft = !take && fg_sad <= 52 && fg_sad <= fg_vs_bg;
                        } else if (mv == 1) {
                            take = fg_sad <= 24 && 2 * fg_sad <= fg_vs_bg + 12;
                        }
                        if (take) {
                            for (int c = 0; c < 4; c++) out[4 * i + c] = uint8_t(fg_c[c]);
                        } else if (soft) {
                            for (int c = 0; c < 4; c++) out[4 * i + c] = uint8_t(avg(out[4 * i + c], fg_c[c]));
                        }
                    }
#endif
                }
            }
        }
    }

    template<class OffsetType>
    void paint(const Job& window, const Job* source, int count, int k) const {
        if (!active) return;
        int row = k / (nx / group), i0 = (k % (nx / group)) * group;
        if (count == 1) paint_tiles<1, OffsetType>(window, source, i0, row);
        else if (count == 2) paint_tiles<2, OffsetType>(window, source, i0, row);
        else paint_tiles<3, OffsetType>(window, source, i0, row);
    }
};

} // namespace zr::adaptive
