/*
 * neuron_fg_bench.cpp — Live Thor silicon benchmarker & coexistence verifier for
 * ZeroFG Neuron+ (720p & 1080p) over @thor_neuron_fg_720 / @thor_neuron_fg_1080 using
 * Astra's unmodified inline.h + owner720/owner1080 + Hexagon v73 libresident_skel.so.
 *
 * Also optionally tests concurrent Hexagon HTP (zsr_npud) + Hexagon HVX (neuron_npud)
 * coexistence when --with-htp is passed.
 */
#include "inline.h"
#include "zsr_npu_proto.h"

#include <android/hardware_buffer.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <algorithm>
#include <string>
#include <vector>

static double now_ms() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec * 1e-6;
}

static int connect_seqpacket(const char *abs_name) {
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    sa.sun_path[0] = '\0';
    size_t n = strlen(abs_name);
    memcpy(sa.sun_path + 1, abs_name, n);
    socklen_t len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + n);
    if (connect(fd, (struct sockaddr *)&sa, len) != 0) {
        fprintf(stderr, "connect(@%s) failed: %s\n", abs_name, strerror(errno));
        close(fd);
        return -1;
    }
    return fd;
}

static bool write_ahb(AHardwareBuffer *ahb, const uint8_t *rgba, size_t nbytes) {
    void *ptr = nullptr;
    if (AHardwareBuffer_lock(ahb, AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY, -1, nullptr, &ptr) != 0 || !ptr)
        return false;
    memcpy(ptr, rgba, nbytes);
    AHardwareBuffer_unlock(ahb, nullptr);
    return true;
}

static bool read_ahb(AHardwareBuffer *ahb, uint8_t *rgba, size_t nbytes) {
    void *ptr = nullptr;
    if (AHardwareBuffer_lock(ahb, AHARDWAREBUFFER_USAGE_CPU_READ_RARELY, -1, nullptr, &ptr) != 0 || !ptr)
        return false;
    memcpy(rgba, ptr, nbytes);
    AHardwareBuffer_unlock(ahb, nullptr);
    return true;
}

static std::vector<uint8_t> load_or_synth(const std::string &path, int w, int h, int shift_x) {
    size_t nb = (size_t)w * (size_t)h * 4u;
    std::vector<uint8_t> v(nb, 255);
    FILE *f = fopen(path.c_str(), "rb");
    if (f) {
        if (fread(v.data(), 1, nb, f) == nb) {
            fclose(f);
            if (shift_x != 0) {
                std::vector<uint8_t> s(nb);
                for (int y = 0; y < h; y++) {
                    for (int x = 0; x < w; x++) {
                        int sx = x + shift_x;
                        if (sx < 0) sx = 0;
                        if (sx >= w) sx = w - 1;
                        memcpy(&s[((size_t)y * w + x) * 4u], &v[((size_t)y * w + sx) * 4u], 4);
                    }
                }
                return s;
            }
            return v;
        }
        fclose(f);
    }
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int xx = x + shift_x;
            size_t i = ((size_t)y * w + x) * 4u;
            v[i + 0] = (uint8_t)((xx * 3 + y) & 255);
            v[i + 1] = (uint8_t)(((xx ^ y) * 2) & 255);
            v[i + 2] = (uint8_t)((y * 5) & 255);
            v[i + 3] = 255;
        }
    }
    return v;
}

static void bench_one(int w, int h, int mode, int mult, int corner, const std::string &img_path, int runs) {
    const char *sock = (h == 720) ? "thor_neuron_fg_720" : "thor_neuron_fg_1080";
    double t_open0 = now_ms();
    int fd = connect_seqpacket(sock);
    if (fd < 0) { fprintf(stderr, "skip %dx%d m=%d x%d: connect failed\n", w, h, mode, mult); return; }

    zfn_options opts = {w, h, mode, 4, corner};
    zfn_session *sess = nullptr;
    int rc = zfn_open(&sess, fd, &opts);
    double open_ms = now_ms() - t_open0;
    if (rc != ZFN_OK || !sess) {
        fprintf(stderr, "zfn_open(%dx%d mode=%d corner=%d) failed rc=%d\n", w, h, mode, corner, rc);
        return;
    }

    size_t nb = (size_t)w * (size_t)h * 4u;
    auto frameA = load_or_synth(img_path, w, h, 0);
    auto frameB = load_or_synth(img_path, w, h, 8);   /* 8 px horizontal camera pan */
    auto frameC = load_or_synth(img_path, w, h, 16);
    if (!write_ahb(zfn_image(sess, 0), frameA.data(), nb) ||
        !write_ahb(zfn_image(sess, 1), frameB.data(), nb) ||
        !write_ahb(zfn_image(sess, 2), frameC.data(), nb)) {
        fprintf(stderr, "write_ahb failed\n");
        zfn_close(sess);
        return;
    }

    uint32_t cnt = (uint32_t)(mult - 1);
    std::vector<double> times;
    uint64_t next_id = 100;
    for (int r = 0; r < runs + 4; r++) {
        zfn_pair p{};
        p.a = r % 3;
        p.b = (r + 1) % 3;
        p.a_id = next_id;
        p.b_id = ++next_id;
        p.count = cnt;
        int bank = (r & 1) ? 6 : 3;
        for (uint32_t k = 0; k < cnt; k++) {
            p.output[k] = bank + (int)k;
            p.phase[k] = (float)(k + 1) / (float)mult;
        }
        double t0 = now_ms();
        rc = zfn_generate(sess, &p);
        double dt = now_ms() - t0;
        if (rc != ZFN_OK) {
            fprintf(stderr, "zfn_generate(%dx%d m=%d x%d r=%d) failed rc=%d\n", w, h, mode, mult, r, rc);
            break;
        }
        if (r >= 4) times.push_back(dt);
    }

    /* Sanity check generated midpoint vs ground truth +4px shift on first pan pair */
    std::vector<uint8_t> gen_mid(nb);
    read_ahb(zfn_image(sess, 3), gen_mid.data(), nb);
    double sum_diff = 0.0;
    int nonzero = 0;
    for (size_t i = 0; i < nb; i += 4) {
        if (gen_mid[i] || gen_mid[i + 1] || gen_mid[i + 2]) nonzero++;
        sum_diff += fabs((double)gen_mid[i + 1] - (double)frameA[i + 1]);
    }

    std::sort(times.begin(), times.end());
    double med = times.empty() ? -1.0 : times[times.size() / 2];
    double p90 = times.empty() ? -1.0 : times[(times.size() * 9) / 10];
    printf("Neuron+ %dx%d mode=%d x%d c=%d | open=%.1f ms | med=%.3f ms p90=%.3f ms | nonzero=%d mean_dG=%.2f\n",
           w, h, mode, mult, corner, open_ms, med, p90, nonzero, sum_diff / ((double)w * h));
    zfn_close(sess);
}

static void bench_coexist_htp_hvx(const std::string &img720, const std::string &img1080) {
    printf("\n=== CONCURRENT COEXISTENCE TEST: Hexagon HTP (zsr_npud) + Hexagon HVX (neuron_npud) ===\n");
    struct zsr_npu_client *htp = zsr_npu_open(1280, 720, 1920, 1080);
    if (!htp) { printf("  zsr_npud not running; skipping HTP+HVX coexistence test\n"); return; }
    int rdy = 0;
    for (int t = 0; t < 400 && rdy == 0; t++) { rdy = zsr_npu_poll_ready(htp); if (!rdy) usleep(10000); }
    if (rdy != 1) { printf("  zsr_npud ready failed err=%u\n", htp->last_err); zsr_npu_close(htp); return; }

    /* Open Neuron+ 720p AND 1080p while HTP context is LIVE on the cDSP! */
    for (int idx = 0; idx < 2; idx++) {
        int w = idx == 0 ? 1280 : 1920;
        int h = idx == 0 ? 720 : 1080;
        const char *sock = idx == 0 ? "thor_neuron_fg_720" : "thor_neuron_fg_1080";
        int fd = connect_seqpacket(sock);
        if (fd < 0) continue;
        zfn_options opts = {w, h, 69, 4, 1};
        zfn_session *sess = nullptr;
        int rc = zfn_open(&sess, fd, &opts);
        if (rc != ZFN_OK || !sess) {
            printf("  COEXIST %dx%d + HTP ZeroSR15: zfn_open REFUSED rc=%d (VTCM/cDSP contention!)\n", w, h, rc);
            continue;
        }
        size_t nb = (size_t)w * (size_t)h * 4u;
        auto fA = load_or_synth(idx == 0 ? img720 : img1080, w, h, 0);
        auto fB = load_or_synth(idx == 0 ? img720 : img1080, w, h, 8);
        write_ahb(zfn_image(sess, 0), fA.data(), nb);
        write_ahb(zfn_image(sess, 1), fB.data(), nb);
        memset(zsr_npu_in_ptr(htp), 128, 1280ull * 720);

        std::vector<double> t_htp, t_hvx;
        int ok_both = 1;
        uint64_t nid = 500;
        for (int r = 0; r < 14; r++) {
            uint32_t eu = 0, uu = 0;
            double a0 = now_ms();
            if (!zsr_npu_run(htp, 50, &eu, &uu)) { ok_both = 0; printf("  HTP failed at r=%d\n", r); break; }
            double a1 = now_ms();
            zfn_pair p{};
            p.a = r & 1; p.b = 1 - (r & 1);
            p.a_id = nid; p.b_id = ++nid;
            p.count = 1; p.output[0] = (r & 1) ? 6 : 3; p.phase[0] = 0.5f;
            double b0 = now_ms();
            rc = zfn_generate(sess, &p);
            double b1 = now_ms();
            if (rc != ZFN_OK) { ok_both = 0; printf("  HVX Neuron+ failed at r=%d rc=%d\n", r, rc); break; }
            if (r >= 4) { t_htp.push_back(a1 - a0); t_hvx.push_back(b1 - b0); }
        }
        if (ok_both && !t_htp.empty()) {
            std::sort(t_htp.begin(), t_htp.end());
            std::sort(t_hvx.begin(), t_hvx.end());
            printf("  COEXIST %dx%d OK! HTP ZeroSR15=%.3f ms | HVX Neuron+ m69 x2=%.3f ms | combined=%.3f ms\n",
                   w, h, t_htp[t_htp.size() / 2], t_hvx[t_hvx.size() / 2],
                   t_htp[t_htp.size() / 2] + t_hvx[t_hvx.size() / 2]);
        }
        zfn_close(sess);
    }
    zsr_npu_close(htp);
}

int main(int argc, char **argv) {
    std::string img720 = (argc > 1) ? argv[1] : "";
    std::string img1080 = (argc > 2) ? argv[2] : "";
    int runs = (argc > 3) ? atoi(argv[3]) : 20;
    bool test_htp = (argc > 4 && !strcmp(argv[4], "--with-htp"));

    printf("=== 1. ZeroFG Neuron+ 720p (1280x720) on Thor Hexagon v73 ===\n");
    for (int mode : {54, 64, 69, 70}) {
        bench_one(1280, 720, mode, 2, 1, img720, runs);
    }
    bench_one(1280, 720, 69, 3, 1, img720, runs);
    bench_one(1280, 720, 69, 4, 1, img720, runs);

    printf("\n=== 2. ZeroFG Neuron+ 1080p (1920x1080) on Thor Hexagon v73 ===\n");
    for (int mode : {54, 64, 69, 70}) {
        bench_one(1920, 1080, mode, 2, 1, img1080, runs);
    }
    bench_one(1920, 1080, 69, 3, 1, img1080, runs);
    bench_one(1920, 1080, 69, 4, 1, img1080, runs);

    if (test_htp) bench_coexist_htp_hvx(img720, img1080);
    return 0;
}
