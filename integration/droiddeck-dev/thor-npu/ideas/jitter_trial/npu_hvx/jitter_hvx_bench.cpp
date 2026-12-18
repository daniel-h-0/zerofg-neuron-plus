/*
 * jitter_hvx_bench.cpp — Android ARM64 host verifier & benchmarker for Thor's
 * 4-thread Hexagon v73 pure-integer HVX Jitter-SR + Jitter-Aware Neuron+ Motion Bridge.
 *
 * Tests & proves on real Hexagon v73 hardware:
 *   1. 720p -> 720p HVX Jitter-SSAA (pre-Neuron+ clean reals): bit-exact vs CPU ref + timing (rest & pan)
 *   2. 540p -> 1080p HVX Jitter-SR + ZSR2 R8 residual: bit-exact vs CPU ref + PSNR vs 1080p truth + timing
 *   3. 720p -> 1080p HVX Jitter-SR + ZSR1 R8 residual: bit-exact vs CPU ref + timing (rest & ZSM1 pan)
 *   4. Jitter-Aware Neuron+ Motion Bridge (1/16-px dJ = j_B - j_A): real Gloomwood rest & simulated pan!
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <vector>
#include <algorithm>
#include <string>

#include "remote.h"
#include "rpcmem.h"
#include "jitter_hvx.h"
#include "hvx_jitter_core.h"
#include "jitter_neuron_bridge.h"

static double now_ms() {
    timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec * 1e-6;
}

static std::vector<uint8_t> load_raw(const std::string &path, size_t expected) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) { fprintf(stderr, "open fail: %s\n", path.c_str()); exit(2); }
    std::vector<uint8_t> v(expected);
    if (fread(v.data(), 1, expected, f) != expected) { fprintf(stderr, "read fail: %s\n", path.c_str()); exit(2); }
    fclose(f);
    return v;
}

static double calc_psnr(const uint8_t *a, const uint8_t *b, int w, int h, int margin) {
    double sse = 0.0; size_t n = 0;
    for (int y = margin; y < h - margin; y++) for (int x = margin; x < w - margin; x++) {
        size_t i = ((size_t)y * w + x) * 4u;
        for (int c = 0; c < 3; c++) { double d = (double)a[i + c] - (double)b[i + c]; sse += d * d; n++; }
    }
    return sse <= 0.0 ? 99.9 : 10.0 * log10((255.0 * 255.0) / (sse / (double)n));
}

static void check_vs_ref(const char *tag, const uint8_t *hvx, const uint8_t *ref, int w, int h) {
    int max_err = 0;
    uint64_t sum_err = 0, gt1 = 0;
    size_t n = 0;
    int printed = 0;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            size_t i = ((size_t)y * w + x) * 4u;
            int dm = 0;
            for (int c = 0; c < 3; c++) {
                int d = (int)hvx[i + c] - (int)ref[i + c];
                if (d < 0) d = -d;
                if (d > max_err) max_err = d;
                if (d > dm) dm = d;
                if (d > 1) gt1++;
                sum_err += (uint64_t)d;
                n++;
            }
            if (dm > 10 && printed < 4) {
                printf("    sample mismatch (%d,%d): hvx=(%u,%u,%u) ref=(%u,%u,%u)\n",
                       x, y, hvx[i], hvx[i+1], hvx[i+2], ref[i], ref[i+1], ref[i+2]);
                printed++;
            }
        }
    }
    printf("  [VERIFY %s] HVX vs scalar C ref: MAE=%.5f max_err=%d >1_cnt=%llu/%zu\n",
           tag, (double)sum_err / (double)n, max_err, (unsigned long long)gt1, n);
}

struct DspCase {
    remote_handle64 h = 0;
    int fd = -1;
    uint8_t *mem = nullptr;
    struct jhvx_layout lay{};
    bool mapped = false;

    void open(int iw, int ih, int ow, int oh, int workers, int corner) {
        jhvx_compute_layout(&lay, iw, ih, ow, oh);
        static bool sess_init = false;
        if (!sess_init) {
            remote_rpc_control_unsigned_module u{};
            u.domain = 3; u.enable = 1;
            int rc = remote_session_control(DSPRPC_CONTROL_UNSIGNED_MODULE, &u, sizeof(u));
            if (rc) { fprintf(stderr, "unsigned session_control rc=0x%x\n", rc); exit(10); }
            sess_init = true;
        }
        int rc = jitter_hvx_open(jitter_hvx_URI "&_dom=cdsp", &h);
        if (rc) { fprintf(stderr, "jitter_hvx_open rc=0x%x\n", rc); exit(11); }
        mem = (uint8_t *)rpcmem_alloc(RPCMEM_HEAP_ID_SYSTEM, RPCMEM_DEFAULT_FLAGS, (int)lay.total_bytes);
        if (!mem) { fprintf(stderr, "rpcmem_alloc %zu failed\n", lay.total_bytes); exit(12); }
        fd = rpcmem_to_fd(mem);
        rc = fastrpc_mmap(3, fd, mem, 0, (int)lay.total_bytes, FASTRPC_MAP_FD);
        if (rc) { fprintf(stderr, "fastrpc_mmap rc=0x%x\n", rc); exit(13); }
        mapped = true;
        rc = jitter_hvx_bind(h, fd, (int)lay.total_bytes, iw, ih, ow, oh, workers, corner);
        if (rc) { fprintf(stderr, "jitter_hvx_bind rc=0x%x\n", rc); exit(14); }
    }
    void close_all() {
        if (h) { jitter_hvx_close(h); h = 0; }
        if (mapped) { fastrpc_munmap(3, fd, mem, (int)lay.total_bytes); mapped = false; }
        if (mem) { rpcmem_free(mem); mem = nullptr; }
    }
    ~DspCase() { close_all(); }
};

static void run_scalar_ref(const struct jhvx_layout &L, const uint8_t *mem,
                           int head, int flags, const int j_q16[8],
                           int step_in, int step_out, std::vector<uint8_t> &out_ref) {
    const uint8_t *h8[8];
    for (int k = 0; k < 8; k++) h8[k] = mem + L.hist_off[(head - k + 8) & 7];
    std::vector<uint8_t> ds((size_t)L.in_w * L.in_h, 0), dc((size_t)L.in_w * L.in_h, 0);
    struct jhvx_mot_counts mc{};
    int locked = (flags & JHVX_FLAG_LOCKED_8F) != 0;
    int use_res = (flags & JHVX_FLAG_USE_RES_R8) != 0;
    int g_cam = (flags & JHVX_FLAG_FAST_MOTION) ? 255 : 0;
    if (locked && !g_cam) {
        jhvx_motion_rows(h8, L.in_w, 0, L.in_h, ds.data(), dc.data(), &mc);
        int frac = mc.total_cells ? (int)((mc.moved_raw_cells * 256u) / mc.total_cells) : 0;
        if (mc.tex_cells >= 12u) { int ft = (int)((mc.moved_tex_cells * 256u) / mc.tex_cells); if (ft > frac) frac = ft; }
        g_cam = frac <= 56 ? 0 : (frac >= 97 ? 255 : ((frac - 56) * 255) / (97 - 56));
    }
    struct jhvx_tap_lut luts[16];
    int jx[4] = {j_q16[0], j_q16[2], j_q16[4], j_q16[6]};
    int jy[4] = {j_q16[1], j_q16[3], j_q16[5], j_q16[7]};
    for (int py = 0; py < step_out; py++)
        for (int px = 0; px < step_out; px++)
            jhvx_build_phase_lut(&luts[py * step_out + px], px, py, step_in, step_out, jx, jy);
    out_ref.resize((size_t)L.out_w * L.out_h * 4u);
    jhvx_sr_rows(h8, mem + L.res_off, ds.data(), dc.data(), L.in_w, L.in_h, L.out_w, L.out_h,
                 0, L.out_h, step_in, step_out, luts, g_cam, use_res, locked, out_ref.data());
}

static void bench_mode(DspCase &d, const char *name, int head, int flags, const int j_q16[8], int runs, int *last_stamps) {
    int stamps[6] = {0};
    for (int w = 0; w < 5; w++) {
        int rc = jitter_hvx_run(d.h, head, flags, j_q16, 8, stamps, 6);
        if (rc) { fprintf(stderr, "%s warmup rc=0x%x\n", name, rc); exit(20); }
    }
    std::vector<double> wall_ms, dsp_ms, mot_ms, sr_ms, cache_ms;
    for (int r = 0; r < runs; r++) {
        double t0 = now_ms();
        int rc = jitter_hvx_run(d.h, head, flags, j_q16, 8, stamps, 6);
        double dt = now_ms() - t0;
        if (rc) { fprintf(stderr, "%s run rc=0x%x\n", name, rc); exit(21); }
        wall_ms.push_back(dt);
        dsp_ms.push_back(stamps[0] * 1e-3);
        mot_ms.push_back(stamps[1] * 1e-3);
        sr_ms.push_back(stamps[2] * 1e-3);
        cache_ms.push_back(stamps[3] * 1e-3);
    }
    std::sort(wall_ms.begin(), wall_ms.end());
    std::sort(dsp_ms.begin(), dsp_ms.end());
    std::sort(mot_ms.begin(), mot_ms.end());
    std::sort(sr_ms.begin(), sr_ms.end());
    std::sort(cache_ms.begin(), cache_ms.end());
    size_t mid = wall_ms.size() / 2;
    printf("%-34s | wall=%.3f ms | dsp=%.3f ms (mot=%.3f + sr=%.3f + cache=%.3f) | g_cam=%d zsm_skip=%d\n",
           name, wall_ms[mid], dsp_ms[mid], mot_ms[mid], sr_ms[mid], cache_ms[mid], stamps[4], stamps[5]);
    if (last_stamps) memcpy(last_stamps, stamps, sizeof(stamps));
}

int main(int argc, char **argv) {
    const std::string dir = (argc > 1) ? argv[1] : "/data/local/tmp/jt_hvx";
    const int runs = (argc > 2) ? atoi(argv[2]) : 30;
    const int which = (argc > 3) ? atoi(argv[3]) : 0;

    /* Load real Gloomwood 720p RGSS4 frames + 540p RGSS4 frames + HTP residuals + 1080p ground truth */
    std::vector<uint8_t> gw[4];
    for (int i = 0; i < 4; i++) {
        char buf[256]; snprintf(buf, sizeof(buf), "%s/gw_in_%02d.rgba", dir.c_str(), i);
        gw[i] = load_raw(buf, 1280ull * 720 * 4);
    }
    auto s540 = load_raw(dir + "/s540_raw4.rgba", 4ull * 960 * 540 * 4);
    auto truth1080 = load_raw(dir + "/truth_1080.rgba", 1920ull * 1080 * 4);
    auto res15 = load_raw(dir + "/htp_zsr15_gw.r8", 1920ull * 1080);
    auto res20 = load_raw(dir + "/htp_zsr20_s540.r8", 1920ull * 1080);

    /* Exact jitter offsets from staging/jitter_trial/gloomwood_live/spirv_jsr/meta.txt:
     * in_00: (+0.125,+0.375)=(+2,+6), in_01: (-0.125,-0.375)=(-2,-6), in_02: (+0.375,-0.125)=(+6,-2), in_03: (-0.375,+0.125)=(-6,+2) */
    const int j_gw[8]  = { 2,  6, -2, -6,  6, -2, -6,  2};
    const int j_540[8] = {-6,  2,  2,  6,  6, -2, -2, -6};

    if (which == 0 || which == 1) {
    printf("=== 1. HEXAGON v73 4-THREAD HVX: 720p -> 720p Jitter-SSAA (pre-Neuron+ clean reals) ===\n");
    {
        DspCase d;
        d.open(1280, 720, 1280, 720, 4, 0 /* MAX corner */);
        for (int k = 0; k < 4; k++) {
            memcpy(d.mem + d.lay.hist_off[k],     gw[3 - k].data(), d.lay.frame_bytes);
            memcpy(d.mem + d.lay.hist_off[k + 4], gw[3 - k].data(), d.lay.frame_bytes);
        }
        /* Wait: head=7 means h0=slot7=gw[0], h1=slot6=gw[1], h2=slot5=gw[2], h3=slot4=gw[3]! */
        bench_mode(d, "HVX 720p->720p SSAA [REST]",       7, JHVX_FLAG_LOCKED_8F, j_gw, runs, nullptr);
        std::vector<uint8_t> ref;
        run_scalar_ref(d.lay, d.mem, 7, JHVX_FLAG_LOCKED_8F, j_gw, 1, 1, ref);
        check_vs_ref("720p->720p REST", d.mem + d.lay.out_off, ref.data(), 1280, 720);

        bench_mode(d, "HVX 720p->720p SSAA [ZSM1 PAN]",   7, JHVX_FLAG_LOCKED_8F | JHVX_FLAG_FAST_MOTION, j_gw, runs, nullptr);

        /* Also test Jitter-Aware Neuron+ Motion Bridge on real Gloomwood consecutive RGSS4 pair (gw[0], gw[1])! */
        printf("\n=== 2. HEXAGON v73 4-THREAD HVX: Jitter-Aware Neuron+ Motion Bridge (ZSM1, 1/16-px) ===\n");
        int bst[8] = {0};
        /* Warmup + measure 30 runs on real Gloomwood rest pair (slot 7 = gw[0] j=(+2,+6), slot 6 = gw[1] j=(-2,-6) -> dJ=(-4,-12)/16) */
        for (int w = 0; w < 5; w++) jitter_hvx_bridge(d.h, 7, 6, 2, 6, -2, -6, bst, 8);
        std::vector<double> b_us;
        for (int r = 0; r < runs; r++) {
            jitter_hvx_bridge(d.h, 7, 6, 2, 6, -2, -6, bst, 8);
            b_us.push_back(bst[0] * 1e-3);
        }
        std::sort(b_us.begin(), b_us.end());
        printf("  Gloomwood 720p REST pair (dJ=(-4,-12)/16): HVX=%.3f ms (total=%.3f ms) | HUD=%d rest3D=%d move3D=%d | SAD(0)=%.2f -> SAD(dJ)=%.2f | zsm1_flags=%d\n",
               b_us[b_us.size() / 2], bst[1] * 1e-3, bst[2], bst[3], bst[4],
               bst[5] * 0.01, bst[6] * 0.01, bst[7]);

        /* Verify algebraic warp cancellation on a moving block (e.g. true velocity v=(+64, -32) q16 = (+4.0, -2.0) px) */
        int vtx, vty, wax, way, wbx, wby;
        int raw_dx = 64 + (2 - (-2)), raw_dy = -32 + (6 - (-6));
        jhvx_dejit_warp_q16(raw_dx, raw_dy, 2, 6, -2, -6, 128, &vtx, &vty, &wax, &way, &wbx, &wby);
        printf("  Warp algebra check (alpha=0.5, v_true=(+64,-32)/16): recovered v=(%d,%d)/16, warpA=(%d,%d)/16, warpB=(%d,%d)/16 [%s]\n",
               vtx, vty, wax, way, wbx, wby, (vtx == 64 && vty == -32) ? "EXACT" : "MISMATCH");

        /* Simulated camera pan: shift gw[1] horizontally by +8 px into slot 5 and re-run bridge! */
        uint8_t *pan_dst = d.mem + d.lay.hist_off[5];
        for (int y = 0; y < 720; y++) {
            const uint8_t *src_r = gw[1].data() + (size_t)y * 1280 * 4;
            uint8_t *dst_r = pan_dst + (size_t)y * 1280 * 4;
            for (int x = 0; x < 1280; x++) {
                int sx = (x + 8 < 1280) ? (x + 8) : 1279;
                memcpy(dst_r + x * 4, src_r + sx * 4, 4);
            }
        }
        jitter_hvx_bridge(d.h, 7, 5, 2, 6, -2, -6, bst, 8);
        printf("  Gloomwood 720p PAN (+8px) pair:           HVX=%.3f ms | HUD=%d rest3D=%d move3D=%d | SAD(0)=%.2f SAD(dJ)=%.2f | zsm1_flags=%d (CAM=%d)\n",
               bst[0] * 1e-3, bst[2], bst[3], bst[4], bst[5] * 0.01, bst[6] * 0.01, bst[7], (bst[7] & JHVX_ZSM1_CAM) != 0);
        /* Prove ZSM1 flag automatically triggers zero-motion-scan bypass inside jitter_hvx_run! */
        bench_mode(d, "HVX 720p->720p [AUTO ZSM1 CAM]",   7, JHVX_FLAG_LOCKED_8F | JHVX_FLAG_USE_ZSM1, j_gw, runs, nullptr);
    }
    }

    if (which == 0 || which == 2) {
    printf("\n=== 3. HEXAGON v73 4-THREAD HVX: 540p -> 1080p Jitter-SR + HTP ZSR2 R8 Residual ===\n");
    {
        DspCase d;
        d.open(960, 540, 1920, 1080, 4, 0);
        for (int k = 0; k < 4; k++) {
            memcpy(d.mem + d.lay.hist_off[k],     s540.data() + (size_t)k * d.lay.frame_bytes, d.lay.frame_bytes);
            memcpy(d.mem + d.lay.hist_off[k + 4], s540.data() + (size_t)k * d.lay.frame_bytes, d.lay.frame_bytes);
        }
        memcpy(d.mem + d.lay.res_off, res20.data(), 1920ull * 1080);

        bench_mode(d, "HVX 540p->1080p + ZSR2 [REST]",   7, JHVX_FLAG_LOCKED_8F | JHVX_FLAG_USE_RES_R8, j_540, runs, nullptr);
        double psnr_rest = calc_psnr(d.mem + d.lay.out_off, truth1080.data(), 1920, 1080, 8);
        std::vector<uint8_t> ref;
        run_scalar_ref(d.lay, d.mem, 7, JHVX_FLAG_LOCKED_8F | JHVX_FLAG_USE_RES_R8, j_540, 1, 2, ref);
        check_vs_ref("540p->1080p REST", d.mem + d.lay.out_off, ref.data(), 1920, 1080);

        bench_mode(d, "HVX 540p->1080p + ZSR2 [PAN]",    7, JHVX_FLAG_LOCKED_8F | JHVX_FLAG_USE_RES_R8 | JHVX_FLAG_FAST_MOTION, j_540, runs, nullptr);
        bench_mode(d, "HVX 540p->1080p ZSR2 ONLY",       7, JHVX_FLAG_USE_RES_R8, j_540, runs, nullptr);
        double psnr_spatial = calc_psnr(d.mem + d.lay.out_off, truth1080.data(), 1920, 1080, 8);
        printf("  [PSNR 540p->1080p vs 1080p truth] HVX Spatial+HTP_ZSR2=%.2f dB -> HVX Hybrid Jitter-SR+ZSR2=%.2f dB (+%.2f dB)\n",
               psnr_spatial, psnr_rest, psnr_rest - psnr_spatial);
    }
    }

    if (which == 0 || which == 3) {
    printf("\n=== 4. HEXAGON v73 4-THREAD HVX: 720p -> 1080p Jitter-SR + HTP ZSR1 R8 Residual ===\n");
    {
        DspCase d;
        d.open(1280, 720, 1920, 1080, 4, 0);
        for (int k = 0; k < 4; k++) {
            memcpy(d.mem + d.lay.hist_off[k],     gw[3 - k].data(), d.lay.frame_bytes);
            memcpy(d.mem + d.lay.hist_off[k + 4], gw[3 - k].data(), d.lay.frame_bytes);
        }
        memcpy(d.mem + d.lay.res_off, res15.data(), 1920ull * 1080);

        bench_mode(d, "HVX 720p->1080p + ZSR1 [REST]",   7, JHVX_FLAG_LOCKED_8F | JHVX_FLAG_USE_RES_R8, j_gw, runs, nullptr);
        std::vector<uint8_t> ref;
        run_scalar_ref(d.lay, d.mem, 7, JHVX_FLAG_LOCKED_8F | JHVX_FLAG_USE_RES_R8, j_gw, 2, 3, ref);
        check_vs_ref("720p->1080p REST", d.mem + d.lay.out_off, ref.data(), 1920, 1080);

        bench_mode(d, "HVX 720p->1080p + ZSR1 [PAN]",    7, JHVX_FLAG_LOCKED_8F | JHVX_FLAG_USE_RES_R8 | JHVX_FLAG_FAST_MOTION, j_gw, runs, nullptr);
    }
    }

    return 0;
}
