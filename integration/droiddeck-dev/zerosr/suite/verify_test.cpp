// Host checks for jitter_verify.h: the probe arithmetic against the hook's
// former code, and the lock gate on synthetic pictures with known jitter.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>
#include "../compositor/jitter_verify.h"

static std::atomic<int> checks;
#define CHECK(c) do { ++checks; if (!(c)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); std::exit(1); } } while (0)

static const int W = JSR_PROBE_W, H = JSR_PROBE_H, N = JSR_PROBE_N;
static const int RG[4][2] = {{-2,-6},{6,-2},{-6,2},{2,6}};
static const int GRID[4][2] = {{-4,-4},{4,-4},{-4,4},{4,4}}; // jitter_trial_layer.c GRID2X2, pattern 5

// ---------------------------------------------------------------------------
// The hook's probe before this change (jitter_sr_hook.h at 231996c3,
// jsr_probe_consume_ready), with its globals turned into this struct.
struct legacy {
    int done = 0, ok = 0, low = 0, ring_n = 0;
    uint64_t ring_fidx[5];
    float ring_jx[5], ring_jy[5];
    std::vector<float> ring_y = std::vector<float>(5 * N);
    double gain = 0, mad_same = 0, mad_cross = 0;
    int edges = 0, vote = 0; // last evaluated window: 0 none, 1 pass, 2 low
};

static int legacy_consume(legacy &g, uint64_t fidx, float jx, float jy, const float *luma, double sgn) {
    if (g.done) return 0;
    if (g.ring_n > 0 && fidx != g.ring_fidx[g.ring_n - 1] + 1) {
        g.ring_n = 0; /* discontinuity: restart 5-frame window */
    }
    if (g.ring_n == 5) {
        std::memmove(g.ring_fidx, g.ring_fidx + 1, 4 * sizeof(uint64_t));
        std::memmove(g.ring_jx, g.ring_jx + 1, 4 * sizeof(float));
        std::memmove(g.ring_jy, g.ring_jy + 1, 4 * sizeof(float));
        std::memmove(&g.ring_y[0], &g.ring_y[N], 4 * N * sizeof(float));
        g.ring_n = 4;
    }
    int k = g.ring_n++;
    g.ring_fidx[k] = fidx;
    g.ring_jx[k] = jx;
    g.ring_jy[k] = jy;
    std::memcpy(&g.ring_y[k * N], luma, N * sizeof(float));
    g.vote = 0; g.gain = g.mad_cross = 0; g.edges = 0;
    if (g.ring_n < 5) return 0;
    const float *y0 = &g.ring_y[0], *y1 = &g.ring_y[N], *y2 = &g.ring_y[2 * N];
    const float *y3 = &g.ring_y[3 * N], *y4 = &g.ring_y[4 * N];
    double mad_same = 0.0;
    for (int i = 0; i < N; i++) mad_same += std::fabs((double)y4[i] - (double)y0[i]);
    mad_same /= (double)N;
    g.mad_same = mad_same;
    if (mad_same > 1.2) { g.ring_n = 0; return 1; }
    double num = 0.0, den = 0.0, sum_dt = 0.0;
    int total_edges = 0;
    for (int m = 1; m <= 3; m++) {
        const float *ym = &g.ring_y[m * N];
        double sxx = 0.0, syy = 0.0, sxy = 0.0, sxt = 0.0, syt = 0.0;
        int edges = 0;
        for (int y = 1; y < H - 1; y++) {
            for (int x = 1; x < W - 1; x++) {
                int idx = y * W + x;
                if (std::fabs((double)y4[idx] - (double)y0[idx]) >= 2.0) continue;
                double c1 = std::fabs((double)y0[idx] - (double)y1[idx]);
                double c2 = std::fabs((double)y0[idx] - (double)y2[idx]);
                double c3 = std::fabs((double)y0[idx] - (double)y3[idx]);
                double cmax = c1 > c2 ? (c1 > c3 ? c1 : c3) : (c2 > c3 ? c2 : c3);
                if (cmax < 1.0) continue;
                double gx = 0.5 * ((double)y0[idx + 1] - (double)y0[idx - 1]);
                double gy = 0.5 * ((double)y0[idx + W] - (double)y0[idx - W]);
                if (gx * gx + gy * gy < 100.0) continue;
                double dt = (double)y0[idx] - (double)ym[idx];
                sum_dt += std::fabs(dt);
                sxx += gx * gx; syy += gy * gy; sxy += gx * gy;
                sxt += gx * dt; syt += gy * dt;
                edges++;
            }
        }
        if (edges < 200) { g.ring_n = 0; return 1; }
        double det = sxx * syy - sxy * sxy;
        if (std::fabs(det) < 1e-3) { g.ring_n = 0; return 1; }
        double dx = (syy * sxt - sxy * syt) / det;
        double dy = (sxx * syt - sxy * sxt) / det;
        double ex = sgn * (double)(g.ring_jx[m] - g.ring_jx[0]);
        double ey = sgn * (double)(g.ring_jy[m] - g.ring_jy[0]);
        num += dx * ex + dy * ey;
        den += ex * ex + ey * ey;
        total_edges += edges;
    }
    g.ring_n = 0;
    if (den < 1e-4 || total_edges <= 0) return 1;
    double gain = num / den;
    double mad_cross = sum_dt / (double)total_edges;
    g.gain = gain; g.mad_cross = mad_cross; g.edges = total_edges / 3;
    if (gain >= 0.55 && gain <= 1.45) {
        g.vote = 1;
        g.ok++;
        g.low = 0;
        if (g.ok >= 2) g.done = 1;
    } else if (gain < 0.35 && mad_cross >= 1.0) {
        g.vote = 2;
        g.ok = 0;
        g.low++;
        if (g.low >= 15) g.done = 1;
    }
    return 1;
}

// The hook's former per-frame gate in front of the probe (draws < 50 reset the ring).
static void legacy_frame(legacy &g, uint32_t draws, uint64_t fidx, float jx, float jy, const float *luma) {
    if (g.done) return;
    if (draws < JSR_PROBE_MIN_DRAWS) { g.ring_n = 0; return; }
    legacy_consume(g, fidx, jx, jy, luma, 1.0);
}

// ---------------------------------------------------------------------------
// Synthetic pictures. Content is drawn at x - gain * j, so it moves by +gain * j.
static thread_local uint32_t rng_state = 12345u;
static double noise() { // uniform in [-0.5, 0.5)
    rng_state = rng_state * 1664525u + 1013904223u;
    return (double)(rng_state >> 8) / 16777216.0 - 0.5;
}

static double texture(double x, double y) {
    const double tau = 6.283185307179586;
    double v = 128.0 + 45.0 * std::sin(tau * (0.11 * x + 0.07 * y)) +
               35.0 * std::sin(tau * (0.05 * x - 0.13 * y) + 1.0);
    v += 20.0 * std::tanh(3.0 * std::sin(tau * (0.023 * x + 0.031 * y)));
    return v;
}

enum Kind { TEXTURED, FLAT, LOGO, CLOUD };

struct Scene {
    Kind kind = TEXTURED;
    double gain = 1.0;   // how much of the label shows in the picture
    double pan = 0.0;    // camera motion, px per frame
    double grain = 0.8;  // per-frame noise amplitude before 8-bit rounding
    int flicker = 0;     // pixels of an unjittered animated patch
    double hud = 0.0;    // share of columns holding static textured art (a HUD or cockpit)
    // How the picture's shift differs from the layer's label (all off: as labelled).
    int vinv = 0;        // vertical opposite to the label
    int hinv = 0;        // horizontal opposite to the label
    int exch = 0;        // axes exchanged (before the signs)
    int lead = 0;        // the picture shows the label of this many frames later
    double sway = 0.0;   // share of rows with non-periodic outdoor foliage sway at rest
    double sky = 0.0;    // share of rows that are flat sky (not moving even during pan)
};

// The offset the picture of this frame is drawn with, from the layer's pattern table.
static void picture_offset(const Scene &s, const int (*tab)[2], uint64_t frame, float *px, float *py) {
    const unsigned p = (unsigned)((frame + (uint64_t)s.lead) % 4);
    float x = tab[p][0] / 16.0f, y = tab[p][1] / 16.0f;
    if (s.exch) { const float t = x; x = y; y = t; }
    *px = s.hinv ? -x : x;
    *py = s.vinv ? -y : y;
}

// The picture of one pixel before animation and grain.
static double picture_value(const Scene &s, uint64_t frame, float jx, float jy, int x, int y) {
    if (s.kind == FLAT) return 90.0;
    // A soft sky that drifts by, and HUD glyphs over it: they stand still and let some of it through.
    if (s.kind == CLOUD) {
        const double sky = 120.0 + 12.0 * std::sin(0.02 * x + 0.03 * y + 0.7 * (double)(frame % 4) + 0.02 * (double)frame);
        return x >= 100 && x < 100 + (int)s.hud && y >= 56 && y < 78 ? 0.75 * texture(1.7 * x + 40.0, 1.3 * y) + 0.25 * sky : sky;
    }
    if (s.kind == LOGO) return (x >= 110 && x < 122 && y >= 60 && y < 72) ? 200.0 : 90.0;
    if (y < s.sky * H) return 180.0; // flat unmoving sky
    if (x < s.hud * W) return texture(1.7 * x + 40.0, 1.3 * y); // not jittered, not moving
    return texture(x - s.gain * jx - s.pan * (double)frame, y - s.gain * jy);
}

// Drawing the texture is most of this test's time. Without camera motion a stream shows one of
// four offsets, so the pictures of the last few offsets are kept, computed by picture_value
// itself: every pixel is the same double as without the store.
static const double *still_picture(const Scene &s, uint64_t frame, float jx, float jy) {
    struct Entry { int kind = -1; double gain = 0, hud = 0; float jx = 0, jy = 0; std::vector<double> v; };
    static thread_local Entry store[16];
    static thread_local int next = 0;
    if (s.kind != TEXTURED || s.pan != 0.0 || s.sky != 0.0) return nullptr;
    for (Entry &e : store) {
        if (e.kind == s.kind && e.gain == s.gain && e.hud == s.hud && e.jx == jx && e.jy == jy) return e.v.data();
    }
    Entry &e = store[next];
    next = (next + 1) % 16;
    e.kind = s.kind; e.gain = s.gain; e.hud = s.hud; e.jx = jx; e.jy = jy;
    e.v.resize(N);
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) e.v[y * W + x] = picture_value(s, frame, jx, jy, x, y);
    }
    return e.v.data();
}

static void render(const Scene &s, uint64_t frame, float jx, float jy, uint8_t *rgba) {
    const double *still = still_picture(s, frame, jx, jy);
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            double v = still ? still[y * W + x] : picture_value(s, frame, jx, jy, x, y);
            // Period-4 animation (a blink in step with the RGSS4 cycle): still from ring[0] to ring[4].
            if (s.flicker && x < 60 && y < s.flicker / 60)
                v = 128.0 + 100.0 * std::sin(0.9 * x + 1.5707963267948966 * (double)(frame % 4));
            // Non-periodic outdoor foliage sway: pushes full-crop mad_same well above 1.2 at rest.
            if (s.sway > 0.0 && y >= (int)((1.0 - s.sway) * H))
                v = 128.0 + 80.0 * std::sin(0.7 * x + 0.5 * y + 1.13 * (double)frame);
            v += s.grain * noise();
            int q = (int)std::lround(v < 0 ? 0 : v > 255 ? 255 : v);
            uint8_t *p = rgba + 4 * (y * W + x);
            p[0] = p[1] = p[2] = (uint8_t)q;
            p[3] = 255;
        }
    }
}

// ---------------------------------------------------------------------------
// The hook's per-frame flow around the gate, without Vulkan.
struct Sim {
    jsr_history h{};
    jitter_shm_state s{};
    jsr_verify *v = nullptr;
    int guard = 1, detect = 1, try_flip = 1;
    uint64_t time = 1000000000ull;
    int events[JSR_EVENTS] = {};
    bool phase = false;
    int flip_frame = -1;
    int told = 0, pushes = 0, locked_frames = 0, admitted_frames = 0, first_lock = -1, refuted = 0, locked_refuted = 0;
    unsigned holds = 0;
    std::vector<uint8_t> rgba = std::vector<uint8_t>(4 * N);
    std::vector<float> luma = std::vector<float>(N);
    legacy old;

    explicit Sim(jsr_verify *state, int g, int pattern = 1, int det = 1, int flip = 1)
        : v(state), guard(g), detect(det), try_flip(flip) {
        std::memset(v, 0, sizeof(*v));
        jsr_verify_reset(v);
        s.flags = JITTER_SHM_FLAG_ACTIVE | JITTER_SHM_FLAG_WGUARD;
        s.game_pid = 44; s.mode = 2; s.pattern = (uint32_t)pattern;
        s.target_w = 1280; s.target_h = 720;
    }

    // One resolve of frame i. Returns the lock the resolve would use.
    int frame(uint64_t i, const Scene &scene, uint32_t draws) {
        const unsigned p = (unsigned)(i % 4);
        const int (*tab)[2] = s.pattern == 5 ? GRID : RG;
        time += 16666667;
        s.head_frame_idx = i;
        s.slots[i % JITTER_SHM_RING] = {i, time, p, 4, tab[p][0], tab[p][1], 1, draws};
        int step = jsr_sequence(&h, &s, i, time);
        const int active = step != JSR_INACTIVE;
        if (step == JSR_RESTART || !active) v->ring_n = 0;
        if (active) jsr_verify_bind(v, s.game_pid, s.mode, s.pattern, s.flags);
        jsr_verify_admit(v, step, draws);
        const int admitted = active && h.count == JITTER_SHM_RING;
        admitted_frames += admitted;
        float jx = tab[p][0] / 16.0f, jy = tab[p][1] / 16.0f;
        uint32_t visible = p;
        v->auto_phase = phase && guard && (s.pattern == 1 || s.pattern == 5);
        jsr_phase_label(v, &visible, &jx, &jy);
        if (admitted && step != JSR_REPEAT) {
            const int cls = jsr_verify_class(v, draws, guard);
            const int oracle = !old.done && draws >= JSR_PROBE_MIN_DRAWS;
            if (cls >= 0 || oracle) { // only when someone looks
                float px, py;
                picture_offset(scene, tab, i, &px, &py);
                render(scene, i, px, py, rgba.data());
            }
            jsr_verify_switch(v, cls);
            if (cls >= 0) {
                jsr_probe_result r;
                const int e = jsr_verify_push(v, i, jx, jy, draws, rgba.data(), JSR_PROBE_RGBA8, 1.0,
                                              guard, detect, try_flip, &r);
                pushes++;
                events[e]++;
                if (e == JSR_EVENT_PHASE) h.count = 0;
                if (e == JSR_EVENT_FLIP && flip_frame < 0) flip_frame = (int)i;
                refuted |= e == JSR_EVENT_DEAD || e == JSR_EVENT_SKIP;
            }
            if (oracle) {
                jsr_probe_luma(rgba.data(), N, JSR_PROBE_RGBA8, luma.data());
                legacy_frame(old, draws, i, jx, jy, luma.data());
            } else {
                legacy_frame(old, draws, i, jx, jy, nullptr); // resets its window below 50, or is done
            }
        }
        int hold = 0;
        const int locked = jsr_verify_lock(v, admitted, guard, &hold);
        if (jsr_verify_tell(v, hold)) { told++; holds |= (unsigned)hold; }
        if (!guard) CHECK(locked == admitted); // (g) admission alone, exactly as before
        if (locked && first_lock < 0) first_lock = (int)i;
        locked_frames += locked;
        locked_refuted += locked && refuted;
        return locked;
    }
};

static thread_local jsr_verify state_a, state_b; // each part of the test runs in its own thread

static void run(Sim &sim, uint64_t from, int n, const Scene &scene, uint32_t draws) {
    for (int k = 0; k < n; k++) sim.frame(from + (uint64_t)k, scene, draws);
}

// ---------------------------------------------------------------------------
static void test_luma() {
    uint8_t px[12] = {10, 20, 30, 255, 30, 20, 10, 255, 0, 0, 0, 0};
    const uint32_t w = 1023u | (512u << 10) | (0u << 20) | (3u << 30);
    std::memcpy(px + 8, &w, 4);
    float rgba[3], bgra[3], ten[3];
    jsr_probe_luma(px, 2, JSR_PROBE_RGBA8, rgba);
    jsr_probe_luma(px, 2, JSR_PROBE_BGRA8, bgra);
    jsr_probe_luma(px + 8, 1, JSR_PROBE_RGB10A2, ten);
    CHECK(rgba[0] == 0.299f * 10 + 0.587f * 20 + 0.114f * 30);
    CHECK(bgra[1] == rgba[0] && bgra[0] == rgba[1]);
    CHECK(std::fabs(ten[0] - (0.299f * 255.0f + 0.587f * 512.0f * (255.0f / 1023.0f))) < 1e-3f);
}

// The window arithmetic matches the former hook bit for bit on every branch.
static void test_oracle() {
    std::vector<uint8_t> rgba(4 * N);
    std::vector<float> frames(5 * N);
    int votes[3] = {0, 0, 0}, rejected = 0;
    for (int t = 0; t < 160; t++) {
        Scene s;
        s.kind = t % 23 == 0 ? FLAT : t % 19 == 0 ? LOGO : TEXTURED;
        s.gain = -1.6 + 3.2 * (noise() + 0.5);
        s.pan = t % 7 == 0 ? 0.05 + 0.3 * (noise() + 0.5) : 0.0;
        s.grain = 3.0 * (noise() + 0.5);
        s.flicker = t % 3 == 0 ? (int)(60 * 120 * (noise() + 0.5)) : 0;
        const uint64_t base = 1000 + 8 * (uint64_t)t + (uint64_t)(t % 4);
        legacy old;
        float jx[5], jy[5];
        for (int k = 0; k < 5; k++) {
            const unsigned p = (unsigned)((base + k) % 4);
            jx[k] = RG[p][0] / 16.0f; jy[k] = RG[p][1] / 16.0f;
            render(s, base + k, jx[k], jy[k], rgba.data());
            jsr_probe_luma(rgba.data(), N, JSR_PROBE_RGBA8, &frames[k * N]);
            legacy_consume(old, base + k, jx[k], jy[k], &frames[k * N], 1.0);
        }
        const float *y[5] = {&frames[0], &frames[N], &frames[2 * N], &frames[3 * N], &frames[4 * N]};
        jsr_probe_result r;
        const int vote = jsr_probe_window(y, jx, jy, 1.0, W, H, &r);
        CHECK(vote == old.vote);
        CHECK(r.mad_same == old.mad_same);
        CHECK(r.gain == old.gain && r.mad_cross == old.mad_cross);
        if (old.gain != 0.0) CHECK(r.edges == old.edges);
        votes[vote]++;
        rejected += r.mad_same > 1.2;
    }
    // Every outcome of the former code was exercised.
    CHECK(votes[JSR_VOTE_NONE] > 0 && votes[JSR_VOTE_PASS] > 0 && votes[JSR_VOTE_LOW] > 0 && rejected > 0);
}

// Give every eligible gradient its exact labelled change. Quiet edges
// still vote in the histogram. The final plane also exercises the
// partially stationary branch and the rejection of weak texture.
static void test_probe_support(int w, int h) {
    const int n = w * h;
    std::vector<float> frames(5 * n);
    const float *y[5] = {};
    float jx[5], jy[5];
    for (int k = 0; k < 5; k++) {
        y[k] = frames.data() + k * n;
        jx[k] = RG[k % 4][0] / 16.0f;
        jy[k] = RG[k % 4][1] / 16.0f;
    }
    for (int i = 0; i < n; i++) {
        frames[i] = 48.0f + 12 * ((i % w) % 8) + 8 * ((i / w) % 8);
        frames[4 * n + i] = frames[i] + (i % 7 == 0 ? 14.0f : 0.0f);
    }
    int edges = 0, samples = 0, minimum = n, followed = 0, cyclic = 0;
    double sum = 0.0;
    for (int k = 1; k < 4; k++) {
        int contributing = 0;
        for (int row = 1; row < h - 1; row++) {
            for (int col = 1; col < w - 1; col++) {
                const int i = row * w + col;
                const float gx = (frames[i + 1] - frames[i - 1]) * 0.5f;
                const float gy = (frames[i + w] - frames[i - w]) * 0.5f;
                const bool quiet = i % 5 == 0;
                float change[4] = {};
                for (int m = 1; m < 4; m++)
                    change[m] = gx * (jx[m] - jx[0]) + gy * (jy[m] - jy[0]);
                frames[k * n + i] = frames[i] - (quiet ? 0.0f : change[k]);
                if (i % 7 == 0) continue;
                if (!quiet) {
                    edges += k == 1;
                    sum += std::fabs(change[k]);
                }
                if (std::fabs(change[k]) < 2.0f) continue;
                contributing++;
                followed += !quiet;
                cyclic += !quiet && (std::fabs(change[1]) >= 8.0f || std::fabs(change[2]) >= 8.0f ||
                                      std::fabs(change[3]) >= 8.0f);
            }
        }
        samples += contributing;
        minimum = std::min(minimum, contributing);
    }
    jsr_probe_result r;
    CHECK(jsr_probe_window(y, jx, jy, 1.0, w, h, &r) == JSR_VOTE_PASS);
    CHECK(r.solved && !r.dead && r.gain == 1.0 && r.mad_same > JSR_PROBE_MAD_SAME);
    CHECK(r.edges == edges && r.texels == minimum && r.mad_cross == sum / (3 * edges));
    CHECK(r.follow == (double)followed / samples && r.cyclic == (double)cyclic / samples);

    for (int i = 0; i < n; i++) {
        frames[i] = i == n / 2 ? 192.0f : 80.0f;
        frames[4 * n + i] = frames[i] + (i % 7 == 0 ? 14.0f : 0.0f);
    }
    CHECK(jsr_probe_window(y, jx, jy, 1.0, w, h, &r) == JSR_VOTE_NONE);
    CHECK(r.mad_same > JSR_PROBE_MAD_SAME && !r.solved && !r.dead && !r.texels && !r.edges);
}

// Guard off: the vote stream, counters and verdict follow the former hook exactly,
// including frames below the draw floor and gaps in the frame index.
static void test_guard_off_matches_former_probe() {
    const Scene scenes[3] = {Scene{TEXTURED, 1.0, 0, 0.8, 0}, Scene{TEXTURED, 0.2, 0, 0.8, 0},
                             Scene{TEXTURED, 0.0, 0, 0.8, 2400}};
    for (const Scene &scene : scenes) {
        Sim sim(&state_a, 0);
        uint64_t i = 100;
        for (int burst = 0; burst < 40 && !sim.old.done; burst++) {
            const uint32_t draws = burst % 5 == 2 ? 1u : 300u;
            const int n = 7 + burst % 6;
            for (int k = 0; k < n; k++, i++) {
                sim.frame(i, scene, draws);
                CHECK((sim.v->verdict != JSR_VERIFY_NONE) == sim.old.done);
                CHECK(sim.v->ok == sim.old.ok && sim.v->low == sim.old.low);
            }
            if (burst % 9 == 4) i += 3; // a gap restarts admission and the window
        }
        std::printf("guard off, gain %.1f flicker %d: frames=%d ok=%d low=%d done=%d dead_events=%d\n",
                    scene.gain, scene.flicker, (int)(i - 100), sim.old.ok, sim.old.low, sim.old.done,
                    sim.events[JSR_EVENT_DEAD]);
        if (scene.gain > 0) CHECK(sim.old.done && sim.events[JSR_EVENT_PASS] + sim.events[JSR_EVENT_SKIP] == 1);
    }
}

// What the app is told (hold.live): the frame's hold bits and the bound identity's verdicts.
static void test_state_for_the_app() {
    static jsr_verify v;
    // Nothing bound: no verdict and no process, whatever the memory holds.
    std::memset(&v, 0x5a, sizeof(v));
    v.bound = 0;
    jsr_hold_state s = jsr_verify_state(&v, JSR_HOLD_NONE);
    CHECK(s.hold == 0 && s.verdict == 0 && s.low == 0 && s.game == 0);
    jsr_verify_reset(&v);
    CHECK(jsr_verify_bind(&v, 4321, 2, 1, 5) == 1);
    s = jsr_verify_state(&v, JSR_HOLD_UNVERIFIED);
    CHECK(s.hold == 1 && s.verdict == JSR_VERIFY_NONE && s.low == JSR_VERIFY_NONE && s.game == 4321);
    // Each reason is its own bit below 64, and nothing above them leaves.
    const int reasons[] = {JSR_HOLD_NONE, JSR_HOLD_UNVERIFIED, JSR_HOLD_DRAWS, JSR_HOLD_DEAD,
                           JSR_HOLD_SKIP, JSR_HOLD_NOPROBE, JSR_HOLD_SCREEN};
    unsigned all = 0;
    for (int hold : reasons) {
        CHECK(jsr_verify_state(&v, hold).hold == (unsigned)hold);
        CHECK(!(all & (unsigned)hold));
        all |= (unsigned)hold;
    }
    CHECK(all == 63 && jsr_verify_state(&v, 64 | 128 | JSR_HOLD_SCREEN).hold == JSR_HOLD_SCREEN);
    v.verdict = JSR_VERIFY_PASS;
    v.lo_verdict = JSR_VERIFY_PASS;
    s = jsr_verify_state(&v, JSR_HOLD_DRAWS);
    CHECK(s.hold == 2 && s.verdict == 1 && s.low == 1 && s.game == 4321);
    // Another process: nothing of the former one is left.
    CHECK(jsr_verify_bind(&v, 999, 2, 1, 5) == 1);
    s = jsr_verify_state(&v, JSR_HOLD_NONE);
    CHECK(s.hold == 0 && s.verdict == 0 && s.low == 0 && s.game == 999);

    // A game whose picture does not follow the jitter: AUTO-SKIP holds it, and the verdict
    // stays with its process once the layer has stopped and no frame is admitted any more.
    Sim sim(&state_a, 1);
    run(sim, 7, 120, Scene{TEXTURED, 0.2, 0, 0.8, 0}, 300);
    CHECK(sim.v->verdict == JSR_VERIFY_SKIP && sim.events[JSR_EVENT_SKIP] == 1);
    int hold = -1;
    CHECK(!jsr_verify_lock(sim.v, 1, 1, &hold) && hold == JSR_HOLD_SKIP);
    s = jsr_verify_state(sim.v, hold);
    CHECK(s.hold == 8 && s.verdict == JSR_VERIFY_SKIP && s.low == 0 && s.game == 44);
    CHECK(!jsr_verify_lock(sim.v, 0, 1, &hold) && hold == JSR_HOLD_NONE);
    s = jsr_verify_state(sim.v, hold);
    CHECK(s.hold == 0 && s.verdict == JSR_VERIFY_SKIP && s.game == 44);
}

// ---------------------------------------------------------------------------
// The direction try (JSR_EVENT_FLIP).
static Scene arranged(int lead, int exch, int hinv, int vinv, double gain, double grain) {
    Scene s;
    s.gain = gain; s.grain = grain;
    s.lead = lead; s.exch = exch; s.hinv = hinv; s.vinv = vinv;
    return s;
}

// One window on a clean picture: what the two fits read.
static void test_direction_window() {
    std::vector<uint8_t> rgba(4 * N);
    std::vector<float> frames(5 * N);
    for (int pattern : {1, 5}) {
        const int (*tab)[2] = pattern == 5 ? GRID : RG;
        for (int vinv : {0, 1}) {
            for (uint64_t base : {400u, 401u, 402u, 403u}) { // every start phase
                Scene s = arranged(0, 0, 0, vinv, 1.0, 0.6);
                float jx[5], jy[5];
                for (int k = 0; k < 5; k++) {
                    const unsigned p = (unsigned)((base + k) % 4);
                    float px, py;
                    jx[k] = tab[p][0] / 16.0f; jy[k] = tab[p][1] / 16.0f;
                    picture_offset(s, tab, base + k, &px, &py);
                    render(s, base + k, px, py, rgba.data());
                    jsr_probe_luma(rgba.data(), N, JSR_PROBE_RGBA8, &frames[k * N]);
                }
                const float *y[5] = {&frames[0], &frames[N], &frames[2 * N], &frames[3 * N], &frames[4 * N]};
                jsr_probe_result r;
                const int vote = jsr_probe_window(y, jx, jy, 1.0, W, H, &r);
                CHECK(r.solved);
                if (vinv) {
                    CHECK(r.dir == -1 && vote != JSR_VOTE_PASS);
                    CHECK(r.gain_flip > 0.9 && r.gain_flip < 1.1 && r.miss_flip < 0.05 && r.miss > 0.7);
                    // The ideal labelled gain: +-0.4 with RGSS4, 0 with GRID2X2.
                    CHECK(std::fabs(std::fabs(r.gain) - (pattern == 5 ? 0.0 : 0.4)) < 0.05);
                } else {
                    CHECK(r.dir == 1 && vote == JSR_VOTE_PASS);
                    CHECK(r.gain > 0.9 && r.gain < 1.1 && r.miss < 0.05 && r.miss_flip > 0.7);
                }
            }
        }
    }
}

static void test_direction_inverted(int pattern) {
    // (n1) The picture moves opposite to the labels vertically (slot t66, Gloomwood). One
    // FLIP at the fourth window, then the check passes against the inverted labels and the
    // lock holds: at every guard level, with and without the skip, both patterns, and with
    // the weaker responses and coarser grain of a real picture.
    for (int guard : {0, 1, 2}) {
        for (int detect : {0, 1}) {
            if (!guard && !detect) continue; // the hook runs no probe then
            for (double gain : {1.0, 0.83}) {
                for (double grain : {0.6, 3.0}) {
                    Sim sim(&state_a, guard, pattern, detect);
                    run(sim, 7, 120, arranged(0, 0, 0, 1, gain, grain), 297);
                    CHECK(sim.events[JSR_EVENT_FLIP] == 1 && sim.v->yflip == 1 && sim.v->flips == 1);
                    // Admitted from the eighth frame; four windows of five frames.
                    CHECK(sim.flip_frame == 7 + 7 + 4 * 5 - 1);
                    CHECK(sim.events[JSR_EVENT_SKIP] == 0 && sim.events[JSR_EVENT_DEAD] == 0);
                    CHECK(sim.v->verdict == JSR_VERIFY_PASS && sim.events[JSR_EVENT_PASS] == 1);
                    CHECK(sim.frame(127, arranged(0, 0, 0, 1, gain, grain), 297) == 1);
                    CHECK(!(sim.holds & (JSR_HOLD_DEAD | JSR_HOLD_SKIP)));
                }
            }
        }
    }
}

static void test_direction_off() {
    // (n2) The try switched off: with the skip on the same picture ends in AUTO-SKIP, as on
    // the Thor (slot t65); with the skip off it is never verified.
    Sim skip(&state_a, 1, 1, 1, 0);
    run(skip, 7, 400, arranged(0, 0, 0, 1, 1.0, 0.8), 297);
    CHECK(skip.events[JSR_EVENT_FLIP] == 0 && skip.v->yflip == 0);
    CHECK(skip.v->verdict == JSR_VERIFY_SKIP && skip.events[JSR_EVENT_SKIP] == 1);
    Sim dead(&state_a, 1, 1, 0, 0);
    run(dead, 7, 400, arranged(0, 0, 0, 1, 1.0, 0.8), 297);
    CHECK(dead.events[JSR_EVENT_FLIP] == 0 && dead.v->yflip == 0);
    // Never verified. (On the Thor the same state said DEAD; this texture's gradients do
    // not spread the per-pixel gains evenly around 0, so DEAD does not fire here.)
    CHECK(dead.events[JSR_EVENT_PASS] == 0 && dead.events[JSR_EVENT_SKIP] == 0);
    CHECK(dead.v->verdict == JSR_VERIFY_NONE && dead.v->lo_verdict == JSR_VERIFY_NONE);
}

static std::atomic<int> streams, flips;
static void test_direction_arranged(int lead, int exch) {
    // (n3) Must not flip, RGSS4: every other arrangement of lead, exchange and signs, at
    // four responses and three grains, 160 frames each. Right labels are in the list.
    for (int hinv : {0, 1}) {
        for (int vinv : {0, 1}) {
            if (!lead && !exch && !hinv && vinv) continue; // the one that must flip
            for (double gain : {1.0, 0.83, 0.55, 0.33}) {
                for (double grain : {0.6, 2.0, 3.0}) {
                    Sim sim(&state_a, 1, 1, 1);
                    run(sim, 7, 160, arranged(lead, exch, hinv, vinv, gain, grain), 297);
                    streams++;
                    flips += sim.events[JSR_EVENT_FLIP];
                }
            }
        }
    }
}

static void test_direction_right(int guard) {
    // (n4) Must not flip: right labels from full response down to none, a picture that is
    // partly static art, a slow pan, a blink in step with the cycle, flat and near-flat
    // pictures, and one credited draw. None of the earlier verdicts changes either.
    for (uint32_t draws : {1u, 300u}) {
        for (const Scene &scene : {Scene{}, Scene{TEXTURED, 0.65, 0, 0.8, 0}, Scene{TEXTURED, 0.33, 0, 0.8, 0},
                                   Scene{TEXTURED, 0.2, 0, 0.8, 0}, Scene{TEXTURED, 0.05, 0, 0.8, 0},
                                   Scene{TEXTURED, 0.0, 0, 0.8, 0}, Scene{TEXTURED, 1.0, 0, 0.8, 0, 0.7},
                                   Scene{TEXTURED, 1.0, 0.3, 0.8, 0}, Scene{TEXTURED, 0.0, 0, 0.8, 2400},
                                   Scene{FLAT, 0.0, 0, 0.8, 0}, Scene{LOGO, 1.0, 0, 0.8, 0}}) {
            Sim with(&state_a, guard, 1, 1, 1), without(&state_b, guard, 1, 1, 0);
            const uint32_t seed = rng_state; // the same grain for both
            run(with, 7, 240, scene, draws);
            rng_state = seed;
            run(without, 7, 240, scene, draws);
            CHECK(with.events[JSR_EVENT_FLIP] == 0 && with.v->yflip == 0);
            for (int e = 0; e < 4; e++) CHECK(with.events[e] == without.events[e]);
            CHECK(with.v->verdict == without.v->verdict && with.v->lo_verdict == without.v->lo_verdict);
            CHECK(with.locked_frames == without.locked_frames && with.holds == without.holds);
        }
    }
}

static void test_direction_rules() {
    // (n5) The label follows the picture until a window at >= 50 draws passes. Inverted below
    // 50 draws (a PASS there), then the picture at >= 50 draws turns the other way: a second
    // flip, which also withdraws the PASS from below 50, and the check passes as labelled.
    // After that PASS nothing flips any more. A new identity (the layer changed its flag)
    // starts as labelled again.
    {
        Sim sim(&state_a, 1, 1, 1);
        const Scene inv = arranged(0, 0, 0, 1, 1.0, 0.8);
        run(sim, 7, 60, inv, 40);
        CHECK(sim.events[JSR_EVENT_FLIP] == 1 && sim.v->yflip == 1 && sim.v->lo_verdict == JSR_VERIFY_PASS);
        run(sim, 67, 60, Scene{}, 297); // as the layer labels it, so opposite to what is now used
        CHECK(sim.events[JSR_EVENT_FLIP] == 2 && sim.v->yflip == 0 && sim.v->flips == 2);
        CHECK(sim.v->verdict == JSR_VERIFY_PASS && sim.events[JSR_EVENT_SKIP] == 0);
        run(sim, 127, 200, inv, 297);
        CHECK(sim.events[JSR_EVENT_FLIP] == 2 && sim.v->yflip == 0);
        sim.s.flags |= JITTER_SHM_FLAG_FLIP_Y;
        run(sim, 327, 60, inv, 297);
        CHECK(sim.v->flips == 1 && sim.v->yflip == 1 && sim.v->verdict == JSR_VERIFY_PASS);
    }
    // (n6) Below 50 draws a window may not overrule a PASS. Verified as labelled at >= 50
    // draws, then a screen below 50 that reads vertical-inverted: no flip. And with a PASS
    // only from below 50, windows below 50 that read inverted do not flip either.
    {
        Sim sim(&state_a, 1, 1, 1);
        run(sim, 7, 60, Scene{}, 297);
        CHECK(sim.v->verdict == JSR_VERIFY_PASS && sim.v->yflip == 0);
        run(sim, 67, 200, arranged(0, 0, 0, 1, 1.0, 0.8), 40);
        CHECK(sim.events[JSR_EVENT_FLIP] == 0 && sim.v->yflip == 0);
        Sim low(&state_a, 1, 1, 1);
        run(low, 7, 60, Scene{}, 40);
        CHECK(low.v->lo_verdict == JSR_VERIFY_PASS && low.v->yflip == 0);
        run(low, 67, 200, arranged(0, 0, 0, 1, 1.0, 0.8), 40);
        CHECK(low.events[JSR_EVENT_FLIP] == 0 && low.v->yflip == 0);
    }
    // (n7) The run must be unbroken over solved windows and cover all four start phases:
    // three inverted windows, one as labelled, three inverted do not flip; windows without
    // rest (a pan) in between do not break the run.
    {
        Sim sim(&state_a, 2, 1, 0);
        const Scene inv = arranged(0, 0, 0, 1, 1.0, 0.8);
        run(sim, 7, 7 + 15, inv, 297);          // admission (7 frames) and three windows
        CHECK(sim.v->flip_votes == 3);
        run(sim, 29, 5, Scene{}, 297);          // one window as labelled
        CHECK(sim.v->flip_votes == 0 && sim.events[JSR_EVENT_FLIP] == 0);
        run(sim, 34, 15, inv, 297);
        CHECK(sim.v->flip_votes == 3 && sim.events[JSR_EVENT_FLIP] == 0);
        Scene pan = inv;
        pan.pan = 0.7;
        run(sim, 49, 10, pan, 297);             // two windows that are not at rest
        CHECK(sim.v->flip_votes == 3);
        // The fourth vote. Its window starts at phase 3 like the second one (39), and the
        // run so far holds phases 2, 3 and 0, so the flip waits for a window at phase 1.
        run(sim, 59, 5, inv, 297);
        CHECK(sim.v->flip_votes == 4 && sim.v->flip_phases == 13u && sim.events[JSR_EVENT_FLIP] == 0);
        run(sim, 64, 10, inv, 297);             // phases 0 and 1
        CHECK(sim.events[JSR_EVENT_FLIP] == 1 && sim.v->yflip == 1 && sim.flip_frame == 73);
    }
    // (n8) A run that never reaches all four start phases holds back twelve windows and no
    // more. Two inverted windows, then two windows of a pan (no vote, the run goes on), and
    // so on: the solved windows start at two phases only. No flip, and the outcome is the one
    // with the try off: with the skip on AUTO-SKIP, six rounds (twelve windows) later; with
    // it off neither run is verified.
    for (int detect : {1, 0}) {
        Sim on(&state_a, 1, 1, detect, 1), off(&state_b, 1, 1, detect, 0);
        const Scene inv = arranged(0, 0, 0, 1, 1.0, 0.8);
        Scene pan = inv;
        pan.pan = 0.7;
        int skip_on = -1, skip_off = -1;
        const uint32_t seed = rng_state;
        for (Sim *sim : {&on, &off}) {
            rng_state = seed; // the same grain for both
            int &skip = sim == &on ? skip_on : skip_off;
            run(*sim, 7, 7, inv, 297); // admission
            for (int c = 0; c < 30; c++) {
                run(*sim, 14 + 20 * (uint64_t)c, 10, inv, 297);
                run(*sim, 24 + 20 * (uint64_t)c, 10, pan, 297);
                if (skip < 0 && sim->events[JSR_EVENT_SKIP]) skip = c;
            }
        }
        std::printf("direction try, two start phases, skip %s: on skip round %d flip_phases %u, off skip round %d\n",
                    detect ? "on" : "off", skip_on, on.v->flip_phases, skip_off);
        CHECK(on.events[JSR_EVENT_FLIP] == 0 && on.v->yflip == 0 && off.events[JSR_EVENT_FLIP] == 0);
        for (int e : {JSR_EVENT_PASS, JSR_EVENT_SKIP, JSR_EVENT_DEAD}) CHECK(on.events[e] == off.events[e]);
        CHECK(on.v->verdict == off.v->verdict && on.v->lo_verdict == off.v->lo_verdict);
        if (detect) {
            CHECK(off.v->verdict == JSR_VERIFY_SKIP && skip_off >= 0 && skip_on == skip_off + JSR_PROBE_FLIP_HOLD / 2);
        } else {
            CHECK(off.v->verdict == JSR_VERIFY_NONE);
        }
    }
}

static void test_phase() {
    for (int guard : {1, 2}) for (int lead = 0; lead < 4; ++lead)
    for (int yflip : {0, 1}) for (int start = 0; start < 4; ++start) {
        Sim sim(&state_a, guard);
        sim.phase = true;
        const Scene scene = arranged(lead, 0, 0, yflip, 0.83, 2.);
        run(sim, start, 27, scene, 1802);
        if (lead) {
            CHECK(sim.events[JSR_EVENT_PHASE] == 1 && sim.v->confirming);
            CHECK(sim.v->verdict == JSR_VERIFY_NONE);
            CHECK(!sim.frame(start + 27, scene, 1802));
        } else sim.frame(start + 27, scene, 1802);
        run(sim, start + 28, 50, scene, 1802);
        CHECK(sim.events[JSR_EVENT_SKIP] == 0 && sim.events[JSR_EVENT_PASS] == 1);
        CHECK(sim.v->rotation == lead && sim.v->yflip == yflip && !sim.v->confirming);
        for (uint32_t p = 0; p < 4; ++p) {
            uint32_t visible = p;
            float x = RG[p][0]/16.f, y = RG[p][1]/16.f;
            jsr_phase_label(sim.v, &visible, &x, &y);
            CHECK(visible == ((p + lead) & 3u));
            CHECK(x == RG[visible][0]/16.f && y == (yflip ? -1 : 1)*RG[visible][1]/16.f);
        }
    }
    Sim change(&state_a, 2);
    change.phase = true;
    int frame = 0;
    for (int lead : {0, 3, 1, 2, 0}) {
        run(change, frame, 340, arranged(lead, 0, 0, 0, 0.86, 1.), 1802);
        frame += 340;
        CHECK(change.v->rotation == lead && change.v->verdict == JSR_VERIFY_PASS);
    }
    CHECK(change.events[JSR_EVENT_PHASE] == 4);
    CHECK(jsr_verify_bind(change.v, 45, 2, 1, change.s.flags));
    CHECK(!change.v->rotation && !change.v->candidate && !change.v->verdict);
    for (int lead = 0; lead < 4; ++lead) {
        Sim weak(&state_a, 1);
        weak.phase = true;
        run(weak, 0, 150, arranged(lead, 0, 0, 0, 0.2, 0.6), 1802);
        CHECK(!weak.events[JSR_EVENT_PHASE] && weak.events[JSR_EVENT_SKIP] == 1);
        Sim menu(&state_a, 1);
        menu.phase = true;
        run(menu, 0, 120, arranged(lead, 0, 0, 0, 0.85, 0.8), 1);
        CHECK(!menu.events[JSR_EVENT_PHASE] && !menu.events[JSR_EVENT_SKIP]);
    }
    Sim drift(&state_a, 2);
    drift.phase = true;
    Scene moving = arranged(2, 0, 0, 0, 0.85, 0.8);
    moving.pan = 1.0;
    run(drift, 0, 70, moving, 1802);
    CHECK(!drift.events[JSR_EVENT_PHASE] && !drift.locked_frames);
    run(drift, 70, 15, arranged(1, 0, 0, 0, 0.85, 0.8), 1802);
    run(drift, 85, 15, arranged(2, 0, 0, 0, 0.85, 0.8), 1802);
    CHECK(!drift.events[JSR_EVENT_PHASE]);

    // Outdoor scene at camera rest with non-periodic swaying foliage: must still detect lead=3
    // (lag=1) and reach PASS.
    for (int guard : {1, 2}) {
        Sim foliage(&state_a, guard);
        foliage.phase = true;
        Scene out = arranged(3, 0, 0, 0, 0.86, 0.6);
        out.sway = 0.16;
        run(foliage, 0, 90, out, 204);
        CHECK(foliage.events[JSR_EVENT_PHASE] == 1 && foliage.v->rotation == 3);
        CHECK(foliage.v->verdict == JSR_VERIFY_PASS && foliage.events[JSR_EVENT_SKIP] == 0);
    }
    // 70% flat sky + 30% panning ground: textured stationary share is tiny, must stay NONE.
    {
        Sim skypan(&state_a, 2);
        skypan.phase = true;
        Scene sp = arranged(3, 0, 0, 0, 0.9, 0.5);
        sp.sky = 0.70;
        sp.pan = 0.4;
        run(skypan, 0, 90, sp, 204);
        CHECK(!skypan.events[JSR_EVENT_PHASE] && skypan.v->verdict == JSR_VERIFY_NONE && !skypan.locked_frames);
    }
    // GRID2X2 (pattern 5) auto-phase recovers lead=1, 2, 3 without yflip aliasing tie.
    for (int lead = 0; lead < 4; ++lead) {
        Sim g2(&state_a, 2, 5);
        g2.phase = true;
        run(g2, 0, 90, arranged(lead, 0, 0, 0, 0.90, 0.8), 297);
        CHECK(g2.v->rotation == lead && g2.v->verdict == JSR_VERIFY_PASS);
        CHECK(g2.events[JSR_EVENT_PHASE] == (lead != 0));
    }
}

// The recursive accumulator (need = 1) wants enough labelled frames, not an
// unbroken run: a game that outruns the compositor drops frames all the time.
static void test_gaps() {
    for (uint32_t need : {0u, 1u}) {
        jsr_verify v{};
        jsr_verify_bind(&v, 7, 1, 1, 1);
        v.need = need;
        int first = 0, hold;
        for (int i = 1; i <= 24; ++i) {                      // every third frame is missing
            jsr_verify_admit(&v, i % 2 ? JSR_RESTART : JSR_ADVANCE, 297);
            if (jsr_verify_lock(&v, 1, 1, &hold) && !first) first = i;
        }
        CHECK(first == (need ? (int)JITTER_SHM_RING : 0));
        jsr_verify_admit(&v, JSR_ADVANCE, 3);                // a menu holds it, need or not
        CHECK(!jsr_verify_lock(&v, 1, 1, &hold));
        for (int i = 0; i < 8; ++i) jsr_verify_admit(&v, i ? JSR_ADVANCE : JSR_RESTART, 297);
        CHECK(jsr_verify_lock(&v, 1, 1, &hold));
        jsr_verify_admit(&v, JSR_INACTIVE, 0);               // so does a frame without a label
        jsr_verify_admit(&v, JSR_RESTART, 297);
        CHECK(!jsr_verify_lock(&v, 1, 1, &hold));
        v.verdict = JSR_VERIFY_PASS; v.pass_draws = 297;     // proven labels: the first frame is enough
        CHECK(jsr_verify_lock(&v, 1, 1, &hold) == (int)need);
    }
}

// The crop from input i is available on input i+1. A size change
// discards the old verdict, even when the next label has the same owner.
static void test_preview_offset() {
    struct jsr_verify v;
    jsr_verify_reset(&v);
    CHECK(jsr_verify_bind(&v, 17, 2, 1, JITTER_SHM_FLAG_ACTIVE));
    v.need = 1;
    v.auto_phase = 1;
    const int wait = JSR_HOLD_UNVERIFIED;
    CHECK(!jsr_preview_offset(&v, 1, wait));
    for (unsigned i=0; i<JITTER_SHM_RING; ++i) {
        jsr_verify_admit(&v, i ? JSR_ADVANCE : JSR_RESTART, 204);
        const auto before = v;
        CHECK(jsr_preview_offset(&v, 1, wait) == (i+1 < JITTER_SHM_RING));
        CHECK(!jsr_preview_offset(&v, 2, wait));
        CHECK(!jsr_preview_offset(&v, 0, wait));
        CHECK(!jsr_preview_offset(&v, 1, JSR_HOLD_NONE));
        CHECK(!jsr_preview_offset(&v, 1, JSR_HOLD_NOPROBE));
        CHECK(!jsr_preview_offset(&v, 1, JSR_HOLD_DEAD));
        CHECK(!jsr_preview_offset(&v, 1, JSR_HOLD_SCREEN));
        CHECK(!jsr_preview_offset(&v, 1, JSR_HOLD_SKIP));
        CHECK(v.run == before.run && v.seen == before.seen && v.verdict == before.verdict);
        for (int reason = 0; reason < 12; ++reason) {
            auto other = v;
            switch (reason) {
                case 0: other.first_hold = 1; break;
                case 1: other.low = 1; break;
                case 2: other.dead = 1; break;
                case 3: other.flags |= JITTER_SHM_FLAG_FLAT; break;
                case 4: other.flags = 0; break;
                case 5: other.verdict = JSR_VERIFY_SKIP; break;
                case 6: other.auto_phase = 0; break;
                case 7: other.candidate = 1; break;
                case 8: other.confirming = 1; break;
                case 9: other.flip_votes = 1; break;
                case 10: other.run_draws[other.run_pos] = 49; break;
                case 11: other.need = 0; break;
            }
            CHECK(!jsr_preview_offset(&other, 1, wait));
        }
    }
    jsr_verify_admit(&v, JSR_RESTART, 204);
    CHECK(!jsr_preview_offset(&v, 1, wait)); // a gap is not a fresh probe
    jsr_verify_admit(&v, JSR_INACTIVE, 0);
    CHECK(!jsr_preview_offset(&v, 1, wait));
    jsr_verify_admit(&v, JSR_RESTART, 1);
    jsr_verify_admit(&v, JSR_ADVANCE, 204);
    CHECK(!jsr_preview_offset(&v, 1, wait)); // low draw count earlier in this run
}

static void test_first_window() {
    std::vector<uint8_t> rgba(4 * N);
    jsr_verify &v = state_a;
    enum { CLEAN, STOPPED, DAMPED, INVERTED, FLAT_INPUT, OTHER_RESOLVE, FIXED_PHASE, LOW_DRAW, LEAD };
    for (int problem = CLEAN; problem <= LEAD; ++problem) {
        jsr_verify_reset(&v);
        CHECK(jsr_verify_bind(&v, 17, 2, 1, JITTER_SHM_FLAG_ACTIVE));
        v.need = 1;
        v.auto_phase = 1;
        Scene scene;
        if (problem == STOPPED) scene.gain = 0;
        if (problem == DAMPED) scene.gain = .15;
        if (problem == INVERTED) scene.vinv = 1;
        if (problem == FLAT_INPUT) v.flags |= JITTER_SHM_FLAG_FLAT;
        if (problem == OTHER_RESOLVE) v.need = 0;
        if (problem == FIXED_PHASE) v.auto_phase = 0;
        int hold;
        for (int i = 0; i < 6; ++i) {
            jsr_verify_admit(&v, i ? JSR_ADVANCE : JSR_RESTART, i == 5 && problem == LOW_DRAW ? 49 : 204);
            if (i) {
                const int p = (i - 1) % 4, q = (p + (problem == LEAD)) % 4;
                const float x = RG[q][0] / 16.f, y = RG[q][1] / 16.f;
                render(scene, i - 1, x, scene.vinv ? -y : y, rgba.data());
                jsr_verify_push(&v, i - 1, RG[p][0] / 16.f, RG[p][1] / 16.f, 204,
                                rgba.data(), JSR_PROBE_RGBA8, 1., 1, 1, 1, nullptr);
            }
            CHECK(v.verdict == JSR_VERIFY_NONE);
            CHECK(!jsr_verify_lock(&v, 1, 2, &hold));
            CHECK(jsr_verify_lock(&v, 1, 1, &hold) == (i == 5 && problem == CLEAN));
            CHECK(!jsr_verify_lock(&v, 0, 1, &hold));
        }
        if (problem == CLEAN) {
            jsr_verify_admit(&v, JSR_REPEAT, 204);
            CHECK(v.run == 6 && jsr_verify_lock(&v, 1, 1, &hold));
            v.candidate = 2;
            CHECK(!jsr_verify_lock(&v, 1, 1, &hold));
            v.candidate = 0;
            jsr_verify_admit(&v, JSR_ADVANCE, 204);
            CHECK(jsr_verify_lock(&v, 1, 1, &hold));
            jsr_verify_admit(&v, JSR_RESTART, 204);
            CHECK(!v.first_pass);
            // A gap still counts towards eight recent labels. An inactive
            // draw clears even those. Six new labels alone are not enough.
            jsr_verify_admit(&v, JSR_INACTIVE, 0);
            jsr_verify_admit(&v, JSR_RESTART, 204);
            for (int i = 0; i < 5; ++i) jsr_verify_admit(&v, JSR_ADVANCE, 204);
            CHECK(!v.first_pass && !jsr_verify_lock(&v, 1, 1, &hold));
        }
    }
}

// Flying through cloud, only the HUD stands still. It says nothing about the jitter of the scene.
static void test_glyphs_over_cloud() {
    Scene scene; scene.kind = CLOUD; scene.hud = 20; scene.grain = 0.8;
    Sim sim(&state_a, 1);
    run(sim, 4105, 600, scene, 297);
    CHECK(sim.old.done && sim.old.low >= JSR_PROBE_LOW_VOTES); // the former rule switched the layer off
    CHECK(sim.events[JSR_EVENT_SKIP] == 0 && sim.events[JSR_EVENT_DEAD] == 0 && sim.v->verdict == JSR_VERIFY_NONE);
    CHECK(sim.told == 0 && sim.locked_frames == 600 - 7);
    run(sim, 4705, 60, Scene{}, 297);                          // out of the cloud, at rest
    CHECK(sim.v->verdict == JSR_VERIFY_PASS);
}

// The wide pass rules of the layer. A picture that follows twice as far as labelled was moved
// twice; that sends the layer back to the classic rules, and only under the wide ones. A game
// without any depth buffer waits for its PASS at level 1 too, because a page looks like a scene.
static void test_wide_rules() {
    Scene twice{}; twice.gain = 2.0;
    for (int guard : {1, 2}) {
        for (int wide : {0, 1}) {
            Sim sim(&state_a, guard);
            if (wide) sim.s.flags |= JITTER_SHM_FLAG_WIDE;
            run(sim, 7, 160, twice, 297);
            CHECK(sim.events[JSR_EVENT_SKIP] == wide && sim.events[JSR_EVENT_PASS] == 0);
            if (!wide) continue;
            CHECK(sim.v->verdict == JSR_VERIFY_SKIP);
            // The layer obeys: the flag goes, and the same process is checked afresh.
            sim.s.flags &= ~JITTER_SHM_FLAG_WIDE;
            run(sim, 167, 60, Scene{}, 297);
            CHECK(sim.v->verdict == JSR_VERIFY_PASS && sim.events[JSR_EVENT_PASS] == 1);
        }
        // A picture that follows as labelled passes as ever under the wide rules.
        Sim good(&state_a, guard);
        good.s.flags |= JITTER_SHM_FLAG_WIDE;
        run(good, 7, 60, Scene{}, 297);
        CHECK(good.v->verdict == JSR_VERIFY_PASS && good.events[JSR_EVENT_SKIP] == 0);
    }
    Sim page(&state_a, 1);
    page.s.flags |= JITTER_SHM_FLAG_WIDE | JITTER_SHM_FLAG_FLAT;
    run(page, 7, 200, Scene{TEXTURED, 0.0, 0, 0.8, 0}, 297);
    CHECK(page.locked_frames == 0);
    // An orthographic scene: every vertex has w == 1, so nothing follows. The layer is asked
    // once to move such vertices too, and the picture then passes. Never after a PASS, never
    // for a menu below 50 draws, never under the classic rules.
    const Scene rest{TEXTURED, 0.0, 0, 0.8, 0};
    Sim ortho(&state_a, 1);
    ortho.s.flags |= JITTER_SHM_FLAG_ORTHO_OFFER;
    run(ortho, 7, 1100, rest, 297);
    CHECK(ortho.events[JSR_EVENT_DEAD] == 1 && ortho.events[JSR_EVENT_ORTHO] == 1);
    ortho.s.flags = (ortho.s.flags & ~JITTER_SHM_FLAG_ORTHO_OFFER) | JITTER_SHM_FLAG_WIDE | JITTER_SHM_FLAG_ORTHO;
    run(ortho, 1107, 60, Scene{}, 297);
    CHECK(ortho.v->verdict == JSR_VERIFY_PASS);
    Sim tried(&state_a, 1);
    tried.s.flags |= JITTER_SHM_FLAG_WIDE | JITTER_SHM_FLAG_ORTHO;
    run(tried, 7, 2500, rest, 297);
    Sim menu(&state_a, 1);
    menu.s.flags |= JITTER_SHM_FLAG_WIDE | JITTER_SHM_FLAG_ORTHO_OFFER;
    run(menu, 7, 2500, rest, 12);
    Sim played(&state_a, 1);
    played.s.flags |= JITTER_SHM_FLAG_WIDE | JITTER_SHM_FLAG_ORTHO_OFFER;
    run(played, 7, 60, Scene{}, 297);
    run(played, 67, 2500, rest, 297);
    Sim classic(&state_a, 1);
    run(classic, 7, 2500, rest, 297);
    CHECK(!tried.events[JSR_EVENT_ORTHO] && !menu.events[JSR_EVENT_ORTHO] && !played.events[JSR_EVENT_ORTHO] &&
          !classic.events[JSR_EVENT_ORTHO]);
    Sim scene(&state_b, 1);
    scene.s.flags |= JITTER_SHM_FLAG_WIDE | JITTER_SHM_FLAG_FLAT;
    run(scene, 7, 60, Scene{}, 297);
    CHECK(scene.v->verdict == JSR_VERIFY_PASS && scene.first_lock == 7 + 7 + 9);
}

// The first window can also disprove the labels. Repeat the most recent
// draw, renew once, then start responding to the labels again. A weak
// response may delay provisional locking only with TAA detection on.
static void test_first_hold() {
    std::vector<uint8_t> rgba(4 * N);
    jsr_verify &v = state_a;
    enum { FIXED, DAMPED, IGNORED, MOTION, EXPIRE, GAP, BLANK };
    for (int trial = FIXED; trial <= BLANK; ++trial) {
        jsr_verify_reset(&v);
        CHECK(jsr_verify_bind(&v, 17, 2, 1, JITTER_SHM_FLAG_ACTIVE));
        v.need = 1;
        v.auto_phase = 1;
        int hold;
        for (int i = 0; i <= 20; ++i) {
            jsr_verify_admit(&v, i ? JSR_ADVANCE : JSR_RESTART, 204);
            if (i && !(trial == EXPIRE && i > 5)) {
                Scene s;
                s.grain = 0;
                if (i <= 10) {
                    if (trial == MOTION) s.pan = 2.;
                    else s.gain = trial == DAMPED || trial == IGNORED ? .15 : 0.;
                }
                const int p = (i - 1) % 4;
                const float x = RG[p][0] / 16.f, y = RG[p][1] / 16.f;
                render(s, i - 1, x, y, rgba.data());
                if (trial == BLANK && i <= 10) std::fill(rgba.begin(), rgba.end(), 124);
                jsr_verify_push(&v, i - 1, x, y, 204, rgba.data(), JSR_PROBE_RGBA8, 1.,
                                1, trial != IGNORED, 1, nullptr);
            }
            if (i == 5 && (trial == FIXED || trial == DAMPED || trial == GAP)) {
                CHECK(v.first_hold);
                const int left = v.first_hold;
                for (int k = 0; k < 20; ++k) jsr_verify_admit(&v, JSR_REPEAT, 204);
                CHECK(v.first_hold == left);
                if (trial == GAP) {
                    jsr_verify_admit(&v, JSR_RESTART, 204);
                    CHECK(!v.first_hold);
                    break;
                }
            }
            if (i < 7) continue;
            const bool suspended = trial == EXPIRE ? i < 11 : (trial == FIXED || trial == DAMPED) && i < 11;
            CHECK(jsr_verify_lock(&v, 1, 1, &hold) == !suspended);
            if (suspended) CHECK(hold == JSR_HOLD_UNVERIFIED && v.verdict == JSR_VERIFY_NONE);
            CHECK(jsr_verify_lock(&v, 1, 0, &hold));
            CHECK(jsr_verify_lock(&v, 1, 2, &hold) == (i == 20 && trial != EXPIRE));
        }
    }
}

static void test_lock_rules() {
    test_glyphs_over_cloud();
    test_gaps();
    test_preview_offset();
    test_first_window();
    test_first_hold();
    test_phase();
    test_luma();
    test_oracle();
    test_probe_support(W, H);
    test_probe_support(W + 19, H + 6);
    // The interior spans 31, 32 and 33 bits. The tall crop also
    // exercises fully occupied words beyond the fixed mask capacity.
    for (int w : {33, 34, 35}) test_probe_support(w, 77);
    test_probe_support(66, 600);
    test_guard_off_matches_former_probe();
    test_state_for_the_app();
    test_direction_window();

    const Scene still{TEXTURED, 0.0, 0, 0.8, 0};
    // (a) Jittered textured scene at gain 1: PASS, and the lock engages.
    for (int guard : {1, 2}) {
        Sim sim(&state_a, guard);
        run(sim, 4105, 60, Scene{}, 297);
        CHECK(sim.v->verdict == JSR_VERIFY_PASS && sim.events[JSR_EVENT_PASS] == 1);
        CHECK(sim.events[JSR_EVENT_DEAD] == 0 && sim.events[JSR_EVENT_SKIP] == 0);
        if (guard == 1) {
            // Provisional at admission (8 frames at the floor), as today; the PASS confirms it.
            CHECK(sim.first_lock == 4105 + 7 && sim.told == 0);
        } else {
            // Admitted from the eighth frame; the second clean window ends nine frames
            // later and that resolve locks. The hook's readback adds one frame.
            CHECK(sim.first_lock == 4105 + 7 + 9);
            CHECK(sim.told == 1 && sim.holds == JSR_HOLD_UNVERIFIED);
        }
        CHECK(sim.locked_frames == 4105 + 60 - sim.first_lock);
    }
    // (a2) Pictures that are partly static textured art (a HUD, a cockpit, a 2D overlay over 3D)
    // or respond weakly (gain 0.65, as a 3D game that passed on the Thor on 12-17). The guard
    // reaches the former probe's verdict on each, and DEAD never fires on them, so level 1
    // keeps today's provisional lock where the former probe found nothing. The former probe
    // AUTO-SKIPs working jitter behind a 90 % static crop (sensor grain on the art votes); kept.
    struct Mixed { Scene scene; int verdict; };
    const Mixed mixed[] = {{Scene{TEXTURED, 0.65, 0, 0.8, 0}, JSR_VERIFY_PASS},
                           {Scene{TEXTURED, 1.0, 0, 0.8, 0, 0.5}, JSR_VERIFY_PASS},
                           {Scene{TEXTURED, 1.0, 0, 0.0, 0, 0.7}, JSR_VERIFY_PASS},
                           {Scene{TEXTURED, 0.65, 0, 0.8, 0, 0.5}, JSR_VERIFY_NONE},
                           {Scene{TEXTURED, 1.0, 0, 0.8, 0, 0.7}, JSR_VERIFY_NONE},
                           {Scene{TEXTURED, 1.0, 0, 0.8, 0, 0.9}, JSR_VERIFY_SKIP}};
    for (int guard : {1, 2}) {
        for (const Mixed &m : mixed) {
            Sim sim(&state_a, guard);
            run(sim, 7, 120, m.scene, 297);
            CHECK(sim.v->verdict == m.verdict && sim.old.done == (m.verdict != JSR_VERIFY_NONE));
            CHECK(sim.v->ok == sim.old.ok && sim.v->low == sim.old.low && sim.events[JSR_EVENT_DEAD] == 0);
            if (m.verdict == JSR_VERIFY_PASS || (guard == 1 && m.verdict == JSR_VERIFY_NONE))
                CHECK(sim.locked_frames == 120 + 7 - sim.first_lock && sim.first_lock <= 7 + 7 + 9);
            else if (guard == 2) CHECK(sim.locked_frames == 0);
            else CHECK(sim.locked_refuted == 0 && (sim.holds & JSR_HOLD_SKIP));
        }
    }
    // (b) The same scene not jittered, full labels, one credited draw: never locks, DEAD.
    for (int guard : {1, 2}) {
        Sim sim(&state_a, guard);
        run(sim, 7, 400, still, 1);
        CHECK(sim.locked_frames == 0 && sim.admitted_frames > 380);
        CHECK(sim.events[JSR_EVENT_DEAD] == 1 && sim.v->verdict == JSR_VERIFY_NONE && sim.v->lo_dead_told && !sim.v->dead_told);
        CHECK(sim.told == 2 && sim.holds == (JSR_HOLD_UNVERIFIED | JSR_HOLD_SCREEN));
        CHECK(sim.v->ok == 0 && sim.v->low == 0);
        // After saying so it looks again only one window per JSR_PROBE_BACKOFF frames.
        CHECK(sim.v->backoff > 0 && sim.v->dead_draws == 1 && sim.pushes < 20 + 2 * 5);
    }
    // (c) Not jittered, 300 credited draws: DEAD. Level 2 never locks. Level 1 locks
    // provisionally, as today, until DEAD revokes it 4 windows later.
    for (int guard : {1, 2}) {
        Sim sim(&state_a, guard);
        run(sim, 7, 400, still, 300);
        CHECK(sim.events[JSR_EVENT_DEAD] == 1 && sim.events[JSR_EVENT_PASS] == 0 && sim.events[JSR_EVENT_SKIP] == 0);
        CHECK(sim.v->verdict == JSR_VERIFY_NONE && sim.locked_refuted == 0 && !sim.old.done);
        if (guard == 2) CHECK(sim.locked_frames == 0 && sim.holds == (JSR_HOLD_UNVERIFIED | JSR_HOLD_DEAD));
        // Locked from admission until the frame that completes the fourth DEAD window,
        // which already resolves spatially (the hook's readback adds one frame).
        else CHECK(sim.locked_frames == 4 * 5 - 1 && sim.holds == JSR_HOLD_DEAD);
    }
    // The same with a blinking patch in step with the jitter cycle: its edges vote LOW,
    // which wins over DEAD, so it ends in AUTO-SKIP exactly as with the former probe.
    for (int guard : {1, 2}) {
        Sim sim(&state_a, guard);
        run(sim, 7, 200, Scene{TEXTURED, 0.0, 0, 0.8, 2400}, 300);
        CHECK(sim.v->verdict == JSR_VERIFY_SKIP && sim.events[JSR_EVENT_SKIP] == 1 && sim.events[JSR_EVENT_DEAD] == 0);
        CHECK(sim.old.done && sim.old.low == JSR_PROBE_LOW_VOTES && sim.locked_refuted == 0);
        if (guard == 2) CHECK(sim.locked_frames == 0);
    }
    // (d) A damped scene (gain 0.2): AUTO-SKIP exactly as before, at every level.
    for (int guard : {2, 1, 0}) {
        Sim sim(&state_a, guard);
        run(sim, 7, 200, Scene{TEXTURED, 0.2, 0, 0.8, 0}, 300);
        CHECK(sim.v->verdict == JSR_VERIFY_SKIP && sim.events[JSR_EVENT_SKIP] == 1);
        CHECK(sim.old.done && sim.old.low == JSR_PROBE_LOW_VOTES && sim.v->low == sim.old.low);
        CHECK(sim.events[JSR_EVENT_DEAD] == 0);
        if (guard) CHECK(sim.locked_refuted == 0 && (sim.holds & JSR_HOLD_SKIP));
        if (guard == 2) CHECK(sim.locked_frames == 0);
    }
    // (e) Flat, near-flat and moving pictures: no verdict. At level 2 and below
    // the floor nothing locks; level 1 keeps today's lock above the floor.
    for (const Scene &scene : {Scene{FLAT, 0.0, 0, 0.8, 0}, Scene{FLAT, 1.0, 0, 0.0, 0},
                               Scene{LOGO, 1.0, 0, 0.8, 0}, Scene{TEXTURED, 1.0, 0.7, 0.8, 0}}) {
        for (int guard : {1, 2}) {
            for (uint32_t draws : {1u, 300u}) {
                Sim sim(&state_a, guard);
                run(sim, 7, 300, scene, draws);
                CHECK(sim.v->verdict == JSR_VERIFY_NONE);
                CHECK(sim.events[1] + sim.events[2] + sim.events[3] + sim.events[4] == 0);
                if (guard == 1 && draws == 300) CHECK(sim.locked_frames == sim.admitted_frames && sim.told == 0);
                else CHECK(sim.locked_frames == 0 && sim.told == 1 && sim.holds == JSR_HOLD_UNVERIFIED);
            }
        }
    }
    // (f) Verified play, then a menu at one credited draw, then play again.
    for (int guard : {1, 2}) {
        Sim sim(&state_a, guard);
        run(sim, 7, 60, Scene{}, 297);
        CHECK(sim.v->verdict == JSR_VERIFY_PASS && sim.frame(67, Scene{}, 297));
        const int before = sim.told;
        // The first menu frame is already spatial; the verdict stays.
        for (uint64_t i = 68; i < 368; i++) CHECK(!sim.frame(i, still, 1));
        // The menu's own class finds it still (DEAD), but the hold says what it is: a menu.
        CHECK(sim.v->verdict == JSR_VERIFY_PASS && sim.events[JSR_EVENT_DEAD] == 1 && sim.v->lo_dead_told);
        CHECK(sim.told == before + 1 && (sim.holds & JSR_HOLD_DRAWS) && !(sim.holds & (JSR_HOLD_DEAD | JSR_HOLD_SCREEN)));
        // Back in play: 7 frames held while the history refills at the floor, no new probe.
        for (uint64_t i = 368; i < 375; i++) CHECK(!sim.frame(i, Scene{}, 297));
        CHECK(sim.frame(375, Scene{}, 297));
        // A frame gap restarts admission but keeps the verdict: 8 frames, not 18.
        for (uint64_t i = 380; i < 387; i++) CHECK(!sim.frame(i, Scene{}, 297));
        CHECK(sim.frame(387, Scene{}, 297) && sim.events[JSR_EVENT_PASS] == 1 && sim.told == before + 1);
        // A new game process, or a change in how the layer applies the jitter, starts over.
        sim.s.game_pid = 45;
        for (uint64_t i = 388; i < 395; i++) CHECK(!sim.frame(i, Scene{}, 297));
        CHECK(sim.frame(395, Scene{}, 297) == (guard == 1));
        CHECK(sim.v->verdict == JSR_VERIFY_NONE && sim.v->game == 45);
        run(sim, 396, 40, Scene{}, 297);
        CHECK(sim.v->verdict == JSR_VERIFY_PASS);
        sim.s.flags &= ~JITTER_SHM_FLAG_WGUARD;
        CHECK(!sim.frame(436, Scene{}, 297) && sim.v->verdict == JSR_VERIFY_NONE);
    }
    // A menu first, then play: DEAD does not latch, play still verifies and locks.
    for (int guard : {1, 2}) {
        Sim sim(&state_a, guard);
        run(sim, 7, 200, still, 1);
        CHECK(sim.events[JSR_EVENT_DEAD] == 1 && sim.locked_frames == 0);
        run(sim, 207, 60, Scene{}, 297);
        CHECK(sim.v->verdict == JSR_VERIFY_PASS && sim.locked_frames > 0);
        CHECK(sim.holds == (JSR_HOLD_UNVERIFIED | JSR_HOLD_SCREEN) && sim.told == 2);
    }
    // (h) A batched or GPU-driven 3D renderer under the 50-draw floor (one draw per call,
    // whatever its instance count). Jittered at 20 draws it reaches a class 1 PASS and locks
    // at levels 1 and 2 with a floor of 10; its one-draw menu is spatial; the lock returns.
    for (int guard : {1, 2}) {
        Sim sim(&state_a, guard);
        run(sim, 7, 60, Scene{}, 20);
        CHECK(sim.v->lo_verdict == JSR_VERIFY_PASS && sim.v->lo_draws == 20 && jsr_verify_floor(sim.v) == 10);
        CHECK(sim.v->verdict == JSR_VERIFY_NONE && sim.events[JSR_EVENT_PASS] == 1);
        CHECK(sim.events[JSR_EVENT_DEAD] == 0 && sim.events[JSR_EVENT_SKIP] == 0);
        // Held until the second clean window, as level 2 is above the floor.
        CHECK(sim.first_lock == 7 + 7 + 9 && sim.locked_frames == 60 + 7 - sim.first_lock);
        CHECK(sim.told == 1 && sim.holds == JSR_HOLD_UNVERIFIED);
        for (uint64_t i = 67; i < 367; i++) CHECK(!sim.frame(i, still, 1));
        CHECK(sim.told == 2 && (sim.holds & JSR_HOLD_DRAWS) && !(sim.holds & (JSR_HOLD_DEAD | JSR_HOLD_SCREEN)));
        for (uint64_t i = 367; i < 374; i++) CHECK(!sim.frame(i, Scene{}, 20));
        CHECK(sim.frame(374, Scene{}, 20));
        // Play at 12 draws is above the floor of 10; 9 is not.
        run(sim, 375, 20, Scene{}, 12);
        CHECK(sim.frame(395, Scene{}, 12) && !sim.frame(396, Scene{}, 9));
    }
    // Un-jittered at 20 draws never locks and reaches DEAD.
    for (int guard : {1, 2}) {
        Sim sim(&state_a, guard);
        run(sim, 7, 300, still, 20);
        CHECK(sim.locked_frames == 0 && sim.events[JSR_EVENT_DEAD] == 1 && sim.v->lo_dead_told);
        CHECK(sim.v->lo_verdict == JSR_VERIFY_NONE && sim.holds == (JSR_HOLD_UNVERIFIED | JSR_HOLD_SCREEN));
    }
    // Damped by the game's TAA at 20 draws: below the floor LOW counts for nothing, so no
    // skip file (a menu must not switch the layer off for the game); it never locks.
    for (int guard : {1, 2}) {
        Sim sim(&state_a, guard);
        run(sim, 7, 200, Scene{TEXTURED, 0.2, 0, 0.8, 0}, 20);
        CHECK(sim.locked_frames == 0 && sim.v->verdict == JSR_VERIFY_NONE && sim.v->lo_verdict == JSR_VERIFY_NONE);
        CHECK(sim.events[1] + sim.events[2] + sim.events[3] == 0 && sim.v->low == 0);
    }
    // Jittered at one draw: PASS, but the floor never goes below 2, so it stays spatial.
    for (int guard : {1, 2}) {
        Sim sim(&state_a, guard);
        run(sim, 7, 100, Scene{}, 1);
        CHECK(sim.v->lo_verdict == JSR_VERIFY_PASS && jsr_verify_floor(sim.v) == 2);
        CHECK(sim.locked_frames == 0 && (sim.holds & JSR_HOLD_DRAWS));
    }
    // A jittered menu (one draw) then play that its own TAA damps: the menu's PASS does not
    // end the play class's probe, which still reaches AUTO-SKIP exactly as before.
    for (int guard : {1, 2}) {
        Sim sim(&state_a, guard);
        run(sim, 7, 60, Scene{}, 1);
        CHECK(sim.v->lo_verdict == JSR_VERIFY_PASS);
        run(sim, 67, 200, Scene{TEXTURED, 0.2, 0, 0.8, 0}, 300);
        CHECK(sim.v->verdict == JSR_VERIFY_SKIP && (sim.holds & JSR_HOLD_SKIP));
    }
    // (i) GRID2X2 labels (the other pattern admission accepts): the same window arithmetic
    // gives the same verdicts as RGSS4.
    for (int guard : {0, 1, 2}) {
        Sim pass(&state_a, guard, 5);
        run(pass, 7, 60, Scene{}, 300);
        CHECK(pass.v->verdict == JSR_VERIFY_PASS && pass.old.done == 1);
        Sim damped(&state_a, guard, 5);
        run(damped, 7, 200, Scene{TEXTURED, 0.2, 0, 0.8, 0}, 300);
        CHECK(damped.v->verdict == JSR_VERIFY_SKIP && damped.events[JSR_EVENT_DEAD] == 0);
        if (!guard) continue;
        Sim dead(&state_a, guard, 5);
        run(dead, 7, 200, still, 300);
        CHECK(dead.events[JSR_EVENT_DEAD] == 1 && dead.v->verdict == JSR_VERIFY_NONE);
        Sim low(&state_a, guard, 5);
        run(low, 7, 60, Scene{}, 20);
        CHECK(low.v->lo_verdict == JSR_VERIFY_PASS && low.locked_frames > 0);
    }
    {
        // The window on GRID2X2 offsets directly: gain recovered, rest pixels follow.
        std::vector<uint8_t> px(4 * N);
        std::vector<float> lum(5 * N);
        float jx[5], jy[5];
        for (double gain : {1.0, 0.65, 0.2, 0.0}) {
            for (int k = 0; k < 5; k++) {
                jx[k] = GRID[k & 3][0] / 16.0f; jy[k] = GRID[k & 3][1] / 16.0f;
                render(Scene{TEXTURED, gain, 0, 0.8, 0}, 200 + (uint64_t)k, jx[k], jy[k], px.data());
                jsr_probe_luma(px.data(), N, JSR_PROBE_RGBA8, &lum[k * N]);
            }
            const float *y[5] = {&lum[0], &lum[N], &lum[2 * N], &lum[3 * N], &lum[4 * N]};
            jsr_probe_result r;
            const int vote = jsr_probe_window(y, jx, jy, 1.0, W, H, &r);
            if (gain > 0.5) CHECK(vote == JSR_VOTE_PASS && std::fabs(r.gain - gain) < 0.12 && !r.dead);
            else if (gain > 0) CHECK(vote == JSR_VOTE_LOW && !r.dead);
            else CHECK(vote == JSR_VOTE_NONE && r.dead);
        }
    }
    // (j) Detection off (auto_skip_taa=0: the user's switch, or any pattern but RGSS4 in
    // DroidDeck): LOW counts for nothing, so no skip file and no hold; DEAD and the floor
    // still gate. Level 1 then locks a damped picture as it does today.
    for (int pattern : {1, 5}) {
        for (int guard : {1, 2}) {
            Sim damped(&state_a, guard, pattern, 0);
            run(damped, 7, 200, Scene{TEXTURED, 0.2, 0, 0.8, 0}, 300);
            CHECK(damped.v->verdict == JSR_VERIFY_NONE && damped.v->low == 0);
            CHECK(damped.events[1] + damped.events[2] + damped.events[3] == 0);
            CHECK(damped.locked_frames == (guard == 1 ? damped.admitted_frames : 0));
            Sim dead(&state_a, guard, pattern, 0);
            run(dead, 7, 200, still, 300);
            CHECK(dead.events[JSR_EVENT_DEAD] == 1 && (dead.holds & JSR_HOLD_DEAD));
            Sim pass(&state_a, guard, pattern, 0);
            run(pass, 7, 60, Scene{}, 300);
            CHECK(pass.v->verdict == JSR_VERIFY_PASS && pass.locked_frames > 0);
        }
    }
    // (k) After DEAD the probe backs off: one 5-frame window per JSR_PROBE_BACKOFF + 5
    // eligible frames. A later PASS is still reached, at once when the draws jump.
    for (int guard : {1, 2}) {
        Sim sim(&state_a, guard);
        run(sim, 7, 2000, still, 1);
        const int cycles = (2000 - 7 - 4 * 5) / (int)(JSR_PROBE_BACKOFF + 5);
        CHECK(sim.events[JSR_EVENT_DEAD] == 1);
        CHECK(sim.pushes >= 4 * 5 + 5 * cycles && sim.pushes <= 4 * 5 + 5 * (cycles + 1));
        // The 2D game's picture starts to follow the labels at the same draw level: found
        // within one pause and two windows.
        const int before = sim.pushes;
        int k = 0;
        for (; k < (int)JSR_PROBE_BACKOFF + 20 && sim.v->lo_verdict == JSR_VERIFY_NONE; k++)
            sim.frame(2007 + (uint64_t)k, Scene{}, 1);
        CHECK(sim.v->lo_verdict == JSR_VERIFY_PASS && sim.pushes - before == 10);
        // A batched 3D scene after a dead menu: draws jump past twice the menu's, no pause.
        Sim jump(&state_a, guard);
        run(jump, 7, 300, still, 1);
        CHECK(jump.v->backoff > 0);
        int n = 0;
        for (; n < 40 && jump.v->lo_verdict == JSR_VERIFY_NONE; n++) jump.frame(307 + (uint64_t)n, Scene{}, 20);
        CHECK(jump.v->lo_verdict == JSR_VERIFY_PASS && n <= 11);
        // Above the floor too: a dead 300-draw picture backs off and play still verifies.
        Sim high(&state_a, guard);
        run(high, 7, 600, still, 300);
        CHECK(high.events[JSR_EVENT_DEAD] == 1 && high.pushes < 4 * 5 + 3 * 5);
        run(high, 607, 300, Scene{}, 300);
        CHECK(high.v->verdict == JSR_VERIFY_PASS);
    }
    // (l) A game whose credited draws straddle the floor (45 and 55 on alternate frames):
    // its windows are class 1 by their fewest draws, PASS, and lock at a floor of 22.
    for (int guard : {1, 2}) {
        Sim sim(&state_a, guard);
        for (uint64_t i = 7; i < 87; i++) sim.frame(i, Scene{}, i % 2 ? 55u : 45u);
        CHECK(sim.v->lo_verdict == JSR_VERIFY_PASS && sim.v->lo_draws == 45 && jsr_verify_floor(sim.v) == 22);
        CHECK(sim.first_lock == 7 + 7 + 9 && sim.locked_frames == 87 - sim.first_lock);
    }
    // (m) The floor follows a class 0 PASS too: verified at 60 draws, play at 40 with a slow
    // pan (no rest, so no new window passes) stays locked; verified at 297, 40 does not.
    for (int guard : {1, 2}) {
        Sim sim(&state_a, guard);
        run(sim, 7, 60, Scene{}, 60);
        CHECK(sim.v->verdict == JSR_VERIFY_PASS && sim.v->pass_draws == 60 && jsr_verify_floor(sim.v) == 30);
        for (uint64_t i = 67; i < 167; i++) CHECK(sim.frame(i, Scene{TEXTURED, 1.0, 0.3, 0.8, 0}, 40));
        Sim big(&state_a, guard);
        run(big, 7, 60, Scene{}, 297);
        CHECK(big.v->verdict == JSR_VERIFY_PASS && jsr_verify_floor(big.v) == JSR_PROBE_MIN_DRAWS);
        for (uint64_t i = 67; i < 167; i++) CHECK(!big.frame(i, Scene{TEXTURED, 1.0, 0.3, 0.8, 0}, 40)); // spatial from the first such frame
        CHECK(big.holds & JSR_HOLD_DRAWS);
    }
    // (g) Guard off: lock == admission (checked on every frame in Sim::frame) on all the above.
    for (const Scene &scene : {Scene{}, still, Scene{TEXTURED, 0.2, 0, 0.8, 0}, Scene{FLAT, 0.0, 0, 0.8, 0}}) {
        for (uint32_t draws : {1u, 300u}) {
            Sim sim(&state_b, 0);
            run(sim, 7, 120, scene, draws);
            CHECK(sim.locked_frames == sim.admitted_frames && sim.admitted_frames == 113);
            CHECK(sim.told == 0);
        }
    }
}

// The parts share nothing but the counters, so they run side by side.
int main() {
    std::vector<std::thread> parts;
    parts.emplace_back(test_lock_rules);
    parts.emplace_back(test_wide_rules);
    for (int pattern : {1, 5}) parts.emplace_back(test_direction_inverted, pattern);
    parts.emplace_back(test_direction_off);
    for (int lead = 0; lead < 4; lead++) for (int exch : {0, 1}) parts.emplace_back(test_direction_arranged, lead, exch);
    for (int guard : {0, 1, 2}) parts.emplace_back(test_direction_right, guard);
    parts.emplace_back(test_direction_rules);
    for (std::thread &part : parts) part.join();
    std::printf("direction try, must not flip: %d streams, %d flipped\n", streams.load(), flips.load());
    CHECK(streams == 31 * 12 && flips == 0);
    std::printf("jitter_verify checks=%d\n", checks.load());
    return 0;
}
