// Focused regression checks for adaptive::Foreground:
// 1) Shaded non-exact viewmodel during a perspective yaw turn (projected=1):
//    no left/right double-projection ghosts, solid weapon interior, sharp edges.
// 2) Slightly swaying viewmodel (v_fg = (-2, 0)) during a medium turn (projected=0):
//    clean disocclusion and sway tracking without 32x32 chunk seams.
// 3) Pure textured or repeating-stripe camera turn with no foreground object:
//    fg stays inactive (zero false positives).
// 4) Windowed band rendering matches full-frame bit-for-bit.
#ifdef NDEBUG
#error Run this check with assertions enabled
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <memory>
#include <utility>
#include <random>
#include <cassert>
#include <vector>
#include "remaining.h"

using namespace zr;
using namespace zr::adaptive;

static uint8_t bg_color(float x, float y, int c) {
    float v = 115.f
        + 42.f * std::sin(0.061f * x + 0.017f * y + 0.9f * c)
        + 31.f * std::cos(0.029f * x - 0.053f * y + 1.7f * c)
        + 18.f * std::sin(0.113f * x + 0.089f * y + 0.4f * c);
    return uint8_t(high(0, low(255, int(v + 0.5f))));
}

static uint8_t weapon_color(int x, int y, int wx0, int wx1, int frame, int c) {
    // Realistic 3D cylindrical shaded weapon with metallic highlight, edge rim,
    // and subtle per-frame lighting shift (NOT bit-exact between A and B).
    if (c == 3) return 255;
    float u = float(x - wx0) / float(high(1, wx1 - wx0));
    float cyl = std::sin(3.14159265f * u);
    float ridge = 1.f - std::fabs(2.f * u - 1.f);
    int base = c == 0 ? 78 : c == 1 ? 62 : 48;
    int wood = int(95.f * cyl + 35.f * ridge * ridge + 14.f * std::sin(0.043f * y + 0.7f * c));
    int shift = frame * 2;
    return uint8_t(high(0, low(255, base + wood + shift)));
}

static void render_scene(uint8_t* dst, float t, float yaw_p0, float yaw_p4,
                         bool has_weapon, int wx0, int wx1, int wy0, int wy1,
                         float fg_dx, float fg_dy, int frame_idx) {
    for (int y = 0; y < H; y++) {
        float cy = Project::coord(y - H / 2);
        for (int x = 0; x < W; x++) {
            float cx = Project::coord(x - W / 2);
            // Simple smooth perspective yaw displacement from t=0 to t=1
            float q = yaw_p4 * cx;
            float vx = yaw_p0 + cx * q;
            float vy = cy * q;
            float sx = x - t * vx;
            float sy = y - t * vy;
            int at = y * pitch + x * 4;
            for (int c = 0; c < 3; c++) dst[at + c] = bg_color(sx, sy, c);
            dst[at + 3] = 255;
            if (has_weapon) {
                float fx = x - t * fg_dx;
                float fy = y - t * fg_dy;
                if (fx >= wx0 && fx < wx1 && fy >= wy0 && fy < wy1) {
                    for (int c = 0; c < 4; c++)
                        dst[at + c] = weapon_color(int(fx), int(fy), wx0, wx1, frame_idx, c);
                }
            }
        }
    }
}

static double region_mae(const uint8_t* a, const uint8_t* b, int x0, int y0, int x1, int y1) {
    double sum = 0;
    long n = 0;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            int at = y * pitch + x * 4;
            for (int c = 0; c < 3; c++) sum += diff(a[at + c], b[at + c]);
            n += 3;
        }
    }
    return sum / (n ? n : 1);
}

// Simulate each job on empty destinations, including writes that would
// merely set an already-set cell. No two jobs may write the same byte.
// The union must match a single pass starting at every eligible cell.
static void check_bridges() {
    using F = Foreground;
    Job j{};
    auto lv = std::make_unique<Eighth[]>(2);
    auto f = std::make_unique<F>(), ref = std::make_unique<F>();
    F::BandCtx ctx{f.get(), &j, lv.get(), {}};
    std::mt19937 rng(604321);
    for (int trial = -2; trial < 160; trial++) {
        const int rate = 2 + trial % 8 * 5;
        for (int y = 0; y < eh; y++) for (int x = 0; x < ew; x++) {
            lv[0].y[y][x+128] = trial % 4 == 0 ? rng() % 256 : 90 + rng() % 11;
            f->mask[y][x] = x && y && x < ew-1 && y < eh-1 && int(rng() % 100) < rate;
            f->u.s.b[y][x] = trial % 3 == 0 ? rng() % 13 : 0;
        }
        if (trial < 0) {
            // Crossing slopes over old and current job boundaries.
            int y = eh / (trial == -1 ? 12 : F::bridge_tasks);
            for (int r : {y-2, y-1, y+1, y+2}) for (int i = 0; i < 3; i++)
                f->mask[r][20-i] = f->mask[r][26+i] = 1;
            f->mask[y][48] = f->mask[y+16][42] = f->mask[y-3][56] = 1;
        }
        memcpy(ref->mask, f->mask, sizeof(f->mask));
        for (int y = 1; y < eh-1; y++) for (int x = 1; x < ew-1; x++) if (f->mask[y][x]) {
            if (x < ew-2 && !f->mask[y][x+1]) F::bridge<false>(*f, ref->mask, lv[0], y, x);
            if (y < eh-2 && !f->mask[y+1][x]) F::bridge<true>(*f, ref->mask, lv[0], y, x);
        }
        memset(ref->u.s.a, 0, sizeof(ref->u.s.a));
        memset(ref->comp, 0, sizeof(ref->comp));
        for (int i = 0; i < F::bridge_tasks; i++) {
            memset(f->u.s.a, 0, sizeof(f->u.s.a));
            memset(f->comp, 0, sizeof(f->comp));
            F::bridge_band(&ctx, i, 0);
            auto add = [](auto& seen, const auto& writes) {
                for (int y = 0; y < eh; y++) for (int x = 0; x < ew; x++) {
                    assert(!(seen[y][x] & writes[y][x]));
                    seen[y][x] |= writes[y][x];
                }
            };
            add(ref->u.s.a, f->u.s.a);
            add(ref->comp, f->comp);
        }
        memcpy(f->comp, f->mask, sizeof(f->mask));
        memcpy(f->u.s.a, f->mask, sizeof(f->mask));
        for (int i = F::bridge_tasks; i--;) F::bridge_band(&ctx, i, 0);
        F::join_bridges(*f);
        assert(!memcmp(f->u.s.a, ref->mask, sizeof(f->mask)));
    }
    printf("%dx%d disjoint bridge writes and serial mask equivalence passed\n", W, H);
}

// Coverage is a statement about one source and one 4x4 landing.
// Even in the eroded interior, a contradictory pair can veto repaint.
static void check_donors() {
    auto f = std::make_unique<Foreground>();
    f->active = true;
    f->tile_fg[0][0] = 1;
    f->mask[0][0] = f->mask[0][1] = f->mask[0][2] = 3;
    f->mask[0][3] = 1;
    f->u.s.a[0][0] = 1 | (8 << 4);
    using Cover = fixed::Overlay;
    assert(f->region(1, 1, false) == Cover::Held);
    assert(f->region(1, 1, true) == Cover::Nearby);
    assert(f->region(5, 5, true) == Cover::Held);
    assert(f->region(5, 5, false) == Cover::Nearby);
    assert(f->region(3, 6, true) == Cover::Nearby);
    assert(f->region(25, 1, false) == Cover::Nearby);
    assert(f->region(-1, 1, false) == Cover::Empty);
    assert(f->region(W, H, true) == Cover::Empty);

    std::vector<uint8_t> a(bytes, 0), b(bytes, 0), out(bytes, 0);
    auto state = std::make_unique<State>();
    Job j{state.get(), a.data(), b.data(), out.data(), 0, 70, 2, false};
    Foreground::Sway fit{f.get(), j};
    // One quarter-grid cell moves to the right by a full sample.
    // Only its starting site in A and its destination in B are covered.
    state->g[0].y[4][edge+3] = 50;
    state->g[0].y[4][edge+4] = state->g[1].y[4][edge+5] = 17;
    state->g[0].y[4][edge+5] = 70;
    state->g[1].y[4][edge+4] = 120;
    state->g[1].y[4][edge+6] = 15;
    memset(state->g[1].y[5], 80, stride);
    fit.vx[1] = 64;
    fit.visibility(2, 2, 1);
    assert(f->u.s.a[2][2] == (1 | 32));

    // On a wide turn the forward camera ray can leave the frame.
    // Require the reverse ray to lose to the object, and require an
    // actual comparison even when every foreground landing matches.
    fit.pt_n[2] = fit.area[2] = fit.core[2] = 16;
    for (int k = 0; k < 16; k++) {
        int u = 8 + k % 4, v = 8 + k / 4;
        fit.pt_u[2][k] = u;
        fit.pt_v[2][k] = v;
        a[(4 * v + 2) * pitch + 4 * (4 * u + 22)] = 128;
    }
    f->fwd_x[1][1] = -256;
    for (int back : {0, -256, 40}) {
        f->bwd_x[1][1] = back;
        fit.confirmed[2] = false;
        fit.verify(2, 8);
        assert(fit.confirmed[2] == (back == 40));
    }
    fit.visibility(2, 2, 2);
    assert(f->u.s.a[2][2] == 255);

    for (int x = 0; x < 32; x++) {
        const int y = 2, i = y * pitch + x * 4;
        a[i] = 20;
        b[i] = x < 8 ? 50 : x < 16 ? 68 : 120;
        out[i] = x < 8 ? 25 : x < 16 ? 104 : 240;
    }
    f->paint<Project::Offset>(j, nullptr, 1, 0);
    for (int x = 0; x < 32; x++) {
        int expected = x < 8 ? 35 : x < 16 ? 74 : 240;
        assert(out[2 * pitch + x * 4] == expected);
    }
}

// A dense clipped component can recover one axis under a small lighting
// change. A repeated texture or too few samples must retain the opt-out.
static void check_extension() {
    auto f = std::make_unique<Foreground>();
    std::vector<uint8_t> a(bytes, 0), b(bytes, 0);
    auto state = std::make_unique<State>();
    Job j{state.get(), a.data(), b.data(), nullptr, 0, 70, 2, false};
    for (auto& row : f->fwd_x) for (int& x : row) x = 40;
    for (auto& row : f->bwd_x) for (int& x : row) x = -40;
    for (bool vertical : {false, true}) for (int sign : {-1, 1}) for (bool repeats : {false, true}) {
        const int dx = vertical ? 0 : 6 * sign, dy = vertical ? 6 * sign : 0;
        auto color = [&](int x, int y, int c) {
            if (repeats) return 20 + ((vertical ? y : x) % 3) * 80;
            uint32_t z = unsigned(x) * 0x6a09e667u + unsigned(y) * 0x98f142a1u + c * 0x87654321u;
            return 16 + int(((z ^ (z >> 16)) * 0x85ebca6bu >> 24) % 200);
        };
        for (int y = 0; y < 320; y++) for (int x = 0; x < 320; x++) {
            int i = y * pitch + x * 4;
            for (int c = 0; c < 3; c++) {
                a[i + c] = uint8_t(color(x, y, c));
                b[i + c] = uint8_t(color(x - dx, y - dy, c) + 5);
            }
        }
        Foreground::Sway fit{f.get(), j};
        fit.area[1] = 256; fit.core[1] = 180;
        for (int i = 0; i < 64; i++) {
            fit.pt_u[1][i] = 16 + 6 * (i % 8);
            fit.pt_v[1][i] = 16 + 6 * (i / 8);
        }
        int16_t& axis = vertical ? fit.vy[1] : fit.vx[1];
        axis = int16_t(sign * 64);
        fit.pt_n[1] = 47;
        fit.follow_edge(1);
        assert(!fit.confirmed[1] && axis == sign * 64);
        fit.pt_n[1] = 64;
        fit.follow_edge(1);
        assert(fit.confirmed[1] == !repeats);
        assert(axis == sign * (repeats ? 64 : 96));
        // A simultaneous false clip on the orthogonal axis should
        // neither defeat an exact translation nor resolve an alias.
        fit.confirmed[1] = false;
        auto& other = vertical ? fit.vx[1] : fit.vy[1];
        other = -64; axis = int16_t(sign * 64);
        fit.follow_edge(1);
        assert(fit.confirmed[1] == !repeats);
        assert(axis == sign * (repeats ? 64 : 96) && other == (repeats ? -64 : 0));
    }
}

// If the independent fit is implausible, every phase must match the
// ordinary projected image. Retain a genuine endpoint of the search.
static void check_range(State& state, Eighth* levels, Plans& plans) {
    const int x0 = W * 65 / 100, x1 = W * 70 / 100, y0 = H / 10, y1 = H * 95 / 100;
    const float p0 = -28.f * W / 1920.f, p4 = -36.f * W / 1920.f;
    std::vector<uint8_t> a(bytes), b(bytes), truth(bytes), out(3 * bytes), plain(3 * bytes);
    render_scene(a.data(), 0.f, p0, p4, true, x0, x1, y0, y1, 0, 0, -1);
    for (int dx : {0, -2, 4, -8, 6, 8, 14}) {
        render_scene(b.data(), 1.f, p0, p4, true, x0, x1, y0, y1, float(dx), 0, 1);
        for (int count = 1; count <= 3; count++) {
            memset(&state, 0, sizeof(state));
            Job job{&state, a.data(), b.data(), out.data(), 0, 70, 2, false};
            Work w{job, levels, count, false, &plans};
            w.run();
            assert(w.projected && !job.cut);
            const bool corrected = w.fg && w.fg->paint_only;
            const bool active = w.fg != nullptr;
            if (diff(dx, 0) <= 4) assert(active && !corrected && w.projection_mask() == w.fg);
            else assert(!w.projection_mask() && corrected == active);
            if (dx == 6) assert(corrected);
            if (dx == 14) assert(!active);
            w.fg = nullptr;
            job.dest = plain.data();
            for (int k = 0; k < draw_tasks; k++) w.render(k);
            if (!active) {
                assert(!memcmp(out.data(), plain.data(), count * bytes));
                continue;
            }
            for (int k = 0; k < count; k++) {
                float t = float(k + 1) / (count + 1);
                render_scene(truth.data(), t, p0, p4, true, x0, x1, y0, y1, float(dx), 0,
                             int(std::round(2 * t - 1)));
                int shift = int(std::round(t * dx));
                auto error = [&](const auto& frame) {
                    return region_mae(frame.data() + k * bytes, truth.data(),
                                      x0 + shift + 4, y0 + 8, x1 + shift - 4, y1 - 8);
                };
                if (!corrected) {
                    assert(error(out) < 3 && error(out) * 2 < error(plain));
                    continue;
                }
                assert(error(out) < error(plain));
                auto losses = [&](const auto& frame) {
                    long long absolute = 0, severe = 0;
                    for (int i = 0; i < bytes; i += 4) {
                        int peak = 0;
                        for (int c = 0; c < 3; c++) {
                            int d = diff(frame[k * bytes + i + c], truth[i + c]);
                            absolute += d; peak = high(peak, d);
                        }
                        severe += peak >= 64;
                    }
                    return std::make_pair(absolute, severe);
                };
                auto off = losses(plain), on = losses(out);
                assert(on.first < off.first && on.second <= off.second);
                if (on.second == off.second) {
                    // A tie may only preserve the identical old outliers.
                    for (int i = 0; i < bytes; i += 4) {
                        auto bad = [&](const auto& frame) {
                            for (int c = 0; c < 3; c++)
                                if (diff(frame[k * bytes + i + c], truth[i + c]) >= 64) return true;
                            return false;
                        };
                        assert(bad(out) == bad(plain));
                    }
                }
            }
        }
    }
    printf("%dx%d donor and bounded sway checks passed at all phases\n", W, H);
}


// A camera can explain a weak fragment better in both directions.
// Keep the proposal for voting and remove only its final paint.
static void check_screen() {
    using F=Foreground;
    auto f=std::make_unique<F>();
    auto state=std::make_unique<State>();
    Job j{state.get(),nullptr,nullptr,nullptr,0,70,2,false};
    F::Sway fit{f.get(),j};
    for (int y : {8,9}) for (int x=0; x<qw; x++) {
        state->g[0].y[y][edge+x]=uint8_t(x*16);
        state->g[1].y[y][edge+x]=uint8_t((x-1)*16);
    }
    int x=4,y=4;
    f->fwd_x[1][1]=8; f->bwd_x[1][1]=-8;
    f->mask[y][x]=3; f->comp[y][x]=1;
    assert(fit.visibility(x,y,1)==128);
    assert(fit.camera_wins(x,y,128) && !fit.camera_wins(x,y,63));
    assert(!fit.camera_wins(0,y,128));
    F::Sway::tiles(&fit,1,0);
    assert(f->tile_fg[1][1]==F::screened && f->mask[y][x]==3);
    assert(!f->u.s.b[y][x] && !f->u.s.a[y][x]);
    f->bwd_x[1][1]=0;
    F::Sway::tiles(&fit,1,0);
    assert(f->u.s.b[y][x]==3);
    fit.confirmed[1]=true;
    F::Sway::tiles(&fit,1,0);
    assert(f->tile_fg[1][1]==1 && f->u.s.a[y][x]==255);
}

static void check_edge_vote() {
    auto state=std::make_unique<State>();
    auto plans=std::make_unique<Plans>();
    std::vector<uint8_t> a(bytes),b(bytes),out(3*bytes);
    for (int y=0;y<H;y++) for (int x=0;x<W;x++) for (int c=0;c<4;c++) {
        int i=y*pitch+4*x+c;
        a[i]=uint8_t((x/32)%2*192);
        b[i]=uint8_t(((x+W-96)/32)%2*192);
    }
    Job j{state.get(),a.data(),b.data(),out.data(),0,70,2,false};
    Work w{j,nullptr,3,false,plans.get()};
    w.camera.valid=w.camera.guide=true;
    auto& f=plans->foreground;
    w.rejected=&f;
    Project p{w.camera};
    int y=64;
    Plan q{};
    auto vote=[&](int x,int local,int camera) {
        w.camera.model.p[0]=float(camera);
        q.main={local,0,0};
        return p.confirm_edge(j,q,f,x,y);
    };
    assert(!vote(0,0,96));
    memset(f.mask,2,sizeof(f.mask));
    // At the left edge one valid direction is enough. Neither
    // nonexistent landings nor a good local fit can prove a reveal.
    assert(vote(0,0,96));
    assert(!vote(0,96,96) && !vote(0,0,16) && !vote(0,0,2*W));
    assert(vote(256,-64,96) && !vote(256,64,96));
    assert(!f.active && !w.fg && f.region(1,y,false)==fixed::Overlay::Empty);
    Remaining rest;
    rest.take(w,a.data(),b.data());
    auto tail=rest.restore(*plans);
    assert(tail.rejected==&f && !tail.fg && !tail.projection_mask());
    q.main={0,0,0};
    assert(Project{tail.camera}.confirm_edge(tail.job,q,f,0,y));
    auto levels=std::make_unique<Eighth[]>(2);
    tail.levels=levels.get();
    tail.prepared();
    assert(!tail.rejected);
}

int main() {
    check_screen();
    check_edge_vote();
    check_extension();
    check_donors();
    check_bridges();
    std::vector<uint8_t> a(bytes), b(bytes), gt(bytes), out(bytes), out_old(bytes);
    auto st = std::make_unique<State>();
    auto lv = std::make_unique<Eighth[]>(2);
    auto pl = std::make_unique<Plans>();

    check_range(*st, lv.get(), *pl);

    // Test 1: Fast perspective yaw with stationary shaded 3D weapon (x in [0.65W, 0.70W], y in [0.1H, 0.95H])
    const int wx0 = (W * 65) / 100, wx1 = (W * 70) / 100;
    const int wy0 = H / 10, wy1 = (H * 95) / 100;
    const float p0 = -28.f * W / 1920.f, p4 = -36.f * W / 1920.f;
    render_scene(a.data(), 0.f, p0, p4, true, wx0, wx1, wy0, wy1, 0.f, 0.f, -1);
    render_scene(b.data(), 1.f, p0, p4, true, wx0, wx1, wy0, wy1, 0.f, 0.f, 1);
    render_scene(gt.data(), 0.5f, p0, p4, true, wx0, wx1, wy0, wy1, 0.f, 0.f, 0);

    // Baseline mode 69 (without Foreground) vs mode 70 (with Foreground)
    memset(st.get(), 0, sizeof(State));
    Job j69{st.get(), a.data(), b.data(), out_old.data(), 0, 69, 2, false};
    Work w69{j69, lv.get(), 1}; w69.plans = pl.get(); w69.run();

    memset(st.get(), 0, sizeof(State));
    Job j70{st.get(), a.data(), b.data(), out.data(), 0, 70, 2, false};
    Work w70{j70, lv.get(), 1}; w70.plans = pl.get(); w70.run();

    double weap_old = region_mae(out_old.data(), gt.data(), wx0 + 4, wy0 + 8, wx1 - 4, wy1 - 8);
    double weap_new = region_mae(out.data(), gt.data(), wx0 + 4, wy0 + 8, wx1 - 4, wy1 - 8);
    double left_old = region_mae(out_old.data(), gt.data(), wx0 - 24, wy0 + 16, wx0 - 4, wy1 - 16);
    double left_new = region_mae(out.data(), gt.data(), wx0 - 24, wy0 + 16, wx0 - 4, wy1 - 16);
    double right_old = region_mae(out_old.data(), gt.data(), wx1 + 4, wy0 + 16, wx1 + 24, wy1 - 16);
    double right_new = region_mae(out.data(), gt.data(), wx1 + 4, wy0 + 16, wx1 + 24, wy1 - 16);
    printf("%dx%d fast yaw (proj=%d fg=%d): weapon %.2f->%.2f | left %.2f->%.2f | right %.2f->%.2f\n",
           W, H, int(w70.projected), int(w70.fg != nullptr),
           weap_old, weap_new, left_old, left_new, right_old, right_new);
    if (!w70.fg || weap_new > 3.5 || left_new > 3.5 || right_new > 3.5 ||
        weap_new * 3.0 >= weap_old || left_new * 3.0 >= left_old || right_new * 3.0 >= right_old) {
        fprintf(stderr, "FAIL: fast yaw weapon/disocclusion check\n");
        return 1;
    }

    // Test 2: Swaying weapon (dx=-2, dy=0) during perspective yaw
    render_scene(a.data(), 0.f, p0, p4, true, wx0, wx1, wy0, wy1, -2.f, 0.f, -1);
    render_scene(b.data(), 1.f, p0, p4, true, wx0, wx1, wy0, wy1, -2.f, 0.f, 1);
    render_scene(gt.data(), 0.5f, p0, p4, true, wx0, wx1, wy0, wy1, -2.f, 0.f, 0);
    memset(st.get(), 0, sizeof(State));
    Work w_sway{j70, lv.get(), 1}; w_sway.plans = pl.get(); w_sway.run();
    double sway_w = region_mae(out.data(), gt.data(), wx0 + 4, wy0 + 8, wx1 - 4, wy1 - 8);
    double sway_l = region_mae(out.data(), gt.data(), wx0 - 24, wy0 + 16, wx0 - 6, wy1 - 16);
    double sway_r = region_mae(out.data(), gt.data(), wx1 + 6, wy0 + 16, wx1 + 24, wy1 - 16);
    printf("%dx%d swaying weapon (fg=%d): weapon=%.2f left=%.2f right=%.2f\n",
           W, H, int(w_sway.fg != nullptr), sway_w, sway_l, sway_r);
    if (!w_sway.fg || sway_w > 4.0 || sway_l > 4.0 || sway_r > 4.0) {
        fprintf(stderr, "FAIL: swaying weapon check\n");
        return 2;
    }

    // Test 3: Pure textured background turn with NO foreground -> fg must stay inactive!
    render_scene(a.data(), 0.f, p0, p4, false, 0, 0, 0, 0, 0.f, 0.f, 0);
    render_scene(b.data(), 1.f, p0, p4, false, 0, 0, 0, 0, 0.f, 0.f, 1);
    memset(st.get(), 0, sizeof(State));
    Work w_bg{j70, lv.get(), 1}; w_bg.plans = pl.get(); w_bg.run();
    if (w_bg.fg != nullptr) {
        fprintf(stderr, "FAIL: false positive foreground on pure background\n");
        return 3;
    }

    printf("%dx%d foreground viewmodel & disocclusion checks passed\n", W, H);
    return 0;
}
