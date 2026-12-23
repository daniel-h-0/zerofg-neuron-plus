// Review rv1219-native: pins three behaviours of compositor/jitter_verify.h
// at f3195d1f that the review reports as design notes, not faults. Every
// assertion describes what the header does today; a later change that alters
// one of them should be a decision, not an accident.
//   N-V1  a picture that moves against its labels (gain -1 on
//         both axes) votes LOW and ends in AUTO-SKIP, the verdict for "the
//         game's own TAA absorbs the jitter"; with detection off it is never
//         DEAD and level 1 keeps its provisional lock on it.
//   N-V2  a gain between 0.35 and 0.55 (or above 1.45) never votes: level 1
//         keeps the provisional lock, level 2 never locks.
//   N-V3  one back-off counter serves both classes: after a class 1 DEAD
//         whose window held a 300-draw frame, class 0 frames at 300 draws wait
//         out the back-off.
//
//   g++ -std=c++17 -O2 -I.. verify_bounds_test.cpp -o t && ./t
#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>
#include "compositor/jitter_verify.h"

static const float JX[4] = {0.125f, -0.375f, -0.125f, 0.375f};
static const float JY[4] = {0.375f, 0.125f, -0.375f, -0.125f};

// A textured RGBA8 crop whose content is displaced by gain * label.
static std::vector<uint8_t> crop(double sx, double sy, bool flat) {
    std::vector<uint8_t> p(JSR_PROBE_N * 4);
    for (int y = 0; y < JSR_PROBE_H; ++y)
        for (int x = 0; x < JSR_PROBE_W; ++x) {
            const double u = x - sx, v = y - sy;
            double l = flat ? 128.0 : 128.0 + 55.0 * std::sin(0.35 * u + 0.21 * v) + 35.0 * std::sin(0.29 * v - 0.17 * u);
            const uint8_t c = (uint8_t)std::lround(l < 0 ? 0 : l > 255 ? 255 : l);
            uint8_t *q = &p[(size_t)(y * JSR_PROBE_W + x) * 4];
            q[0] = q[1] = q[2] = c; q[3] = 255;
        }
    return p;
}

struct Run { int pass = 0, skip = 0, dead = 0, windows = 0; };

// Push `windows` five-frame windows of a still picture moving by gain * label.
static Run push(jsr_verify *v, uint64_t *fidx, double gain, uint32_t draws, int windows, int guard, int detect,
                bool flat = false) {
    Run r;
    for (int w = 0; w < windows; ++w)
        for (int k = 0; k < 5; ++k) {
            const int ph = (int)(*fidx % 4);
            auto px = crop(gain * JX[ph], gain * JY[ph], flat);
            jsr_probe_result out;
            const int e = jsr_verify_push(v, (*fidx)++, JX[ph], JY[ph], draws, px.data(), JSR_PROBE_RGBA8, 1.0, guard,
                                          detect, 0, &out);
            r.pass += e == JSR_EVENT_PASS; r.skip += e == JSR_EVENT_SKIP; r.dead += e == JSR_EVENT_DEAD;
            if (k == 4) ++r.windows;
        }
    return r;
}

static void admit_run(jsr_verify *v, uint32_t draws) {
    for (unsigned i = 0; i < JITTER_SHM_RING; ++i) jsr_verify_admit(v, i ? JSR_ADVANCE : JSR_RESTART, draws);
}

static jsr_verify V;

int main() {
    uint64_t f = 1000;
    // Control: gain 1 passes in two windows.
    jsr_verify_reset(&V);
    Run r = push(&V, &f, 1.0, 300, 2, 1, 1);
    assert(r.pass == 1 && V.verdict == JSR_VERIFY_PASS);

    // N-V1: gain -1 with detection on: AUTO-SKIP after 15 windows.
    jsr_verify_reset(&V);
    r = push(&V, &f, -1.0, 300, 15, 1, 1);
    assert(r.skip == 1 && V.verdict == JSR_VERIFY_SKIP);
    std::printf("N-V1 gain -1, detection on: AUTO-SKIP after %d windows (logged as native TAA)\n", r.windows);
    // Detection off: never DEAD, no verdict, and level 1 keeps the provisional lock.
    jsr_verify_reset(&V);
    r = push(&V, &f, -1.0, 300, 40, 1, 0);
    assert(!r.skip && !r.dead && !r.pass && V.verdict == JSR_VERIFY_NONE && !V.dead_told);
    admit_run(&V, 300);
    int hold = -1;
    assert(jsr_verify_lock(&V, 1, 1, &hold) == 1 && hold == JSR_HOLD_NONE);
    std::printf("N-V1 gain -1, detection off: 40 windows, no verdict, level 1 locked on the mirrored picture\n");

    // N-V2: gain 0.45 never votes. Level 1 locks provisionally, level 2 never.
    jsr_verify_reset(&V);
    r = push(&V, &f, 0.45, 300, 40, 2, 1);
    assert(!r.skip && !r.dead && !r.pass && V.ok == 0 && V.low == 0 && V.verdict == JSR_VERIFY_NONE);
    admit_run(&V, 300);
    assert(jsr_verify_lock(&V, 1, 1, &hold) == 1);
    assert(jsr_verify_lock(&V, 1, 2, &hold) == 0 && hold == JSR_HOLD_UNVERIFIED);
    std::printf("N-V2 gain 0.45: 40 windows, no vote; level 1 locked, level 2 held (unverified)\n");

    // N-V3: class 1 DEAD from windows that mix one 1-draw frame with 300-draw frames.
    jsr_verify_reset(&V);
    for (int w = 0; w < JSR_PROBE_DEAD_VOTES; ++w)
        for (int k = 0; k < 5; ++k) {
            const int ph = (int)(f % 4);
            auto px = crop(0.0, 0.0, false); // still picture under moving labels
            jsr_probe_result out;
            jsr_verify_push(&V, f++, JX[ph], JY[ph], k == 2 ? 1u : 300u, px.data(), JSR_PROBE_RGBA8, 1.0, 1, 1, 0, &out);
        }
    assert(V.lo_dead_told && !V.dead_told && V.backoff == JSR_PROBE_BACKOFF && V.dead_draws == 300);
    int blocked = 0;
    while (jsr_verify_class(&V, 300, 1) < 0) ++blocked;
    assert(blocked == (int)JSR_PROBE_BACKOFF);
    std::printf("N-V3 class 1 DEAD (window lo=1, hi=300): %d class 0 frames at 300 draws skipped\n", blocked);
    std::printf("rv1219 verify notes: all pinned behaviours hold\n");
    return 0;
}
