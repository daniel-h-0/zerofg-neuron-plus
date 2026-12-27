/* CPU-only check that the labelled jitter shows in the picture.
 *
 * Admission (jitter_sequence.h) only proves that the layer's labels are
 * coherent. The layer credits a draw when it patched it, not when it moved
 * pixels, so a frame can carry a full RGSS4 label while nothing in the image
 * moves. This header holds the compositor's closed-loop probe and the gate
 * that lets the temporal resolve use the labels only where the picture is
 * known, or (above a draw floor) not yet refuted, to follow them. Everything
 * else gets the label-free spatial path.
 *
 * The probe measures one 5-frame window, ring[0..4], at rest. Per pixel it
 * solves Lucas-Kanade for ring[m] against ring[0] (m = 1..3) and compares the
 * shift with the label difference: PASS, LOW or neither. DEAD: the window is at rest and textured, but almost
 * none of its stationary textured pixels move with the labels.
 *
 * The window needs only a period of 4 (ring[4] repeats ring[0]'s label) and
 * label differences between ring[0] and ring[1..3]; it reads the offsets from
 * the labels. Admission accepts RGSS4 and GRID2X2, both of period 4;
 * suite/verify_test.cpp runs the window and the main verdicts on GRID2X2 too.
 *
 * The vertical direction. The layer cannot see whether the game turns its
 * picture over after the scene pass (a scene drawn upside down into a render
 * texture and turned in the final copy), so its choice of vertical direction
 * can be wrong: the picture then moves as labelled in x and opposite in y.
 * The three pair shifts of a window show this without another pass over the
 * pixels: they fit the labels with the vertical inverted and do not fit the
 * labels as given. Four such windows in a row, over all four start phases,
 * invert the vertical label for this identity (JSR_EVENT_FLIP); the caller
 * then negates the vertical label of every frame it uses, and the votes start
 * again against the inverted labels. The first twelve windows of a run that
 * read so are neither LOW nor DEAD votes; a run that goes on longer without
 * reaching all four start phases votes as before, so a wrong lock or a damped
 * jitter is not kept for it. A PASS at >= 50 draws ends the try, like the
 * rest of the probe; below 50 draws a window may invert only while neither
 * class has passed, and a window at >= 50 draws overrules a PASS from below
 * 50, which was measured against the other labels. For RGSS4 the hook also checks the phase of the visible
 * cycle against these same three shifts (jsr_phase_trial below). With GRID2X2 a label two frames early gives the
 * same pair shifts as an inverted vertical, and the inverted labels then
 * describe that picture as well.
 *
 * See suite/verify_test.cpp for the host checks.
 */
#ifndef THOR_JITTER_VERIFY_H
#define THOR_JITTER_VERIFY_H
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "jitter_sequence.h"

#define JSR_PROBE_W 240
#define JSR_PROBE_H 135
#define JSR_PROBE_N (JSR_PROBE_W * JSR_PROBE_H)
/* Class 0 floor: credited draws a frame needs to vote LOW (AUTO-SKIP) or to be
 * locked without a PASS. Menus and 2D screens credit about one draw,
 * perspective play hundreds (Gloomwood about 297, Skyrim about 204). The layer
 * credits one draw per draw call whatever its instance or indirect count, so a
 * batched or GPU-driven renderer can sit below it with a full scene: such a
 * game locks only through a class 1 PASS (see struct jsr_verify). The two
 * games above are the only evidence for the value. */
#define JSR_PROBE_MIN_DRAWS 50u
#define JSR_PROBE_MAD_SAME 1.2
#define JSR_PROBE_PASS_VOTES 2
#define JSR_PROBE_LOW_VOTES 15
#define JSR_PROBE_DEAD_VOTES 4
#define JSR_PROBE_ORTHO_VOTES 3       /* DEAD windows after that, one every JSR_PROBE_BACKOFF frames */
/* DEAD needs this many stationary textured pixels in every pair, three times
 * the responsive-edge floor, of which fewer than this share follow the labels,
 * and their median gain this close to 0. A pixel follows when its own gain lies
 * between 0.35 (AUTO-SKIP's bound) and 1.65; the same count on the negative
 * side is subtracted, so symmetric noise cancels. A still picture scores about
 * 0 on both, a working jitter about the share of the crop that is 3D (a centre
 * crop that is 90 % HUD or 2D art still counts), and a picture damped by the
 * game's TAA to gain 0.2 has a median near 0.2, so it is LOW, never DEAD. */
#define JSR_PROBE_MIN_TEXELS 600
#define JSR_PROBE_DEAD_SHARE 0.10
/* LOW asks for as many responsive edges. What stands still while the camera flies
 * through a cloud is the HUD: a few hundred pixels that carry no jitter and change
 * a little with what is behind them. Fifteen such windows switched the layer off
 * for the rest of an Ace Combat 7 session (231 edges, 2026-12-22). Every justified
 * AUTO-SKIP on record had 1060 or more. */
#define JSR_PROBE_LOW_EDGES JSR_PROBE_MIN_TEXELS
#define JSR_PROBE_DEAD_GAIN 0.10
/* A picture without jitter repeats exactly at rest. Hard aliased edges break the
 * gain test above: most of their texels never cross the edge, so the median gain
 * of a clean, properly jittered street is 0. What gives the jitter away is that
 * the others leave their value within the cycle and come back to it. */
#define JSR_PROBE_DEAD_CYCLIC 0.02
/* Probe-eligible frames skipped after each window that follows DEAD: about
 * 4 s at 60 fps, so a 2D game pays one 5-frame window in about 245 frames. */
#define JSR_PROBE_BACKOFF 240u
#define JSR_PROBE_FOLLOW_LO 0.35
#define JSR_PROBE_FOLLOW_HI 1.65
/* Direction try. A window is named for one of the two vertical directions
 * when its gain against those labels is in the PASS range, they leave at most
 * DIR_MISS of the measured shift unexplained, and the other direction leaves
 * at least DIR_MARGIN more. With RGSS4 an exact fit to one direction leaves
 * 0.84 of the shift unexplained by the other, with GRID2X2 all of it. */
#define JSR_PROBE_DIR_MISS 0.15
#define JSR_PROBE_DIR_MARGIN 0.25
#define JSR_PROBE_FLIP_VOTES 4
#define JSR_PROBE_FLIP_HOLD 12        /* windows of one run held back from LOW and DEAD */
/* Histogram of per-pixel gains: 0.02 wide bins over [-2, 2). */
#define JSR_PROBE_BINS 200
#define JSR_PROBE_BIN_MAX 2.0

/* Readback layouts, 4 bytes a pixel. */
enum { JSR_PROBE_RGBA8, JSR_PROBE_BGRA8, JSR_PROBE_RGB10A2 };
enum { JSR_VOTE_NONE, JSR_VOTE_PASS, JSR_VOTE_LOW, JSR_VOTE_DEAD };
enum { JSR_VERIFY_NONE, JSR_VERIFY_PASS, JSR_VERIFY_SKIP };
enum { JSR_EVENT_NONE, JSR_EVENT_PASS, JSR_EVENT_SKIP, JSR_EVENT_DEAD, JSR_EVENT_FLIP, JSR_EVENT_PHASE,
       JSR_EVENT_ORTHO, JSR_EVENTS };
/* Why an admitted frame was held on the spatial path. Bits, told once each. */
enum { JSR_HOLD_NONE = 0, JSR_HOLD_UNVERIFIED = 1, JSR_HOLD_DRAWS = 2, JSR_HOLD_DEAD = 4,
       JSR_HOLD_SKIP = 8, JSR_HOLD_NOPROBE = 16, JSR_HOLD_SCREEN = 32 };

struct jsr_probe_result {
    double gain;      /* responsive-edge gain, the original statistic */
    double mad_same;  /* mean |ring[4] - ring[0]| over the crop */
    double mad_cross; /* mean |dt| over responsive edges */
    double rest_gain; /* median per-pixel gain of the stationary textured pixels */
    double cyclic;    /* share of them that leave their value within the cycle and return to it */
    double follow;    /* share of them that follow the labels, net of the mirror side */
    int edges;        /* responsive edges per pair (identical for every pair) */
    int texels;       /* fewest stationary textured pixels in a pair */
    int dead;         /* at rest, textured, follow and rest_gain near 0 */
    int vote;         /* JSR_VOTE_NONE, _PASS or _LOW */
    double gain_flip; /* the same gain against the labels with the vertical inverted */
    double miss;      /* share of the measured shift the labels leave unexplained */
    double miss_flip; /* the same for the labels with the vertical inverted */
    double dx[4], dy[4]; /* measured relative to frame zero */
    double fit_gain, fit_miss;
    int solved;       /* all three pair shifts were solved (at rest, enough edges) */
    int dir;          /* +1 the shifts fit the labels, -1 the labels with the vertical
                       * inverted, 0 neither */
};

/* Verdicts are kept per draw class, because a menu (about one draw) and play
 * (hundreds) are different pictures of the same game. A finished window
 * belongs to the class of its fewest credited draws:
 *   class 0, windows with >= 50 draws in every frame: PASS, AUTO-SKIP,
 *     plus DEAD under the guard, and LOW needs LOW_EDGES there.
 *     Probing stops at PASS or SKIP.
 *   class 1, windows below 50 (guard only): PASS or DEAD, never AUTO-SKIP, so
 *     a menu cannot switch the layer off for the game that follows it. A PASS
 *     here lets a batched or GPU-driven renderer, which credits one draw per
 *     call however many instances it draws, lock.
 * Under the guard a window may straddle 50 (a game at 45 to 55 draws), and
 * after any PASS the lock floor follows the verified draws: half the fewest
 * seen in the passing windows, between 2 and 50. After DEAD the probe looks
 * again only one window per JSR_PROBE_BACKOFF eligible frames, or at once
 * when the credited draws more than double. */
struct jsr_verify {
    uint32_t game, mode, pattern, flags; /* identity the verdicts belong to */
    int bound;
    int verdict;                         /* class 0: JSR_VERIFY_* */
    int ok, low, dead;                   /* class 0 vote counters */
    int dead_told;                       /* class 0 DEAD declared */
    uint32_t ok_draws, pass_draws;       /* fewest draws in class 0's passing windows */
    int lo_verdict;                      /* class 1: JSR_VERIFY_NONE or _PASS */
    int lo_ok, lo_dead, lo_dead_told;
    uint32_t lo_ok_draws, lo_draws;      /* fewest draws in class 1's passing windows */
    uint32_t backoff, dead_draws;        /* frames to skip after DEAD; most draws then seen */
    unsigned told;                       /* JSR_HOLD_* bits already logged */
    uint32_t need;                       /* set by the recursive accumulator: frames a verified lock asks
                                          * for, and gaps between frames do not matter. 0: an unbroken
                                          * run of JITTER_SHM_RING */
    uint32_t seen;                       /* labelled frames in a row, gaps allowed, up to JITTER_SHM_RING */
    uint32_t run, run_pos;               /* consecutive admitted frames, at most JITTER_SHM_RING */
    uint32_t run_draws[JITTER_SHM_RING]; /* their credited draws */
    int first_pass;                      /* one good crop window in this short, unbroken run */
    int first_hold;                      /* new frames until the first negative window expires */
    int ring_n, ring_cls;
    int last_cls;                        /* class of the last finished window */
    int yflip;                           /* 1: the caller negates the vertical label */
    int flips;                           /* inversions declared for this identity */
    int flip_votes;                      /* solved windows in a row named vertical-inverted */
    unsigned flip_phases;                /* their start phases, bit fidx & 3 */
    /* Phase is a rotation of the admitted labels, never a buffer ID or a
     * producer frame number. Keep the latter intact for pacing and history. */
    int auto_phase, rotation, candidate, confirming;
    unsigned starts, attempts, recheck;
    float map_x[4], map_y[4];
    uint64_t ring_fidx[5];
    float ring_jx[5], ring_jy[5];
    uint32_t ring_draws[5];
    float ring_y[5][JSR_PROBE_N];
};

static inline void jsr_probe_luma(const uint8_t *p, int n, int layout, float *dst) {
    if (layout == JSR_PROBE_RGB10A2) {
        for (int i = 0; i < n; i++) {
            uint32_t w;
            memcpy(&w, p + i * 4, 4);
            float r = (float)(w & 1023u) * (255.0f / 1023.0f);
            float g = (float)((w >> 10) & 1023u) * (255.0f / 1023.0f);
            float b = (float)((w >> 20) & 1023u) * (255.0f / 1023.0f);
            dst[i] = 0.299f * r + 0.587f * g + 0.114f * b;
        }
    } else if (layout == JSR_PROBE_BGRA8) {
        for (int i = 0; i < n; i++)
            dst[i] = 0.299f * p[i * 4 + 2] + 0.587f * p[i * 4 + 1] + 0.114f * p[i * 4 + 0];
    } else {
        for (int i = 0; i < n; i++)
            dst[i] = 0.299f * p[i * 4 + 0] + 0.587f * p[i * 4 + 1] + 0.114f * p[i * 4 + 2];
    }
}

/* Nonempty word of candidate pixels, read left to right. */
static inline int jsr_probe_first_bit(uint32_t bits) {
#if defined(__GNUC__) || defined(__clang__)
    return __builtin_ctzll(bits);
#else
    int j = 0;
    while (!(bits & 1u)) { ++j; bits >>= 1; }
    return j;
#endif
}

/* Measure one window of five consecutive w x h luma frames. Returns r->vote.
 * suite/verify_test.cpp compares PASS and LOW with the first probe's arithmetic. */
static inline int jsr_probe_window(const float *const y[5], const float jx[5], const float jy[5],
                                   double sgn, int w, int h, struct jsr_probe_result *r) {
    const float *y0 = y[0], *y4 = y[4];
    memset(r, 0, sizeof(*r));
    r->vote = JSR_VOTE_NONE;
    /* 1. Require camera rest so slow sway or a fade never poisons the gain.
     *    In outdoor scenes with swaying foliage, water, or idle NPCs inside
     *    the centre crop, mean |y4 - y0| can exceed 1.2 even while >80% of
     *    the crop and textured edges are rock-solid still. Allow that case
     *    when overall mean stays bounded, >=60% of the crop is strictly
     *    stationary (|y4 - y0| < 2, mean <= 0.75), and >=55% of textured
     *    pixels are stationary (rejects slow camera pans and sky+pan splits). */
    double mad_same = 0.0, stat_sum = 0.0;
    int stat_cnt = 0;
    for (int i = 0; i < w * h; i++) {
        double d = fabs((double)y4[i] - (double)y0[i]);
        mad_same += d;
        stat_sum += d < 2.0 ? d : 0.0;
        stat_cnt += d < 2.0;
    }
    mad_same /= (double)(w * h);
    r->mad_same = mad_same;
    const int partial = mad_same > JSR_PROBE_MAD_SAME;
    if (partial) {
        const double stat_share = (double)stat_cnt / (double)(w * h);
        const double stat_mad = stat_cnt > 0 ? stat_sum / (double)stat_cnt : 2.0;
        if (mad_same > 25.0 || stat_share < 0.60 || stat_mad > 0.75) return r->vote;
    }
    /* Early partial-motion rejection needs all stationary texture, even
     * edges that never respond. Pack each row into consecutive words.
     * One fixed crop takes 4256 bytes independent of target resolution.
     * For larger offline fixtures, reconstruct the uncached tail below. */
    enum { LANES = 32, BLOCKS = ((JSR_PROBE_W - 2 + LANES - 1) / LANES) * (JSR_PROBE_H - 2) };
    uint32_t hit[BLOCKS];
    int tex_total = 0, tex_stat = 0, block = 0;
    for (int yy = 1; yy < h - 1; yy++) {
        for (int x = 1; x < w - 1; x += LANES) {
            int count = w - 1 - x < LANES ? w - 1 - x : LANES;
            uint32_t bits = 0;
            for (int j = 0; j < count; j++) {
                int idx = yy * w + x + j;
                double gx = 0.5 * ((double)y0[idx + 1] - (double)y0[idx - 1]);
                double gy = 0.5 * ((double)y0[idx + w] - (double)y0[idx - w]);
                int textured = !(gx * gx + gy * gy < 100.0);
                int still = (fabs((double)y4[idx] - (double)y0[idx]) < 2.0);
                tex_total += textured;
                tex_stat += textured & still;
                bits |= (uint32_t)(textured & still) << j;
            }
            if (block < BLOCKS) hit[block] = bits;
            block++;
        }
    }
    if (partial && (tex_total < 200 || (double)tex_stat < 0.55 * (double)tex_total))
        return r->vote;

    /* 2. Responsive edges (stationary, textured, changed by >= 1 level within
     *    the cycle) give the original least-squares gain. Every stationary
     *    textured pixel also gives its own gain, dt over the change the label
     *    predicts. The share of them that follow the labels decides DEAD, so a
     *    few animated pixels cannot fake motion and static art cannot hide it. */
    double num = 0.0, den = 0.0, sum_dt = 0.0;
    double num_flip = 0.0, shift2 = 0.0; /* direction try: sum d.e', sum |d|^2 */
    int total_edges = 0, valid = 1, texels_min = -1, samples = 0, cyclic = 0;
    int hist[JSR_PROBE_BINS];
    memset(hist, 0, sizeof(hist));
    /* The same spatial edge and response tests feed all three shifts.
     * Read only the selected candidates, in row order for every sum.
     * Histogram votes still include quiet edges. */
    double exs[3], eys[3], xt[3] = {0}, yt[3] = {0};
    double sxx = 0.0, syy = 0.0, sxy = 0.0;
    int edges = 0, counts[3] = {0};
    for (int k = 0; k < 3; k++) {
        exs[k] = sgn * (double)(jx[k + 1] - jx[0]);
        eys[k] = sgn * (double)(jy[k + 1] - jy[0]);
    }
    block = 0;
    for (int yy = 1; yy < h - 1; yy++) {
        for (int x = 1; x < w - 1; x += LANES, block++) {
            const int count = w - 1 - x < LANES ? w - 1 - x : LANES;
            uint32_t bits = block < BLOCKS ? hit[block] : UINT32_MAX >> (LANES - count);
            while (bits) {
                const int j = jsr_probe_first_bit(bits);
                bits &= bits - 1;
                const int idx = yy * w + x + j;
                const double base = (double)y0[idx];
                double gx = 0.5 * ((double)y0[idx + 1] - (double)y0[idx - 1]);
                double gy = 0.5 * ((double)y0[idx + w] - (double)y0[idx - w]);
                if (block >= BLOCKS && (gx * gx + gy * gy < 100.0 || fabs((double)y4[idx] - base) >= 2.0))
                    continue;
                const double d[3] = {base - y[1][idx], base - y[2][idx], base - y[3][idx]};
                double c1 = fabs(d[0]), c2 = fabs(d[1]), c3 = fabs(d[2]);
                double cmax = c1 > c2 ? (c1 > c3 ? c1 : c3) : (c2 > c3 ? c2 : c3);
                for (int k = 0; k < 3; k++) {
                    /* At gain 1 this pixel would change by p. Two levels or more,
                     * so 8-bit rounding moves its own gain by at most 0.25. */
                    double p = gx * exs[k] + gy * eys[k];
                    if (fabs(p) >= 2.0) {
                        int b = (int)floor((d[k] / p + JSR_PROBE_BIN_MAX) * (JSR_PROBE_BINS / (2.0 * JSR_PROBE_BIN_MAX)));
                        hist[b < 0 ? 0 : b >= JSR_PROBE_BINS ? JSR_PROBE_BINS - 1 : b]++;
                        counts[k]++;
                        cyclic += cmax >= 8.0;
                    }
                }
                /* From here on the same mask tracks only responders. */
                if (cmax < 1.0) {
                    if (block < BLOCKS) hit[block] &= ~((uint32_t)1 << j);
                    continue;
                }
                sxx += gx * gx; syy += gy * gy; sxy += gx * gy;
                edges++;
                sum_dt += c1;
                for (int k = 0; k < 3; k++) {
                    xt[k] += gx * d[k];
                    yt[k] += gy * d[k];
                }
            }
        }
    }
    /* Add the remaining responses in the original phase-major order. */
    for (int m = 2; m <= 3; m++) {
        block = 0;
        for (int yy = 1; yy < h - 1; yy++) {
            for (int x = 1; x < w - 1; x += LANES, block++) {
                const int count = w - 1 - x < LANES ? w - 1 - x : LANES;
                uint32_t bits = block < BLOCKS ? hit[block] : UINT32_MAX >> (LANES - count);
                while (bits) {
                    const int j = jsr_probe_first_bit(bits);
                    bits &= bits - 1;
                    const int idx = yy * w + x + j;
                    const double base = (double)y0[idx];
                    if (block >= BLOCKS) {
                        double gx = 0.5 * ((double)y0[idx + 1] - (double)y0[idx - 1]);
                        double gy = 0.5 * ((double)y0[idx + w] - (double)y0[idx - w]);
                        if (gx * gx + gy * gy < 100.0 || fabs((double)y4[idx] - base) >= 2.0) continue;
                        if (fabs(base - y[1][idx]) < 1.0 && fabs(base - y[2][idx]) < 1.0 && fabs(base - y[3][idx]) < 1.0) continue;
                    }
                    sum_dt += fabs(base - y[m][idx]);
                }
            }
        }
    }
    for (int m = 1; m <= 3; m++) {
        const int texels = counts[m - 1];
        const double ex = exs[m - 1], ey = eys[m - 1], sxt = xt[m - 1], syt = yt[m - 1];
        samples += texels;
        if (texels_min < 0 || texels < texels_min) texels_min = texels;
        if (!valid) continue;
        if (edges < 200) { valid = 0; continue; } /* menu / flat / unjittered */
        double det = sxx * syy - sxy * sxy;
        if (fabs(det) < 1e-3) { valid = 0; continue; }
        double dx = (syy * sxt - sxy * syt) / det;
        double dy = (sxx * syt - sxy * sxt) / det;
        r->dx[m] = dx;
        r->dy[m] = dy;
        num += dx * ex + dy * ey;
        den += ex * ex + ey * ey;
        num_flip += dx * ex - dy * ey;
        shift2 += dx * dx + dy * dy;
        total_edges += edges;
        r->edges = edges;
    }
    r->texels = texels_min < 0 ? 0 : texels_min;
    if (samples > 0) {
        int below = 0, b = 0;
        while (b < JSR_PROBE_BINS - 1 && 2 * (below + hist[b]) < samples) below += hist[b++];
        r->rest_gain = ((double)b + 0.5) * (2.0 * JSR_PROBE_BIN_MAX / JSR_PROBE_BINS) - JSR_PROBE_BIN_MAX;
        int net = 0;
        for (int i = 0; i < JSR_PROBE_BINS; i++) {
            const double c = ((double)i + 0.5) * (2.0 * JSR_PROBE_BIN_MAX / JSR_PROBE_BINS) - JSR_PROBE_BIN_MAX;
            if (fabs(c) >= JSR_PROBE_FOLLOW_LO && fabs(c) <= JSR_PROBE_FOLLOW_HI) net += c > 0 ? hist[i] : -hist[i];
        }
        r->follow = (double)net / (double)samples;
        r->cyclic = (double)cyclic / (double)samples;
        r->dead = r->texels >= JSR_PROBE_MIN_TEXELS && r->follow < JSR_PROBE_DEAD_SHARE &&
                  r->cyclic < JSR_PROBE_DEAD_CYCLIC &&
                  fabs(r->rest_gain) < JSR_PROBE_DEAD_GAIN;
    }
    if (!valid || den < 1e-4 || total_edges <= 0) return r->vote;
    r->gain = num / den;
    r->mad_cross = sum_dt / (double)total_edges;
    if (r->gain >= 0.55 && r->gain <= 1.45) r->vote = JSR_VOTE_PASS;
    else if (r->gain < 0.35 && r->mad_cross >= 1.0) r->vote = JSR_VOTE_LOW;
    /* Direction try. With the gain free, labels e leave |d|^2 - (d.e)^2/|e|^2
     * of the shift d unexplained. A window is named for a direction only when
     * that direction would pass, fits, and the other one neither passes nor
     * comes near the fit. */
    r->solved = 1;
    r->gain_flip = num_flip / den;
    r->miss = r->miss_flip = 1.0;
    if (shift2 > 1e-9) {
        r->miss = 1.0 - num * num / (den * shift2);
        r->miss_flip = 1.0 - num_flip * num_flip / (den * shift2);
    }
    {
        const int pass = r->vote == JSR_VOTE_PASS;
        const int pass_flip = r->gain_flip >= 0.55 && r->gain_flip <= 1.45;
        if (pass && !pass_flip && r->miss <= JSR_PROBE_DIR_MISS &&
            r->miss_flip >= r->miss + JSR_PROBE_DIR_MARGIN) r->dir = 1;
        else if (pass_flip && !pass && r->miss_flip <= JSR_PROBE_DIR_MISS &&
                 r->miss >= r->miss_flip + JSR_PROBE_DIR_MARGIN) r->dir = -1;
    }
    return r->vote;
}

static inline void jsr_verify_reset(struct jsr_verify *v) {
    memset(v, 0, offsetof(struct jsr_verify, ring_y));
}

/* A verdict belongs to one game process and one way of applying the jitter.
 * Frame gaps and admission restarts keep it. Destroying history for a
 * new extent clears it, as a queue change may shift the labels. */
static inline int jsr_verify_bind(struct jsr_verify *v, uint32_t game, uint32_t mode,
                                  uint32_t pattern, uint32_t flags) {
    if (v->bound && v->game == game && v->mode == mode && v->pattern == pattern && v->flags == flags)
        return 0;
    jsr_verify_reset(v);
    v->bound = 1;
    v->game = game; v->mode = mode; v->pattern = pattern; v->flags = flags;
    return 1;
}

/* Called once a resolve with the admission step and that frame's credited draws. */
static inline void jsr_verify_admit(struct jsr_verify *v, int step, uint32_t draws) {
    if (step == JSR_INACTIVE || step == JSR_RESTART) v->first_pass = v->first_hold = 0;
    if (step == JSR_INACTIVE) { v->run = v->seen = 0; return; }
    if (step != JSR_RESTART && step != JSR_ADVANCE) return; /* a repeat adds no frame */
    if (v->first_hold) --v->first_hold;
    v->run = step == JSR_RESTART ? 1u : v->run < JITTER_SHM_RING ? v->run + 1u : v->run;
    if (v->seen < JITTER_SHM_RING) v->seen++;
    v->run_pos = (v->run_pos + 1u) % JITTER_SHM_RING;
    v->run_draws[v->run_pos] = draws;
}

/* 1 when each of the last JITTER_SHM_RING admitted frames had >= floor draws:
 * the resolve and motion taps read that many frames back. The recursive
 * accumulator reads none. With `need` set a verified game asks for that many
 * frames, any other for as many as before, but not without a gap between them:
 * a game that outruns the compositor drops frames all the time. */
static inline int jsr_verify_run_at(const struct jsr_verify *v, uint32_t floor) {
    const uint32_t n = v->need && v->verdict == JSR_VERIFY_PASS ? v->need : JITTER_SHM_RING;
    if ((v->need ? v->seen : v->run) < n) return 0;
    for (uint32_t i = 0; i < n; i++)
        if (v->run_draws[(v->run_pos + JITTER_SHM_RING - i) % JITTER_SHM_RING] < floor) return 0;
    return 1;
}

/* After a PASS in either class: half the fewest draws seen in the passing
 * windows, between 2 and 50. A one-draw menu of a game verified at 20 draws
 * stays spatial, and a game verified at 60 still locks at 40. */
static inline uint32_t jsr_verify_floor(const struct jsr_verify *v) {
    uint32_t d = 0xffffffffu;
    if (v->verdict == JSR_VERIFY_PASS) d = v->pass_draws;
    if (v->lo_verdict == JSR_VERIFY_PASS && v->lo_draws < d) d = v->lo_draws;
    d /= 2u;
    return d < 2u ? 2u : d > JSR_PROBE_MIN_DRAWS ? JSR_PROBE_MIN_DRAWS : d;
}

static inline int jsr_verify_decided(const struct jsr_verify *v, int cls) {
    return (cls == 0 ? v->verdict : v->lo_verdict) != JSR_VERIFY_NONE;
}

/* A ledger can be perfectly consecutive but lead the image by a different
 * number of presents after a queue change. Recheck one five-frame window
 * per backoff interval, using exactly the original rest and texture gates. */
static inline int jsr_phase_watch(const struct jsr_verify *v, int cls) {
    return cls == 0 && v->auto_phase && v->verdict == JSR_VERIFY_PASS && !v->recheck;
}

static inline void jsr_phase_label(const struct jsr_verify *v, uint32_t *pid, float *x, float *y) {
    if (v->rotation) {
        *pid = (*pid + (unsigned)v->rotation) & 3u;
        *x = v->map_x[*pid];
        *y = v->map_y[*pid];
    }
    if (v->yflip) *y = -*y;
}

/* Score all rotations, including the competing vertical convention, without
 * scanning pixels again. Negative projection cannot explain a positive
 * displacement. For GRID2X2 (pattern 5) vertical inversion equals rotation 2,
 * so searching t = 0..3 already covers all four distinct cycles without a tie. */
static inline int jsr_phase_fit(const struct jsr_verify *v, struct jsr_probe_result *r, double sign) {
    double best = 1., next = 1.;
    int which = 0;
    const int limit = v->pattern == 5 ? 4 : 8;
    for (int t = 0; t < limit; ++t) {
        const int a = t & 3;
        double num = 0., den = 0., energy = 0.;
        for (int m = 1; m < 4; ++m) {
            const int b = (a + m) & 3;
            double ex = sign * (v->ring_jx[b] - v->ring_jx[a]);
            double ey = sign * (v->ring_jy[b] - v->ring_jy[a]) * (t < 4 ? 1 : -1);
            num += ex * r->dx[m] + ey * r->dy[m];
            den += ex * ex + ey * ey;
            energy += r->dx[m] * r->dx[m] + r->dy[m] * r->dy[m];
        }
        if (den < 1e-4 || energy < 1e-9 || num <= 0.) continue;
        const double miss = 1. - num * num / (den * energy);
        if (miss < best) {
            next = best;
            best = miss;
            which = t;
            r->fit_gain = num / den;
            r->fit_miss = miss;
        } else if (miss < next) next = miss;
    }
    return r->fit_gain >= 0.55 && r->fit_gain <= 1.45 && best <= JSR_PROBE_DIR_MISS &&
           next >= best + JSR_PROBE_DIR_MARGIN ? which : -1;
}

/* Return 1 to defer a vote, 2 to invalidate old history and re-probe.
 * A candidate cannot itself grant a PASS. Require distinct starting phases
 * so a periodic animation or one fortunate edge fit cannot select a map. */
static inline int jsr_phase_trial(struct jsr_verify *v, struct jsr_probe_result *r,
                                  double sign, int try_flip) {
    if (!r->solved) return 0;
    const int t = jsr_phase_fit(v, r, sign);
    if (t <= 0 || (t == 4 && v->verdict != JSR_VERIFY_PASS) || (t >= 4 && !try_flip)) {
        v->starts = 0;
        v->candidate = 0;
        return 0;
    }
    if (v->candidate != t) {
        v->ok = 0;
        v->candidate = t;
        v->starts = 0;
    }
    v->starts |= 1u << (v->ring_fidx[0] & 3u);
    v->flip_phases = 0;
    v->flip_votes = 0;
    if (v->starts != 15u) {
        if (v->attempts >= JSR_PROBE_FLIP_HOLD) return 0;
        ++v->attempts;
        return 1;
    }
    for (int i = 0; i < 4; ++i) {
        unsigned p = (unsigned)(v->ring_fidx[i] + v->rotation) & 3u;
        v->map_x[p] = v->ring_jx[i];
        v->map_y[p] = v->yflip ? -v->ring_jy[i] : v->ring_jy[i];
    }
    v->rotation = (v->rotation + t) & 3;
    if (t >= 4) { v->yflip = !v->yflip; ++v->flips; }
    v->starts = v->attempts = 0;
    v->candidate = 0;
    v->verdict = v->lo_verdict = JSR_VERIFY_NONE;
    v->ok = v->low = v->dead = v->dead_told = 0;
    v->lo_ok = v->lo_dead = v->lo_dead_told = 0;
    v->run = v->backoff = v->told = 0;
    v->confirming = 1;
    return 2;
}

/* Which class a frame's draws put it in: 0 or 1, or -1 when it may not join a
 * window (its class decided, backing off after DEAD, or below 50 without the
 * guard). Call once per probe-eligible frame: it counts the
 * back-off down. */
static inline int jsr_verify_class(struct jsr_verify *v, uint32_t draws, int guard) {
    const int cls = draws >= JSR_PROBE_MIN_DRAWS ? 0 : guard ? 1 : -1;
    if (cls == 0 && v->auto_phase && v->verdict == JSR_VERIFY_PASS && v->recheck) {
        --v->recheck;
        return -1;
    }
    if (cls < 0 || (jsr_verify_decided(v, cls) && !jsr_phase_watch(v, cls))) return -1;
    if (v->backoff) {
        if (draws > 2u * v->dead_draws + 1u) v->backoff = 0; /* the picture changed kind */
        else { v->backoff--; return -1; }
    }
    return cls;
}

/* 1 when a frame of class cls should still be copied for the probe. */
static inline int jsr_verify_open(const struct jsr_verify *v, int cls) {
    return cls >= 0 && (!jsr_verify_decided(v, cls) || jsr_phase_watch(v, cls)) && !v->backoff;
}

/* A frame that may not join restarts the window. Returns 1 when the caller
 * must drop any pending readback. Without the
 * guard only class 0 exists. */
static inline int jsr_verify_switch(struct jsr_verify *v, int cls) {
    if (cls >= 0) { v->ring_cls = cls; return 0; }
    v->ring_n = 0;
    return 1;
}

/* Add one probe crop with its frame's credited draws. jy is the vertical
 * label as the caller uses it, negated while v->yflip is set.
 * detect is auto_skip_taa: without it a LOW vote counts for nothing, so the
 * user's switch keeps its meaning (no skip file, no hold). try_flip is
 * auto_flip_y: the direction try. Returns a JSR_EVENT_* when a verdict is
 * declared; after JSR_EVENT_FLIP the caller negates the vertical label of the
 * frames it holds and drops the crops it has armed. */
static inline int jsr_verify_push(struct jsr_verify *v, uint64_t fidx, float jx, float jy, uint32_t draws,
                                  const uint8_t *pixels, int layout, double sign, int guard, int detect,
                                  int try_flip, struct jsr_probe_result *out) {
    struct jsr_probe_result r;
    memset(&r, 0, sizeof(r));
    if (out) *out = r;
    if (v->ring_n > 0 && fidx != v->ring_fidx[v->ring_n - 1] + 1)
        v->ring_n = 0; /* discontinuity: restart the 5-frame window */
    const int k = v->ring_n++;
    v->ring_fidx[k] = fidx;
    v->ring_jx[k] = jx;
    v->ring_jy[k] = jy;
    v->ring_draws[k] = draws;
    jsr_probe_luma(pixels, JSR_PROBE_N, layout, v->ring_y[k]);
    if (v->first_hold) {
        /* Until the next window completes, the following slot still
         * contains this phase from four inputs ago. A changing crop can
         * dismiss stale negative evidence before it delays real motion. */
        const int prev = (k + 1) % 5;
        if (fidx != v->ring_fidx[prev] + 4) v->first_hold = 0;
        else {
            double delta = 0.;
            for (int i = 0; i < JSR_PROBE_N; ++i)
                delta += fabs((double)v->ring_y[k][i] - v->ring_y[prev][i]);
            if (delta > JSR_PROBE_MAD_SAME * JSR_PROBE_N) v->first_hold = 0;
        }
    }
    if (v->ring_n < 5) return JSR_EVENT_NONE;
    /* Non-overlapping windows, so one brief fade cannot burn all strikes. */
    v->ring_n = 0;
    uint32_t lo = v->ring_draws[0], hi = v->ring_draws[0];
    for (int i = 1; i < 5; i++) {
        if (v->ring_draws[i] < lo) lo = v->ring_draws[i];
        if (v->ring_draws[i] > hi) hi = v->ring_draws[i];
    }
    const int cls = lo >= JSR_PROBE_MIN_DRAWS ? 0 : 1;
    v->last_cls = cls;
    /* Only the early probe after a resize can start this hold. A later
     * window can renew it. A gap or an inconclusive window cancels it. */
    const int early = v->first_hold || (v->run >= 6 && v->run < JITTER_SHM_RING);
    v->first_hold = 0;
    const int watching = jsr_phase_watch(v, cls);
    if (jsr_verify_decided(v, cls) && !watching) return JSR_EVENT_NONE;
    const float *y[5] = {v->ring_y[0], v->ring_y[1], v->ring_y[2], v->ring_y[3], v->ring_y[4]};
    int vote = jsr_probe_window(y, v->ring_jx, v->ring_jy, sign, JSR_PROBE_W, JSR_PROBE_H, &r);
    if (v->auto_phase && (v->pattern == 1 || v->pattern == 5) && guard && cls == 0) {
        const int trial = jsr_phase_trial(v, &r, sign, try_flip);
        if (out) *out = r;
        if (trial == 2) return JSR_EVENT_PHASE;
        if (trial == 1) return JSR_EVENT_NONE;
        /* A partial projection onto the wrong axis can reach the
         * PASS range. It must not confirm a conflicting phase. */
        if (vote == JSR_VOTE_PASS && r.miss > JSR_PROBE_DIR_MISS)
            vote = JSR_VOTE_NONE;
        if (watching) {
            v->recheck = JSR_PROBE_BACKOFF;
            v->starts = v->attempts = 0;
            v->candidate = 0;
            return JSR_EVENT_NONE;
        }
    }
    if (out) *out = r;
    /* Under the wide rules a picture that follows twice as far was moved twice:
     * the scene, and once more a picture of it drawn as a tilted quad. The
     * classic rules leave the second pass alone. */
    if ((v->flags & JITTER_SHM_FLAG_WIDE) && vote == JSR_VOTE_NONE && r.solved && r.miss <= JSR_PROBE_DIR_MISS &&
        r.gain > 1.6 && r.gain < 2.6) vote = JSR_VOTE_LOW;
    const int thin = guard && vote == JSR_VOTE_LOW && r.edges < JSR_PROBE_LOW_EDGES; /* too little to say anything */
    if (vote == JSR_VOTE_LOW && (cls != 0 || !detect || thin)) vote = JSR_VOTE_NONE;
    /* DEAD only fills a window left without a vote. A PASS
     * or LOW from the responsive edges wins: a picture that is mostly static
     * art (a HUD, a cockpit) can still follow the labels where it is 3D. */
    if (guard && r.dead && !thin && vote == JSR_VOTE_NONE) vote = JSR_VOTE_DEAD;
    /* Direction try, while this window's class could still pass and no window
     * at >= 50 draws has. A picture that moves opposite to the labels
     * vertically is neither damped (LOW) nor still (DEAD); the run ends at the
     * first solved window that reads otherwise. */
    if (try_flip && v->verdict == JSR_VERIFY_NONE && (cls == 0 || v->lo_verdict == JSR_VERIFY_NONE)) {
        if (r.dir < 0) {
            if (v->flip_votes < (1 << 20)) v->flip_votes++;
            if (v->flip_votes <= JSR_PROBE_FLIP_HOLD) vote = JSR_VOTE_NONE;
            v->flip_phases |= 1u << (unsigned)(v->ring_fidx[0] & 3u);
            if (v->flip_votes >= JSR_PROBE_FLIP_VOTES && v->flip_phases == 15u) {
                /* Every count so far was taken against the other labels. */
                v->yflip = !v->yflip;
                v->flips++;
                v->flip_votes = 0;
                v->flip_phases = 0;
                v->ok = v->low = v->dead = v->dead_told = 0;
                v->lo_verdict = JSR_VERIFY_NONE;
                v->lo_ok = v->lo_dead = v->lo_dead_told = 0;
                v->backoff = 0;
                v->told &= ~(unsigned)(JSR_HOLD_DEAD | JSR_HOLD_SCREEN | JSR_HOLD_DRAWS);
                return JSR_EVENT_FLIP;
            }
        } else if (r.solved) {
            v->flip_votes = 0;
            v->flip_phases = 0;
        }
    }
    if (early && !cls && guard == 1 && v->auto_phase && v->verdict == JSR_VERIFY_NONE) {
        /* Five identical textured crops despite the changing labels, or
         * a measured LOW response in the right direction. Suppress only
         * provisional admission. A new crop arrives one frame late, so
         * allow six advances for a replacement window. No strike, verdict
         * or change to the game's settings comes from this test. */
        int fixed = vote == JSR_VOTE_DEAD && r.mad_same == 0.;
        for (int i = 1; fixed && i < 5; ++i)
            fixed = !memcmp(y[0], y[i], sizeof(v->ring_y[0]));
        if (fixed || (vote == JSR_VOTE_LOW && r.solved && r.gain >= 0. && r.miss <= JSR_PROBE_DIR_MISS))
            v->first_hold = 6;
    }
    int *dead = cls == 0 ? &v->dead : &v->lo_dead;
    int *told = cls == 0 ? &v->dead_told : &v->lo_dead_told;
    int event = JSR_EVENT_NONE;
    if (vote == JSR_VOTE_PASS && cls == 0) {
        v->first_pass = v->run >= 6 && v->run < JITTER_SHM_RING;
        v->ok_draws = v->ok++ ? (lo < v->ok_draws ? lo : v->ok_draws) : lo;
        v->low = 0;
        v->dead = 0;
        if (v->ok >= JSR_PROBE_PASS_VOTES) {
            v->confirming = 0;
            v->attempts = 0;
            v->recheck = JSR_PROBE_BACKOFF;
            v->verdict = JSR_VERIFY_PASS;
            v->pass_draws = v->ok_draws;
            return JSR_EVENT_PASS;
        }
    } else if (vote == JSR_VOTE_PASS) {
        v->lo_ok_draws = v->lo_ok++ ? (lo < v->lo_ok_draws ? lo : v->lo_ok_draws) : lo;
        v->lo_dead = 0;
        if (v->lo_ok >= JSR_PROBE_PASS_VOTES) {
            v->lo_verdict = JSR_VERIFY_PASS;
            v->lo_draws = v->lo_ok_draws;
            return JSR_EVENT_PASS;
        }
    } else if (vote == JSR_VOTE_LOW) {
        v->ok = 0;
        v->low++;
        v->dead = 0;
        if (v->low >= JSR_PROBE_LOW_VOTES) {
            v->verdict = JSR_VERIFY_SKIP;
            return JSR_EVENT_SKIP;
        }
    } else if (vote == JSR_VOTE_DEAD) {
        /* Not a latch: a later PASS still verifies, for example after a menu. */
        if (++*dead >= JSR_PROBE_DEAD_VOTES && !*told) {
            *told = 1;
            event = JSR_EVENT_DEAD;
        }
        /* Hundreds of draws, and for a long time nothing has moved with them,
         * nor ever before in this process: an orthographic camera gives every
         * vertex w == 1, which the layer spares as a page. It may try once. */
        if (cls == 0 && v->dead == JSR_PROBE_DEAD_VOTES + JSR_PROBE_ORTHO_VOTES &&
            (v->flags & JITTER_SHM_FLAG_ORTHO_OFFER) &&
            v->verdict == JSR_VERIFY_NONE && v->lo_verdict == JSR_VERIFY_NONE) event = JSR_EVENT_ORTHO;
    }
    /* Once DEAD is declared, a window that did not pass is followed by a pause. */
    if (*told && vote != JSR_VOTE_PASS) {
        v->backoff = JSR_PROBE_BACKOFF;
        v->dead_draws = hi;
    }
    return event;
}

/* After a resize the first five crops can be checked on input six.
 * Only the recursive accumulator can use that evidence before the
 * eight-frame ring is full. All draws including the current one must
 * clear the high floor. This never awards a verdict or changes the
 * two independent windows required by the strict or flat guard. */
static inline int jsr_verify_first_pass(const struct jsr_verify *v) {
    if (!v->first_pass || !v->auto_phase || v->need != 1 || v->run < 6 || v->run >= JITTER_SHM_RING ||
        v->verdict != JSR_VERIFY_NONE || v->candidate || v->confirming || v->flip_votes) return 0;
    for (uint32_t i = 0; i < v->run; ++i)
        if (v->run_draws[(v->run_pos + JITTER_SHM_RING - i) % JITTER_SHM_RING] < JSR_PROBE_MIN_DRAWS)
            return 0;
    return 1;
}

/* The temporal lock, by guard level (verify_jitter):
 *   0  admission alone.
 *   1  (default) admission, and either a provisional lock while the last
 *      JITTER_SHM_RING frames all had >= 50 jittered draws, as perspective
 *      play does (class 0 DEAD or AUTO-SKIP revokes it, a PASS confirms it),
 *      or the shorter run with positive evidence above, or a PASS in
 *      either class with those frames at jsr_verify_floor. A
 *      working 3D game at >= 50 draws therefore locks without waiting for the probe.
 *   2  admission and a PASS in either class, with the frames at its floor.
 *      Also at level 1 for a game without any depth buffer: nothing but the
 *      picture tells its scenes from its pages.
 * AUTO-SKIP holds every frame: the layer stops jittering the game. *hold says
 * why an admitted frame was held. */
static inline int jsr_verify_lock(const struct jsr_verify *v, int admitted, int guard, int *hold) {
    int why = JSR_HOLD_NONE;
    if (admitted && guard) {
        const int high = jsr_verify_run_at(v, JSR_PROBE_MIN_DRAWS) ||
                         (guard == 1 && !(v->flags & JITTER_SHM_FLAG_FLAT) && jsr_verify_first_pass(v));
        const int verified = v->verdict == JSR_VERIFY_PASS || v->lo_verdict == JSR_VERIFY_PASS;
        const int low = verified && jsr_verify_run_at(v, jsr_verify_floor(v));
        if (v->verdict == JSR_VERIFY_SKIP) why = JSR_HOLD_SKIP;
        /* With need == 1 the resolve finds the lag of the labels by itself, frame by frame
         * (jsr_acc_phase.frag). Only the vertical convention is still for the probe to tell. */
        else if (v->need == 1 ? v->candidate >= 4 : v->confirming || v->candidate) why = JSR_HOLD_UNVERIFIED;
        else if (high && v->verdict == JSR_VERIFY_PASS) why = JSR_HOLD_NONE;
        else if (high && v->dead_told) why = JSR_HOLD_DEAD;
        else if (high && v->first_hold && guard == 1 && v->need == 1 && !verified) why = JSR_HOLD_UNVERIFIED;
        else if (high && ((guard == 1 && !(v->flags & JITTER_SHM_FLAG_FLAT)) || low)) why = JSR_HOLD_NONE;
        else if (low) why = JSR_HOLD_NONE;
        else if (verified) why = JSR_HOLD_DRAWS;
        else if (v->lo_dead_told) why = JSR_HOLD_SCREEN;
        else why = JSR_HOLD_UNVERIFIED;
    }
    if (hold) *hold = why;
    return admitted && why == JSR_HOLD_NONE;
}

/* Optional display experiment for the first short run. High draw counts
 * permit a spatial offset only. They cannot prove that the picture
 * followed the labels, supply a lock, or override a negative probe. */
static inline int jsr_preview_offset(const struct jsr_verify *v, int guard, int hold) {
    if (guard != 1 || hold != JSR_HOLD_UNVERIFIED || !v->bound ||
        !(v->flags & JITTER_SHM_FLAG_ACTIVE) || (v->flags & JITTER_SHM_FLAG_FLAT) ||
        !v->auto_phase || v->need != 1 || v->verdict != JSR_VERIFY_NONE ||
        v->lo_verdict != JSR_VERIFY_NONE || v->low || v->dead || v->lo_dead ||
        v->dead_told || v->lo_dead_told || v->first_hold || v->candidate ||
        v->confirming || v->flip_votes || !v->run || v->run != v->seen ||
        v->run >= JITTER_SHM_RING) return 0;
    for (uint32_t i = 0; i < v->run; ++i)
        if (v->run_draws[(v->run_pos + JITTER_SHM_RING - i) % JITTER_SHM_RING] < JSR_PROBE_MIN_DRAWS)
            return 0;
    return 1;
}

/* 1 the first time a hold reason occurs for this identity. */
static inline int jsr_verify_tell(struct jsr_verify *v, int hold) {
    if (!hold || (v->told & (unsigned)hold)) return 0;
    v->told |= (unsigned)hold;
    return 1;
}

/* The same state for the app, which shows one line when the temporal resolve
 * is not running: the frame's hold (JSR_HOLD_* bits, as the caller has it,
 * JSR_HOLD_NOPROBE included), the verdict of each draw class and the process
 * they belong to. Without a bound identity there is no verdict and no process.
 * A verdict outlives the frames it came from: after AUTO-SKIP the layer stops
 * jittering, no frame is admitted or held, and verdict stays JSR_VERIFY_SKIP. */
struct jsr_hold_state { unsigned hold, verdict, low, game; };
static inline struct jsr_hold_state jsr_verify_state(const struct jsr_verify *v, int hold) {
    struct jsr_hold_state s;
    s.hold = (unsigned)hold & 63u;
    s.verdict = v->bound ? (unsigned)v->verdict : 0u;
    s.low = v->bound ? (unsigned)v->lo_verdict : 0u;
    s.game = v->bound ? v->game : 0u;
    return s;
}

#endif
