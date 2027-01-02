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

// The HVX row tail can contain inactive lanes. Even the final load
// must fit in that row. Every valid byte must still reach its own lane.
static void check_spans() {
    for(int length : {ew,4*(nx+1)}) for(int pos : {-1,0,1,4,127,128,129,132}){
        Foreground::Span span{length,pos};
        assert(span.start>=0 && span.start+128<=length);
        for(int i=0;i<128;i++) if(pos+i>=0 && pos+i<length)
            assert(span.start+((i+span.rotate)&127)==pos+i);
    }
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
        fit.area[Foreground::max_comps] = 1024;
        assert(fit.largest(0) == 0 && fit.largest(Foreground::max_comps) == 1);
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
        assert(fit.confirmed[1] == !repeats && fit.precise[1] == !repeats);
        assert(axis == sign * (repeats ? 64 : 96));
        // A simultaneous false clip on the orthogonal axis should
        // neither defeat an exact translation nor resolve an alias.
        fit.confirmed[1] = fit.precise[1] = false;
        auto& other = vertical ? fit.vx[1] : fit.vy[1];
        other = -64; axis = int16_t(sign * 64);
        fit.follow_edge(1);
        assert(fit.confirmed[1] == !repeats && fit.precise[1] == !repeats);
        assert(axis == sign * (repeats ? 64 : 96) && other == (repeats ? -64 : 0));

        // A thin proposal can use exact common-color agreement instead
        // of an eroded core. Noisy or periodic alternatives cannot.
        fit.core[1] = 0;
        fit.confirmed[1] = fit.precise[1] = false;
        fit.speed[1] = 4 * 64;
        fit.search_rigid(1);
        fit.follow_rigid(1);
        assert(!fit.confirmed[1]);
        fit.speed[1] = 24 * 64;
        fit.search_rigid(1);
        fit.follow_rigid(1);
        assert(fit.confirmed[1] == !repeats && fit.precise[1] == !repeats);
        if (!repeats) {
            assert(axis == sign * 96 && other == 0 && fit.brightness[1] == 5);
            // The sparse vote alone cannot authorize a repaint.
            for (int i = 0; i < 64; i++) if (i % 8) {
                int x = 4 * fit.pt_u[1][i] + 2, y = 4 * fit.pt_v[1][i] + 2;
                b[(y + dy) * pitch + (x + dx) * 4] ^= 128;
            }
            fit.confirmed[1] = fit.precise[1] = false;
            fit.search_rigid(1);
            fit.follow_rigid(1);
            assert(!fit.confirmed[1] && !fit.precise[1]);
        }
    }
}

// A recovered cell has weaker rights than the core. The endpoints
// agree at the motion-compensated taps. Require an actual change
// at the output location before replacing any screen detail.
static void check_recovered() {
    auto f=std::make_unique<Foreground>();
    std::vector<uint8_t> a(bytes,30),b(bytes,180),out(bytes);
    auto state=std::make_unique<State>();
    Job j{state.get(),a.data(),b.data(),out.data(),0,70,2,false};
    constexpr int x=72,y=72,at=y*pitch+4*x;
    f->active=f->paint_only=true;
    f->tile_fg[y/32][x/32]=Foreground::screened;
    f->u.s.b[y/8][x/8]=Foreground::recovered;
    f->vx16[y/32][x/32]=8*16;
    for(int channel=0;channel<4;channel++){
        a[at-16+channel]=b[at+16+channel]=127;
        a[at+channel]=b[at+channel]=30;
    }
    for(int change : {0,24,25}){
        b[at]=uint8_t(30+change);
        out[at]=67;
        f->paint<Project::Offset>(j,nullptr,1,(y/32)*(nx/group)+x/(32*group));
        assert(out[at]==(change>24?127:67));
    }
    // Keep a quiet HUD pixel when motion cannot explain it more
    // accurately than a stationary fit. Recovered cells remain stricter.
    f->u.s.b[y/8][x/8]=Foreground::guard|3;
    for(int motion : {0,8,24})for(int change : {0,8,9,24,25}){
        b[at+16]=uint8_t(127+motion);
        b[at]=uint8_t(30+change);
        out[at]=67;
        f->paint<Project::Offset>(j,nullptr,1,(y/32)*(nx/group)+x/(32*group));
        assert(out[at]==(change>motion?lerp(127,127+motion,phase(j,1,0)):67));
    }
    // Near a strong fixed edge, the motion fit must not disagree
    // more with both real observations. A tie on one still passes.
    f->u.s.b[y/8][x/8]=Foreground::strong|Foreground::guard|3;
    for(int c=0;c<4;c++){
        a[at-16+c]=b[at+16+c]=uint8_t(c?30:127);
        out[at+c]=30;
    }
    auto check=[&](int old,int late,int expected){
        b[at]=uint8_t(late);
        out[at]=uint8_t(old);
        f->paint<Project::Offset>(j,nullptr,1,(y/32)*(nx/group)+x/(32*group));
        assert(out[at]==expected);
    };
    check(50,60,50);
    check(220,60,127);
    check(73,100,127);
    Foreground::Sway fit{f.get(),j};
    f->reveal_x=8;
    fit.precise_id=1;
    fit.brightness[1]=5;
    for(int k=0;k<4;k++){
        int target=at+4*(2+4*(k&1))+pitch*(2+4*(k>>1));
        std::memset(b.data()+target+32,35,3);
        assert(fit.recover(x/8,y/8)==(k>=2));
    }
    auto hud=std::make_unique<fixed::Overlay>();
    constexpr int width=fixed::Overlay::width;
    hud->part[y/32][x/(32*width)].value[(x/16)%(2*width)]=1;
    fit.overlay=hud.get();
    assert(!fit.recover(x/8,y/8));
}

// Preserve the stationary edge of a faint graphic without giving a
// moving silhouette extra coverage. The quarter-resolution test looks
// for the same edge polarity and the output check is pixel specific.
static void check_ink() {
    using F = Foreground;
    auto state = std::make_unique<State>();
    auto f = std::make_unique<F>();
    auto overlay = std::make_unique<fixed::Overlay>();
    std::vector<uint8_t> a(bytes, 30), b(bytes, 30), out(bytes);
    Job j{state.get(), a.data(), b.data(), out.data(), 0, 70, 2, false};
    F::Sway fit{f.get(), j};
    constexpr int u = 9, v = 9, x = 8*u, y = 8*v;
    constexpr int at = y*pitch + 4*x;
    f->active = true;
    f->mask[v][u] = 2;
    f->comp[v][u] = 1;
    fit.bound_mask();
    fit.confirmed[1] = true;
    for (auto& g : state->g) std::memset(g.y, 100, sizeof g.y);
    auto& first = state->g[0].y[2*v][edge+2*u];
    auto& last = state->g[1].y[2*v][edge+2*u];
    assert(!fit.ink(u,v));
    first = 170; last = 30;
    assert(!fit.ink(u,v));
    for (int q : {31, 32, 55, 56}) {
        first = last = uint8_t(100 + q);
        int flags = q >= 56 ? F::stroke | F::strong : q >= 32 ? F::stroke : 0;
        assert(fit.ink(u,v) == flags);
    }
    auto marked = [&]() {
        F::Sway::tiles(&fit, v/4, 0);
        return f->tile_fg[v/4][u/4] == F::screened;
    };
    assert(!marked());
    fit.overlay = overlay.get();
    fit.vx[1] = 16;
    assert(!marked());
    fit.vx[1] = 0;
    auto draw = [&](int color) {
        out[at] = uint8_t(color);
        out[at+1] = out[at+2] = out[at+3] = 30;
        f->paint<Project::Offset>(j, nullptr, 1, (y/32)*(nx/group) + x/(32*group));
        return int(out[at]);
    };
    auto set_edge = [&](int contrast) {
        for (int c = 0; c < 3; c++) a[at-4+c] = b[at-4+c] = uint8_t(30 - contrast);
        assert(F::edge_strength(j, x, y) == contrast);
    };
    assert(marked() && f->u.s.b[v][u] == (F::stroke | F::strong | 2));
    assert(f->mask[v][u] == 2 && f->mask[v][u+1] == 0 && f->u.s.b[v][u+1] == 0);
    assert(f->u.s.a[v][u] == 255);
    set_edge(16);
    int part = phase(j, 1, 0);
    for (int change : {95, 96}) {
        b[at] = uint8_t(30 + change);
        int value = lerp(a[at], b[at], part);
        for (int extra : {31, 32}) {
            int other = value + change + extra;
            assert(draw(other) == (change < 96 && extra >= 32 ? value : other));
        }
    }
    b[at] = 110;
    int value = lerp(a[at], b[at], part);
    for (int q : {32, 56}) for (int contrast : {7, 8, 15, 16}) {
        first = last = uint8_t(100 + q);
        assert(marked());
        set_edge(contrast);
        bool keep = contrast >= 16 && q >= 56;
        bool soften = contrast >= (q >= 56 ? 8 : 16);
        assert(draw(255) == (keep ? value : soften ? avg(255, value) : 255));
    }
    // One conflicting channel is enough to reject the whole pixel.
    b[at-4+1] = 46;
    assert(draw(255) == 255);
    set_edge(16);
    f->mask[v][u] = 3;
    assert(marked() && f->u.s.b[v][u] == (F::stroke | F::strong | 3));
    b[at] = 180;
    value = lerp(a[at], b[at], part);
    assert(draw(value+95) == value+95);
    assert(draw(value+96) == value);
    last = 30;
    assert(marked() && f->u.s.b[v][u] == 3);
    assert(draw(255) == 255);

    // A local camera veto wins even on a recurring edge. An ink marker
    // can never revive an unsupported cell.
    last = first;
    fit.confirmed[1] = false;
    state->g[1].y[2*v][edge+2*u+1] = 40;
    f->fwd_x[v/4][u/4] = 32;
    f->bwd_x[v/4][u/4] = -32;
    for (int k = 0; k < 4; k++) {
        int px = edge+2*u+(k&1), py = 2*v+(k>>1);
        state->g[0].y[py][px-4] = state->g[1].y[py][px];
        state->g[1].y[py][px+4] = state->g[0].y[py][px];
    }
    assert(fit.ink(u,v) == (F::stroke | F::strong));
    assert(marked() && !f->u.s.b[v][u]);
    assert(draw(255) == 255);
}

// A known object covers the left camera landing. The right one remains
// visible. A contradictory pixel, nearby object support or fixed UI must
// leave the original color intact. Repeat in the opposite time order.
static void check_exposure() {
    auto state=std::make_unique<State>();
    auto plans=std::make_unique<Plans>();
    auto& f=plans->foreground;
    std::vector<uint8_t> a(bytes),b(bytes),out(bytes),want(bytes);
    Job j{state.get(),a.data(),b.data(),out.data(),0,70,2,false};
    View view{};
    view.valid=view.guide=true;
    constexpr int tx=4,ty=5,x=tx*32+16,y=ty*32+10;
    constexpr int at=y*pitch+4*x;
    int task=ty*(nx/group)+tx/group;
    f.active=f.paint_only=true;
    f.tile_fg[ty][tx]=1;
    for (int reverse : {0,1}) for (int guard=0;guard<10;guard++) {
        auto fill=[](auto& image,uint8_t v) {
            std::fill(image.begin(),image.end(),v);
            for(int i=3;i<bytes;i+=4)image[i]=255;
        };
        fill(a,30); fill(b,180); fill(out,64);
        want=out;
        if(!guard || guard==7)std::memset(want.data()+at,180,3);
        int camera=guard<7?12:32;
        view.model.p[0]=reverse?-2*camera:2*camera;
        j.a=(reverse?b:a).data();j.b=(reverse?a:b).data();
        f.reveal_x=reverse?-6:6;f.reveal_y=0;
        std::memset(f.mask,0,sizeof(f.mask));
        f.mask[y/8][(x-camera)/8]=guard==1?0:2;
        std::memset(b.data()+at-(camera-6)*4,30,3);
        if(guard==2)std::memset(b.data()+at+3*4,30,3);
        if(guard==3)std::memset(b.data()+at+4*4+pitch,30,3);
        if(guard==4)std::memset(b.data()+at,30,3);
        if(guard==5)std::memset(a.data()+at+6*4,180,3);
        auto overlay=(guard==6 || guard>=8)?&plans->overlay:nullptr;
        if(overlay){
            *overlay={};
            int px=guard==6?x:guard==8?x-camera:x+camera;
            constexpr int width=fixed::Overlay::width;
            overlay->part[ty][px/(32*width)].value[(px/16)%(2*width)]=1u<<((y&28)+((px>>2)&3));
        }
        Project{view,overlay}.expose(j,1,task,f);
        assert(out==want);
    }
}

static void check_exposure_split(const Work& src,const std::vector<uint8_t>& ref) {
    assert(src.projected && src.fg && src.count==3 && src.fg->reveals());
    std::vector<uint8_t> storage(Bands::storage),dst(3*bytes);
    auto run=[](Bands::Stage,auto fn,void* context,int tasks) {
        for(int i=tasks;i-->0;)fn(context,i,0);
        return 0;
    };
    std::vector<uint8_t> custom(3*bytes);
    for(auto word : {0u,0x06030107u}) for(bool retain : {false,true}) {
        Job j=src.job;
        assert(j.schedule.set(word,3));
        Work w{j,src.levels,3,false,src.plans};
        w.camera=src.camera;w.projected=true;w.fg=src.fg;w.overlay=src.overlay;
        if(word){
            j.dest=custom.data();
            for(int k=0;k<draw_tasks;k++)w.render(k);
            assert(custom!=ref);
        }
        const auto& expected=word?custom:ref;
        std::fill(dst.begin(),dst.end(),0x5b);
        j.dest=dst.data();
        Remaining remaining;
        remaining.take(w,j.a,j.b);
        Bands first{w,storage.data(),j,retain};
        assert(!first.execute(run));
        assert(!std::memcmp(expected.data(),dst.data(),bytes));
        std::memset(storage.data(),0x5b,storage.size());
        auto rest=remaining.restore(*src.plans);
        assert(rest.fg==src.fg && !rest.projection_mask());
        Bands second{rest,storage.data(),rest.job,retain};
        assert(!second.execute(run));
        assert(expected==dst);
    }
}

// If the independent fit is implausible, every phase must match the
// ordinary projected image. Retain a genuine endpoint of the search.
static void check_range(State& state, Eighth* levels, Plans& plans) {
    const int x0 = W * 65 / 100, x1 = W * 70 / 100, y0 = H / 10, y1 = H * 95 / 100;
    const float p0 = -28.f * W / 1920.f, p4 = -36.f * W / 1920.f;
    std::vector<uint8_t> a(bytes), b(bytes), truth(bytes), out(3 * bytes), plain(3 * bytes);
    render_scene(a.data(), 0.f, p0, p4, true, x0, x1, y0, y1, 0, 0, -1);
    for (int dx : {0, -2, 4, -8, 6, 8, 14, 22}) {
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
            if (dx == 6) {
                assert(corrected && w.fg->reveal_x==6 && !w.fg->reveal_y);
                if(count==3)check_exposure_split(w,out);
            }
            if (dx == 14) assert(active && corrected && w.fg->reveal_x==14);
            if (dx == 22) assert(!active);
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

    // Keep both the static and local RGB costs at the gate (48).
    // Neither the opposing-vector rule nor the strong camera win
    // above can accept this. A short local vector on a wide, clipped
    // turn should get the camera only on a directly nominated tile.
    std::fill(a.begin(),a.end(),0);
    std::fill(b.begin(),b.end(),16);
    assert(vote(0,64,128) && vote(W-32,-64,-128));
    assert(!vote(0,65,128) && !vote(0,0,127));
    assert(vote(96,0,144) && !vote(96,0,143));
    assert(!vote(256,0,144));
    // A clear static match or poor visible camera samples veto it.
    std::fill(b.begin(),b.end(),15);
    assert(!vote(0,0,128));
    std::fill(b.begin(),b.end(),16);
    for(int row=y;row<y+32;row++)
        memset(b.data()+row*pitch+4*128,24,4*32);
    assert(!vote(0,0,128));
    memset(f.mask,0,sizeof(f.mask));
    std::fill(b.begin(),b.end(),16);
    f.mask[y/8][8]=2;
    assert(!vote(0,0,128));
    assert(!f.active && !w.fg && !w.projection_mask());
}

int main() {
    check_recovered();
    check_ink();
    check_exposure();
    check_screen();
    check_edge_vote();
    check_extension();
    check_donors();
    check_spans();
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
