// Replay recorded 1280x720 RGBA frames through the resident worker, one FastRPC call a pair, as the app does (cache per pair).
// neuron_replay FILE FIRST N GAP COUNT MODE WORKERS CORNER PASSES CACHE(pair|session) [OUT.rgba] [TRACE.txt]
// GAP frames lie between A and B: with GAP 2 and COUNT 1 the hidden middle frame is the truth.
#include "planes.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <time.h>
#include <vector>
using namespace zr;
static uint64_t mono() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return uint64_t(t.tv_sec) * 1000000000 + t.tv_nsec;
}
static uint64_t hash(const uint8_t* p, size_t n) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; i += 8) {
        uint64_t w;
        memcpy(&w, p + i, 8);
        h = (h ^ w) * 1099511628211ull;
        h ^= h >> 29;
    }
    return h;
}
// Catmull-Rom, 720p to the worker's size. Same picture for every build, so costs and results compare.
static void enlarge(const uint8_t* s, uint8_t* d) {
    if (H == 720) {
        memcpy(d, s, bytes);
        return;
    }
    constexpr int w = 1280, h = 720;
    std::vector<float> t(size_t(W) * h * 3);
    auto k = [](float x, float* c) {
        c[0] = ((-.5f * x + 1) * x - .5f) * x;
        c[1] = (1.5f * x - 2.5f) * x * x + 1;
        c[2] = ((-1.5f * x + 2) * x + .5f) * x;
        c[3] = (.5f * x - .5f) * x * x;
    };
    for (int x = 0; x < W; x++) {
        float u = (x + .5f) * w / W - .5f, f = std::floor(u), c[4];
        k(u - f, c);
        int q[4];
        for (int i = 0; i < 4; i++) q[i] = std::clamp(int(f) + i - 1, 0, w - 1) * 4;
        for (int y = 0; y < h; y++) {
            auto r = s + size_t(y) * w * 4;
            auto o = &t[(size_t(y) * W + x) * 3];
            for (int b = 0; b < 3; b++) o[b] = c[0] * r[q[0] + b] + c[1] * r[q[1] + b] + c[2] * r[q[2] + b] + c[3] * r[q[3] + b];
        }
    }
    for (int y = 0; y < H; y++) {
        float v = (y + .5f) * h / H - .5f, f = std::floor(v), c[4];
        k(v - f, c);
        const float* r[4];
        for (int i = 0; i < 4; i++) r[i] = &t[size_t(std::clamp(int(f) + i - 1, 0, h - 1)) * W * 3];
        for (int x = 0; x < W; x++) {
            for (int b = 0; b < 3; b++) {
                int i = x * 3 + b;
                float a = c[0] * r[0][i] + c[1] * r[1][i] + c[2] * r[2][i] + c[3] * r[3][i];
                d[b] = uint8_t(std::clamp(a + .5f, 0.f, 255.f));
            }
            d[3] = 255;
            d += 4;
        }
    }
}
int main(int c, char** v) {
    try {
        if (c < 11) return 2;
        const int first = atoi(v[2]), n = atoi(v[3]), gap = atoi(v[4]), count = atoi(v[5]), mode = atoi(v[6]), workers = atoi(v[7]),
                  corner = atoi(v[8]), passes = atoi(v[9]);
        const bool pair = !strcmp(v[10], "pair");
        FILE* out = c > 11 && strcmp(v[11], "-") ? fopen(v[11], "wb") : nullptr;
        FILE* trace = c > 12 ? fopen(v[12], "w") : nullptr;
        constexpr size_t raw = 1280 * 720 * 4;
        std::vector<uint8_t> all(size_t(n) * bytes), one(raw);
        FILE* f = fopen(v[1], "rb");
        if (!f || fseeko(f, off_t(first) * raw, SEEK_SET)) return 3;
        for (int i = 0; i < n; i++) {
            if (fread(one.data(), 1, raw, f) != raw) return 3;
            enlarge(one.data(), &all[size_t(i) * bytes]);
        }
        fclose(f);
        remote_rpc_control_unsigned_module u{};
        u.domain = 3;
        u.enable = 1;
        require_ok(remote_session_control(DSPRPC_CONTROL_UNSIGNED_MODULE, &u, sizeof(u)), "session");
        remote_handle64 h = 0;
        require_ok(resident_open(resident_URI "&_dom=cdsp", &h), "open");
        {
            Planes planes;
            planes.bind(h, workers, corner);
            require_ok(resident_cache(h, pair ? int(Schedule::pair_cache) : atoi(v[10]) ? atoi(v[10]) : H == 720 ? 3 : 18), "cache");
            std::vector<uint8_t> got(bytes);
            uint32_t word = 0;
            {
                int d = count + 1;
                word = d;
                for (int k = 0; k < count; k++) word |= uint32_t(k + 1) << (8 + 8 * k);
            }
            for (int p = 0; p < passes; p++)
                for (int start = 0; start < gap; start++) {
                    int slot = 0;
                    for (int i = start; i + gap < n; i += gap, slot++) {
                        auto o = Planes::order(slot);
                        if (!slot) planes.buffers[o[0]].transfer(&all[size_t(i) * bytes], true);
                        planes.buffers[o[1]].transfer(&all[size_t(i + gap) * bytes], true);
                        int m[11]{};
                        uint64_t t = mono();
                        int rc = resident_timed(h, slot, mode, word, o.data(), 2 + count, m, 11);
                        double ms = (mono() - t) / 1e6;
                        require_ok(rc, "generate");
                        uint64_t sum = 0;
                        for (int k = 0; k < count; k++) {
                            planes.buffers[o[2 + k]].transfer(got.data(), false);
                            sum = sum * 31 + hash(got.data(), bytes);
                            if (out && !p) fwrite(got.data(), 1, bytes, out);
                        }
                        auto us = [&](int k) { return (m[k] - (k ? m[k - 1] : 0)) / 19.2; };
                        // pass pair | total host ms | DSP us: input, prepare, search+fit, plan, draw, flush | cut | hash
                        printf("R %d %d %.3f %.0f %.0f %.0f %.0f %.0f %.0f %d %016llx\n", p, first + i, ms, us(0), us(1), us(2), us(3),
                               us(4), us(5), m[10], (unsigned long long)sum);
#ifdef ZR_TRACE
                        if (trace) {
                            std::vector<int> q(4 * 400);
                            int used = 0;
                            require_ok(resident_trace(h, q.data(), int(q.size()), &used), "trace");
                            for (int k = 0; k < used; k++)
                                fprintf(trace, "%d %d %d %x %d %d %d\n", p, first + i, k, q[4 * k], q[4 * k + 1], q[4 * k + 2],
                                        q[4 * k + 3]);
                        }
#else
                        (void)trace;
#endif
                    }
                }
        }
        if (out) fclose(out);
        if (trace) fclose(trace);
        resident_close(h);
        return 0;
    } catch (const std::exception& e) {
        fprintf(stderr, "bench: %s\n", e.what());
        return 1;
    }
}
