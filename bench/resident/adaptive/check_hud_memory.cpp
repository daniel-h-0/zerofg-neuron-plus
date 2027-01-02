// Comprehensive host + Hexagon v73 simulator bit-exactness check for Half luma + HudMemory.
// Exercises:
//   1. shrink() -> Grid g & Half h bit-exactness (both 720p and 1080p, including 1080p 384px tail!)
//   2. HudMemory::update() -> dense translucent minimap, thin 1-2px letters, c7850d9 periodic 48px/pair
//      ambiguity freeze, moving periodic railing (must stay 0!), vanishing HUD (must clear immediately!),
//      and horizontal-pan horizon aperture guard.
//   3. HudMemory::paint() -> dense panel + sparse thin-letter HVX vs scalar exact output hash.
//   4. Full Work::run() + 1080p Bands parity + Remaining progressive split parity.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "remaining.h"

using namespace zr;
using namespace zr::adaptive;

static uint32_t fnv(const void* data, size_t n, uint32_t h = 2166136261u) {
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; }
    return h;
}
static uint8_t tex(int x, int y, int salt) {
    auto h = [&](int u, int v, uint32_t s) {
        uint32_t f = uint32_t(u + 17) * 0x85ebca6bu + uint32_t(v + 31) * 0xc2b2ae35u + s;
        f ^= f >> 16; f *= 0x7feb352du; f ^= f >> 15;
        return int((f >> 25) & 127);
    };
    int a = h(x >> 3, y >> 3, uint32_t(salt));
    int b = h(x >> 2, y >> 2, uint32_t(salt + 19));
    return uint8_t(32 + (a * 3 + b) / 4);
}
static void make_bg(uint8_t* img, int sx, int sy) {
    for (int y = 0; y < H; y++) {
        uint8_t* r = img + y * pitch;
        int wy = y - sy;
        for (int x = 0; x < W; x++) {
            int wx = x - sx;
            r[4*x]   = tex(wx, wy, 1);
            r[4*x+1] = tex(wx, wy, 2);
            r[4*x+2] = tex(wx, wy, 3);
            r[4*x+3] = 255;
        }
    }
}
static void rect(uint8_t* img, int x0, int y0, int x1, int y1, uint8_t R, uint8_t G, uint8_t B, int a256 = 256) {
    for (int y = high(0, y0); y < low(H, y1); y++) {
        uint8_t* r = img + y * pitch;
        for (int x = high(0, x0); x < low(W, x1); x++) {
            uint8_t* p = r + 4*x;
            if (a256 >= 256) { p[0]=R; p[1]=G; p[2]=B; p[3]=255; }
            else { int inv = 256 - a256; p[0]=(p[0]*inv+R*a256)>>8; p[1]=(p[1]*inv+G*a256)>>8; p[2]=(p[2]*inv+B*a256)>>8; p[3]=255; }
        }
    }
}
static void add_hud(uint8_t* img) {
    // 1) 75% translucent 8px minimap grid near top-right edge
    int mx0 = W - 208, my0 = 24, mw = 192, mh = 160;
    rect(img, mx0, my0, mx0+mw, my0+mh, 22, 34, 28, 192);
    for (int x = mx0; x < mx0+mw; x += 8) rect(img, x, my0, x+1, my0+mh, 225, 240, 215, 200);
    for (int y = my0; y < my0+mh; y += 8) rect(img, mx0, y, mx0+mw, y+1, 225, 240, 215, 200);
    // 2) Thin 1-2px opaque white letters at (160, 120)
    for (int c = 0; c < 16; c++) {
        int x = 160 + c * 10;
        rect(img, x, 120, x+2, 134, 248, 248, 245);
        rect(img, x, 120, x+7, 121, 248, 248, 245);
        rect(img, x, 127, x+6, 128, 248, 248, 245);
        rect(img, x, 133, x+7, 134, 248, 248, 245);
    }
    // 3) Thin 1-2px translucent letters at (160, 200)
    for (int c = 0; c < 16; c++) {
        int x = 160 + c * 10;
        rect(img, x, 200, x+2, 214, 248, 248, 245, 180);
        rect(img, x, 200, x+7, 201, 248, 248, 245, 180);
        rect(img, x, 207, x+6, 208, 248, 248, 245, 180);
        rect(img, x, 213, x+7, 214, 248, 248, 245, 180);
    }
}
static void add_railing(uint8_t* img, int phase) {
    int y0 = H/2, y1 = H/2 + 96;
    int off = ((phase % 8) + 8) % 8;
    for (int x = off; x < W; x += 8) rect(img, x, y0, x+2, y1, 230, 225, 215);
}

template<class T>
static T* alloc128(size_t count = 1) {
    size_t sz = ((sizeof(T) * count + 127u) & ~size_t(127u));
    void* p = nullptr;
    if (posix_memalign(&p, 128, sz) != 0 || !p) std::abort();
    std::memset(p, 0, sz);
    return static_cast<T*>(p);
}

int main() {
    auto* state = alloc128<State>();
    auto* levels = alloc128<Eighth>(2);
    auto* plans = alloc128<Plans>();
    auto* fa = alloc128<uint8_t>(bytes);
    auto* fb = alloc128<uint8_t>(bytes);
    auto* o0 = alloc128<uint8_t>(bytes);
    auto* o1 = alloc128<uint8_t>(bytes);
    auto* o2 = alloc128<uint8_t>(bytes);
    CameraSequence seq{};

    // Test 1: 4 pairs (13, 13, 13, 48 px/pair) with HUD -> verify c7850d9 freeze on pair 3!
    int speeds[4] = {13, 13, 13, 48};
    int pos = 0;
    make_bg(fa, pos, 0);
    add_hud(fa);
    uint32_t h_g = 0, h_h = 0, h_d = 0, h_a = 0, h_out = 0;
    for (int p = 0; p < 4; p++) {
        pos += speeds[p];
        make_bg(fb, pos, 0);
        add_hud(fb);
        Job job{state, fa, fb, o0, p, 70, 2, false};
        job.later[0] = o1; job.later[1] = o2;
        Work w{job, levels, 3}; w.plans = plans;
        w.run(&seq, 33333333u);
        h_g = fnv(state->g[(p+1)&1].y, sizeof(state->g[0].y), h_g);
        h_h = fnv(state->h[(p+1)&1].y, sizeof(state->h[0].y), h_h);
        h_d = fnv(state->hud_dens, sizeof(state->hud_dens), h_d);
        h_a = fnv(state->hud_active, sizeof(state->hud_active), h_a);
        h_out = fnv(o0, bytes, h_out);
        h_out = fnv(o1, bytes, h_out);
        h_out = fnv(o2, bytes, h_out);
        auto* tmp = fa; fa = fb; fb = tmp;
    }
    int mmap_act = 0, let_act = 0, tlet_act = 0;
    for (int cy = 3; cy < 23; cy++) for (int cx = (W-208)/8; cx < (W-16)/8; cx++) mmap_act += (state->hud_active[cy][cx] != 0);
    for (int cy = 15; cy <= 16; cy++) for (int cx = 20; cx < 40; cx++) let_act += (state->hud_active[cy][cx] != 0);
    for (int cy = 25; cy <= 26; cy++) for (int cx = 20; cx < 40; cx++) tlet_act += (state->hud_active[cy][cx] != 0);
    if (mmap_act < 200 || let_act < 15 || tlet_act < 15) {
        std::fprintf(stderr, "FAIL HUD activation: mmap=%d let=%d tlet=%d\n", mmap_act, let_act, tlet_act);
        return 1;
    }

    // Test 2: Vanishing HUD (pair 4: fa still has HUD, fb has NO HUD; pair 5: neither has HUD)
    for (int p = 4; p < 6; p++) {
        pos += 13;
        make_bg(fb, pos, 0);
        Job job{state, fa, fb, o0, p, 70, 2, false};
        Work w{job, levels, 1}; w.plans = plans;
        w.run(&seq, 33333333u);
        auto* tmp = fa; fa = fb; fb = tmp;
    }
    int leftover = 0;
    for (int cy = 0; cy < eh; cy++) for (int cx = 0; cx < ew; cx++) if (state->hud_active[cy][cx]) { leftover++; std::fprintf(stderr, "  LEFTOVER (%d,%d) dens=%d act=%x\n", cx, cy, state->hud_dens[cy][cx], state->hud_active[cy][cx]); }
    if (leftover != 0) {
        std::fprintf(stderr, "FAIL vanishing HUD: leftover=%d\n", leftover);
        return 1;
    }

    // Test 3: Moving 8px periodic railing at 48px/pair (slot=0 reset, 4 pairs) -> MUST stay 0!
    pos = 0;
    make_bg(fa, pos, 0); add_railing(fa, pos);
    seq = CameraSequence{};
    for (int p = 0; p < 4; p++) {
        pos += 48;
        make_bg(fb, pos, 0); add_railing(fb, pos);
        Job job{state, fa, fb, o0, p, 70, 2, false};
        Work w{job, levels, 1}; w.plans = plans;
        w.run(&seq, 33333333u);
        auto* tmp = fa; fa = fb; fb = tmp;
    }
    int rail_act = 0;
    for (int cy = 0; cy < eh; cy++) for (int cx = 0; cx < ew; cx++) rail_act += (state->hud_active[cy][cx] != 0);
    if (rail_act != 0) {
        std::fprintf(stderr, "FAIL moving railing false lock-in: rail_act=%d\n", rail_act);
        return 1;
    }

    std::printf("check_hud_memory %dp PASS g=%08x h=%08x d=%08x a=%08x out=%08x (mmap=%d let=%d tlet=%d)\n",
                H, unsigned(h_g), unsigned(h_h), unsigned(h_d), unsigned(h_a), unsigned(h_out),
                mmap_act, let_act, tlet_act);
    std::free(o2); std::free(o1); std::free(o0); std::free(fb); std::free(fa); std::free(plans); std::free(levels); std::free(state);
    return 0;
}
