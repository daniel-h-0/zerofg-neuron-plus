/*
 * worker.cpp — Hexagon v73 unsigned-PD FastRPC HVX module for Thor Jitter-SR +
 * Jitter-Aware Neuron+ Motion Bridge.
 *
 * Uses tf_pool (4 HVX 128-byte threads), tf_power (DCVS off / MAX / TURBO corner),
 * and HAP_mmap_get zero-copy shared rpcmem DMA-BUF.
 * Pure integer HVX (ZERO HVX floats — immune to v73 HVX float bug!).
 */
#include "AEEStdErr.h"
#include "HAP_mem.h"
#include "tf_common.h"
#include "tf_pool.h"
#include "jitter_hvx.h"
#include "hvx_jitter_core.h"
#include "jitter_neuron_bridge.h"

extern "C" int tf_power(void *, int, int64_t *);

namespace {

struct Session {
    tf_pool pool;
    struct jhvx_layout lay;
    uint8_t *base;
    int fd;
    int workers;
    int step_in, step_out;
    bool voted, ready;
};

Session *get_s(remote_handle64 h) { return reinterpret_cast<Session *>(uintptr_t(h)); }

static int ticks_to_us(uint64_t dt) {
    return (int)((dt * 1000000ull + (TF_TICK_HZ >> 1)) / TF_TICK_HZ);
}

struct MotJob {
    const uint8_t *h[8];
    uint8_t *d_same;
    uint8_t *d_cross;
    int w, h_px, tasks;
    struct jhvx_mot_counts per_task[16];
};

static void mot_task_fn(void *arg, int task, int) {
    MotJob *j = static_cast<MotJob *>(arg);
    int y0 = (task * j->h_px) / j->tasks;
    int y1 = ((task + 1) * j->h_px) / j->tasks;
    jhvx_motion_rows(j->h, j->w, y0, y1, j->d_same, j->d_cross, &j->per_task[task]);
}

struct SrJob {
    const uint8_t *h[4];
    const uint8_t *res_r8;
    const uint8_t *d_same;
    const uint8_t *d_cross;
    uint8_t *out_rgba;
    int in_w, in_h, out_w, out_h;
    int step_in, step_out;
    int g_cam_q8, use_res, locked, tasks;
    struct jhvx_tap_lut luts[16];
};

static void sr_task_fn(void *arg, int task, int) {
    SrJob *j = static_cast<SrJob *>(arg);
    int oy0 = (task * j->out_h) / j->tasks;
    int oy1 = ((task + 1) * j->out_h) / j->tasks;
    /* Snap band boundaries to step_out multiples cleanly */
    if (task > 0) oy0 = (oy0 / j->step_out) * j->step_out;
    if (task + 1 < j->tasks) oy1 = (oy1 / j->step_out) * j->step_out;
    else oy1 = j->out_h;
    if (oy1 > oy0) {
        jhvx_sr_rows(j->h, j->res_r8, j->d_same, j->d_cross,
                     j->in_w, j->in_h, j->out_w, j->out_h,
                     oy0, oy1, j->step_in, j->step_out,
                     j->luts, j->g_cam_q8, j->use_res, j->locked,
                     j->out_rgba);
    }
}

struct BridgeJob {
    const uint8_t *a, *b;
    int w, h;
    int ja_x16, ja_y16, jb_x16, jb_y16;
    int rows, tasks;
    struct jhvx_zsm1_record *zsm1;
    struct jhvx_bridge_stats per_task[16];
};

static void bridge_task_fn(void *arg, int task, int) {
    BridgeJob *j = static_cast<BridgeJob *>(arg);
    int by0 = (task * j->rows) / j->tasks;
    int by1 = ((task + 1) * j->rows) / j->tasks;
    jhvx_bridge_rows(j->a, j->b, j->w, j->h,
                     j->ja_x16, j->ja_y16, j->jb_x16, j->jb_y16,
                     by0, by1, j->zsm1, &j->per_task[task]);
}

} // namespace

extern "C" {

int jitter_hvx_open(const char *, remote_handle64 *h) {
    auto *s = static_cast<Session *>(tf_alloc(sizeof(Session)));
    if (!s) return AEE_ENOMEMORY;
    *h = uintptr_t(s);
    return 0;
}

int jitter_hvx_close(remote_handle64 h) {
    Session *s = get_s(h);
    if (!s) return AEE_EBADPARM;
    int rc = 0;
    if (s->pool.n) tf_pool_destroy(&s->pool);
    if (s->base) rc |= HAP_mmap_put(s->fd);
    if (s->voted) rc |= tf_power(s, 0, nullptr);
    free(s);
    return rc;
}

int jitter_hvx_bind(remote_handle64 h, int fd, int length,
                    int in_w, int in_h, int out_w, int out_h,
                    int workers, int corner) {
    Session *s = get_s(h);
    if (!s || s->base || fd < 0 || workers < 1 || workers > 4 || corner < 0 || corner > 3)
        return AEE_EBADPARM;

    int si = 0, so = 0;
    if (in_w == out_w && in_h == out_h) { si = 1; so = 1; }
    else if (out_w * 2 == in_w * 3 && out_h * 2 == in_h * 3) { si = 2; so = 3; }
    else if (out_w == in_w * 2 && out_h == in_h * 2) { si = 1; so = 2; }
    else return AEE_EBADPARM;

    jhvx_compute_layout(&s->lay, in_w, in_h, out_w, out_h);
    if ((size_t)length < s->lay.total_bytes) return AEE_EBADPARM;

    uint64 pa = 0;
    void *base = nullptr;
    int rc = HAP_mmap_get(fd, &base, &pa);
    if (rc || !base || (uintptr_t(base) & 127u)) return rc ? rc : AEE_EBADPARM;

    s->fd = fd;
    s->base = static_cast<uint8_t *>(base);
    s->workers = workers;
    s->step_in = si;
    s->step_out = so;
    s->voted = true;
    rc = tf_power(s, 1 | (corner << 4), nullptr);
    if (!rc) rc = tf_pool_init(&s->pool, workers, 1 /* hold_hvx for lowest dispatch overhead */, 0);
    s->ready = (rc == 0);
    return rc;
}

int jitter_hvx_run(remote_handle64 h, int head, int flags,
                   const int *j_q16, int j_len, int *stamps, int s_len) {
    Session *s = get_s(h);
    if (!s || !s->ready || !j_q16 || j_len < 8 || !stamps || s_len < 6) return AEE_EBADPARM;
    head = ((head % JHVX_HIST_N) + JHVX_HIST_N) % JHVX_HIST_N;

    uint64_t t0 = tf_ticks();
    /* Invalidate newly updated input frame (head), optional R8 residual, and ZSM1 header */
    tf_cache_invalidate(s->base + s->lay.hist_off[head], s->lay.frame_bytes);
    const int use_res = (flags & JHVX_FLAG_USE_RES_R8) != 0;
    const int locked  = (flags & JHVX_FLAG_LOCKED_8F) != 0;
    const int use_zsm = (flags & JHVX_FLAG_USE_ZSM1) != 0;
    if (use_res) tf_cache_invalidate(s->base + s->lay.res_off, (size_t)s->lay.out_w * (size_t)s->lay.out_h);
    if (use_zsm) tf_cache_invalidate(s->base + s->lay.zsm1_off, sizeof(struct jhvx_zsm1_record));
    uint64_t t_inv = tf_ticks();

    const uint8_t *hptr[8];
    for (int k = 0; k < 8; k++) {
        int slot = (head - k + JHVX_HIST_N) % JHVX_HIST_N;
        hptr[k] = s->base + s->lay.hist_off[slot];
    }

    int g_cam_q8 = 0;
    const struct jhvx_zsm1_record *zsm = reinterpret_cast<const struct jhvx_zsm1_record *>(s->base + s->lay.zsm1_off);
    int zsm_cam_bypass = (use_zsm && zsm->magic == JHVX_ZSM1_MAGIC &&
                          (zsm->flags & (JHVX_ZSM1_CAM | JHVX_ZSM1_RESET)) != 0);
    if (flags & JHVX_FLAG_FAST_MOTION) zsm_cam_bypass = 1;

    uint64_t t_m0 = tf_ticks();
    if (locked && !zsm_cam_bypass) {
        MotJob mj{};
        for (int k = 0; k < 8; k++) mj.h[k] = hptr[k];
        mj.d_same = s->base + s->lay.mot_same_off;
        mj.d_cross = s->base + s->lay.mot_cross_off;
        mj.w = s->lay.in_w;
        mj.h_px = s->lay.in_h;
        mj.tasks = s->workers * 2;
        if (mj.tasks > 16) mj.tasks = 16;
        tf_pool_run(&s->pool, mot_task_fn, &mj, mj.tasks);

        uint32_t tex = 0, mov_t = 0, tot = 0, mov_r = 0;
        for (int i = 0; i < mj.tasks; i++) {
            tex   += mj.per_task[i].tex_cells;
            mov_t += mj.per_task[i].moved_tex_cells;
            tot   += mj.per_task[i].total_cells;
            mov_r += mj.per_task[i].moved_raw_cells;
        }
        /* Match jitter_cam.frag thresholds: cam_lo=0.22 (56/256), cam_hi=0.38 (97/256) */
        int frac_q8 = 0;
        if (tot > 0) frac_q8 = (int)((mov_r * 256u) / tot);
        if (tex >= 12u) {
            int ft = (int)((mov_t * 256u) / tex);
            if (ft > frac_q8) frac_q8 = ft;
        }
        if (frac_q8 <= 56) g_cam_q8 = 0;
        else if (frac_q8 >= 97) g_cam_q8 = 255;
        else g_cam_q8 = ((frac_q8 - 56) * 255) / (97 - 56);
    } else if (zsm_cam_bypass) {
        /* Neuron+ ZSM1 already detected global camera pan -> skip 8-frame periodicity scan! */
        g_cam_q8 = 255;
    }
    uint64_t t_m1 = tf_ticks();

    /* Build phase LUTs once per frame (pure integer, zero HVX floats!) */
    SrJob sj{};
    for (int k = 0; k < 4; k++) sj.h[k] = hptr[k];
    sj.res_r8 = s->base + s->lay.res_off;
    sj.d_same = s->base + s->lay.mot_same_off;
    sj.d_cross = s->base + s->lay.mot_cross_off;
    sj.out_rgba = s->base + s->lay.out_off;
    sj.in_w = s->lay.in_w; sj.in_h = s->lay.in_h;
    sj.out_w = s->lay.out_w; sj.out_h = s->lay.out_h;
    sj.step_in = s->step_in; sj.step_out = s->step_out;
    sj.g_cam_q8 = g_cam_q8; sj.use_res = use_res; sj.locked = locked;
    sj.tasks = s->workers * 2;
    if (sj.tasks > 16) sj.tasks = 16;

    int jx16[4] = {j_q16[0], j_q16[2], j_q16[4], j_q16[6]};
    int jy16[4] = {j_q16[1], j_q16[3], j_q16[5], j_q16[7]};
    for (int py = 0; py < sj.step_out; py++) {
        for (int px = 0; px < sj.step_out; px++) {
            jhvx_build_phase_lut(&sj.luts[py * sj.step_out + px], px, py,
                                 sj.step_in, sj.step_out, jx16, jy16);
        }
    }

    uint64_t t_s0 = tf_ticks();
    tf_pool_run(&s->pool, sr_task_fn, &sj, sj.tasks);
    uint64_t t_s1 = tf_ticks();

    /* Flush linear output RGBA8 DMA-BUF for direct GPU/SurfaceFlinger scanout */
    tf_cache_flush(s->base + s->lay.out_off, (size_t)s->lay.out_w * (size_t)s->lay.out_h * 4u);
    uint64_t t_end = tf_ticks();

    stamps[0] = ticks_to_us(t_end - t0);
    stamps[1] = ticks_to_us(t_m1 - t_m0);
    stamps[2] = ticks_to_us(t_s1 - t_s0);
    stamps[3] = ticks_to_us((t_inv - t0) + (t_end - t_s1));
    stamps[4] = g_cam_q8;
    stamps[5] = zsm_cam_bypass;
    return 0;
}

int jitter_hvx_bridge(remote_handle64 h, int slot_a, int slot_b,
                      int ja_x16, int ja_y16, int jb_x16, int jb_y16,
                      int *stats, int st_len) {
    Session *s = get_s(h);
    if (!s || !s->ready || !stats || st_len < 8) return AEE_EBADPARM;
    slot_a = ((slot_a % JHVX_HIST_N) + JHVX_HIST_N) % JHVX_HIST_N;
    slot_b = ((slot_b % JHVX_HIST_N) + JHVX_HIST_N) % JHVX_HIST_N;

    uint64_t t0 = tf_ticks();
    tf_cache_invalidate(s->base + s->lay.hist_off[slot_a], s->lay.frame_bytes);
    tf_cache_invalidate(s->base + s->lay.hist_off[slot_b], s->lay.frame_bytes);

    auto *zsm = reinterpret_cast<struct jhvx_zsm1_record *>(s->base + s->lay.zsm1_off);
    memset(zsm, 0, sizeof(*zsm));
    zsm->magic = JHVX_ZSM1_MAGIC;
    zsm->w = (uint32_t)s->lay.in_w;
    zsm->h = (uint32_t)s->lay.in_h;
    zsm->index = 1;

    BridgeJob bj{};
    bj.a = s->base + s->lay.hist_off[slot_a];
    bj.b = s->base + s->lay.hist_off[slot_b];
    bj.w = s->lay.in_w; bj.h = s->lay.in_h;
    bj.ja_x16 = ja_x16; bj.ja_y16 = ja_y16;
    bj.jb_x16 = jb_x16; bj.jb_y16 = jb_y16;
    bj.rows = (bj.h + 31) / 32;
    if (bj.rows > JHVX_ZSM1_ROWS) bj.rows = JHVX_ZSM1_ROWS;
    bj.tasks = s->workers;
    if (bj.tasks > bj.rows) bj.tasks = bj.rows;
    bj.zsm1 = zsm;

    uint64_t t_b0 = tf_ticks();
    tf_pool_run(&s->pool, bridge_task_fn, &bj, bj.tasks);
    uint64_t t_b1 = tf_ticks();

    struct jhvx_bridge_stats tot{};
    for (int i = 0; i < bj.tasks; i++) {
        tot.hud_blocks    += bj.per_task[i].hud_blocks;
        tot.rest3d_blocks += bj.per_task[i].rest3d_blocks;
        tot.move3d_blocks += bj.per_task[i].move3d_blocks;
        tot.flat_blocks   += bj.per_task[i].flat_blocks;
        tot.sum_sad_zero  += bj.per_task[i].sum_sad_zero;
        tot.sum_sad_jit   += bj.per_task[i].sum_sad_jit;
    }
    uint32_t tex = tot.hud_blocks + tot.rest3d_blocks + tot.move3d_blocks;
    uint32_t zflags = 0;
    if (tex > 0) {
        if (tot.move3d_blocks * 100u >= tex * 35u) zflags |= JHVX_ZSM1_CAM;
        else if (tot.move3d_blocks * 100u >= tex * 3u) zflags |= JHVX_ZSM1_LOCAL;
    }
    zsm->flags = zflags;
    tf_cache_flush(zsm, sizeof(*zsm));
    uint64_t t_end = tf_ticks();

    stats[0] = ticks_to_us(t_b1 - t_b0);
    stats[1] = ticks_to_us(t_end - t0);
    stats[2] = (int)tot.hud_blocks;
    stats[3] = (int)tot.rest3d_blocks;
    stats[4] = (int)tot.move3d_blocks;
    stats[5] = (int)(tex ? (tot.sum_sad_zero / tex) : 0);
    stats[6] = (int)(tex ? (tot.sum_sad_jit / tex) : 0);
    stats[7] = (int)zflags;
    return 0;
}

} // extern "C"
