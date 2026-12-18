// CPU-only A/B. Supply an unmodified reference header as unfold_before.h.
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <sched.h>
#define unfold_zsr15 before15
#define unfold_zsr20 before20
#include "unfold_before.h"
#undef unfold_zsr15
#undef unfold_zsr20
#undef ZSR_UNFOLD_H
#include "zsr_unfold.h"

enum { bytes = 1920 * 1080, rounds = 31, calls = 16 };
typedef void (*unfold)(const uint8_t *, uint32_t, uint32_t, uint8_t *);
static struct {
    _Alignas(4096) uint8_t input[bytes], output[bytes], ref[bytes];
} pair[2];

static uint64_t now_ns(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) exit(2);
    return (uint64_t)t.tv_sec * 1000000000ULL + t.tv_nsec;
}

static int cmp(const void *ap, const void *bp) {
    const uint64_t a = *(const uint64_t *)ap, b = *(const uint64_t *)bp;
    return (a > b) - (a < b);
}

static void measure(int side, unfold before, unfold after) {
    const int h = 1080 / side, w = 1920 / side;
    const unfold fn[2] = {before, after};
    uint64_t timing[2][rounds];
    int migrations = 0;
    for (int k = 0; k < 2; ++k) {
        for (int y = 0; y < 1080; ++y) for (int x = 0; x < 1920; ++x) {
            int offset = ((y / side) * w + x / side) * side * side + (y % side) * side + x % side;
            pair[k].ref[y * 1920 + x] = pair[k].input[offset];
        }
        for (int i = 0; i < 2; ++i) {
            memset(pair[k].output, 0, bytes);
            fn[i](pair[k].input, h, w, pair[k].output);
            if (memcmp(pair[k].output, pair[k].ref, bytes)) {
                fprintf(stderr, "mismatch side=%d variant=%d\n", side, i);
                exit(1);
            }
        }
    }
    for (int r = -2; r < rounds; ++r) for (int j = 0; j < 2; ++j) {
        const int i = (j + r + 2) % 2, cpu = sched_getcpu();
        const uint64_t start = now_ns();
        for (int it = 0; it < calls; ++it)
            fn[i](pair[it % 2].input, h, w, pair[it % 2].output);
        const uint64_t ns = now_ns() - start;
        if (cpu != sched_getcpu()) migrations++;
        if (r >= 0) timing[i][r] = ns / calls;
    }
    printf("side=%d cpu=%d block_migrations=%d\n", side, sched_getcpu(), migrations);
    for (int i = 0; i < 2; ++i) {
        qsort(timing[i], rounds, sizeof(uint64_t), cmp);
        printf("%s median_us=%.2f p90_us=%.2f\n", i ? "after" : "before",
               timing[i][rounds / 2] / 1e3, timing[i][rounds * 9 / 10] / 1e3);
    }
}

int main(void) {
    uint32_t seed = 73;
    for (int k = 0; k < 2; ++k) for (int i = 0; i < bytes; ++i) {
        seed = seed * 1664525u + 1013904223u;
        pair[k].input[i] = seed >> 24;
    }
    measure(3, before15, unfold_zsr15);
    measure(4, before20, unfold_zsr20);
    puts("PASS");
}
