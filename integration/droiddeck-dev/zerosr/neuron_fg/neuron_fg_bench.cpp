/*
 * neuron_fg_bench.cpp — Live Thor silicon benchmarker for
 * ZeroFG Neuron+ (720p & 1080p) over @thor_neuron_fg_720 / @thor_neuron_fg_1080 using
 * Astra's unmodified inline.h + owner720/owner1080 + Hexagon v73 libresident_skel.so.
 */
#include "inline.h"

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
    if (!path.empty()) {   /* no path asks for the pattern */
        FILE *f = fopen(path.c_str(), "rb");
        bool ok = f && fread(v.data(), 1, nb, f) == nb;
        if (f) fclose(f);
        if (!ok) { fprintf(stderr, "cannot read %dx%d RGBA from %s\n", w, h, path.c_str()); exit(2); }
        if (shift_x == 0) return v;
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

static bool bench_one(int w, int h, int mode, int mult, int corner, const std::string &img_path, int runs) {
    const char *sock = (h == 720) ? "thor_neuron_fg_720" : "thor_neuron_fg_1080";
    double t_open0 = now_ms();
    int fd = connect_seqpacket(sock);
    if (fd < 0) { fprintf(stderr, "skip %dx%d m=%d x%d: connect failed\n", w, h, mode, mult); return false; }

    zfn_options opts = {w, h, mode, 4, corner};
    zfn_session *sess = nullptr;
    int rc = zfn_open(&sess, fd, &opts);
    double open_ms = now_ms() - t_open0;
    if (rc != ZFN_OK || !sess) {
        fprintf(stderr, "zfn_open(%dx%d mode=%d corner=%d) failed rc=%d\n", w, h, mode, corner, rc);
        return false;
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
        return false;
    }

    /* The first pair pans 8 px, so its first output lies 8 / mult px on (x3: to the nearest pixel). */
    auto truth = load_or_synth(img_path, w, h, (int)lround(8.0 / mult));
    std::vector<uint8_t> gen_mid(nb);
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
        if (r == 0) read_ahb(zfn_image(sess, 3), gen_mid.data(), nb);
        if (r >= 4) times.push_back(dt);
    }

    double sum_diff = 0.0;
    int nonzero = 0;
    for (size_t i = 0; i < nb; i += 4) {
        if (gen_mid[i] || gen_mid[i + 1] || gen_mid[i + 2]) nonzero++;
        sum_diff += fabs((double)gen_mid[i + 1] - (double)truth[i + 1]);
    }

    std::sort(times.begin(), times.end());
    double med = times.empty() ? -1.0 : times[times.size() / 2];
    double p90 = times.empty() ? -1.0 : times[(times.size() * 9) / 10];
    printf("Neuron+ %dx%d mode=%d x%d c=%d | open=%.1f ms | med=%.3f ms p90=%.3f ms | nonzero=%d mean_dG=%.2f\n",
           w, h, mode, mult, corner, open_ms, med, p90, nonzero, sum_diff / ((double)w * h));
    zfn_close(sess);
    return rc == ZFN_OK;
}

int main(int argc, char **argv) {
    std::string img720 = (argc > 1) ? argv[1] : "";
    std::string img1080 = (argc > 2) ? argv[2] : "";
    int runs = (argc > 3) ? atoi(argv[3]) : 20;

    bool ok = true;
    printf("=== 1. ZeroFG Neuron+ 720p (1280x720) on Thor Hexagon v73 ===\n");
    for (int mode : {54, 64, 69, 70}) {
        ok &= bench_one(1280, 720, mode, 2, 1, img720, runs);
    }
    ok &= bench_one(1280, 720, 69, 3, 1, img720, runs);
    ok &= bench_one(1280, 720, 69, 4, 1, img720, runs);

    printf("\n=== 2. ZeroFG Neuron+ 1080p (1920x1080) on Thor Hexagon v73 ===\n");
    for (int mode : {54, 64, 69, 70}) {
        ok &= bench_one(1920, 1080, mode, 2, 1, img1080, runs);
    }
    ok &= bench_one(1920, 1080, 69, 3, 1, img1080, runs);
    ok &= bench_one(1920, 1080, 69, 4, 1, img1080, runs);

    return ok ? 0 : 1;
}
