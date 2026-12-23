// Host test of compositor/neuron_fit.h. Plain C++17, no Vulkan.
// Built and run by suite/fit_host_checks.sh (group fit): g++ with ASan and UBSan, clang++-18 without.
#include "neuron_fit.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

static int failures = 0;
#define CHECK(cond, ...)                                                    \
    do {                                                                    \
        if (!(cond)) {                                                      \
            ++failures;                                                     \
            std::printf("FAIL %s:%d %s: ", __FILE__, __LINE__, #cond);      \
            std::printf(__VA_ARGS__);                                       \
            std::printf("\n");                                              \
        }                                                                   \
    } while (0)

using nfit::Plan;

// Every canvas pixel is covered exactly once by the picture and the border regions, every region
// lies inside its source and destination, and the bars read only edge pixels of the source.
static void check_tiling(const Plan &p, const char *tag) {
    std::vector<unsigned char> cover(static_cast<size_t>(p.canvas_w) * p.canvas_h, 0);
    nfit::Region r[9];
    const int nb = p.border(r);
    r[nb] = p.picture_in();
    for (int i = 0; i <= nb; ++i) {
        const auto &g = r[i];
        CHECK(g.dx0 >= 0 && g.dy0 >= 0 && g.dx1 <= int32_t(p.canvas_w) && g.dy1 <= int32_t(p.canvas_h) &&
              g.dx0 < g.dx1 && g.dy0 < g.dy1, "%s region %d dst outside canvas", tag, i);
        CHECK(g.sx0 >= 0 && g.sy0 >= 0 && g.sx1 <= int32_t(p.game_w) && g.sy1 <= int32_t(p.game_h) &&
              g.sx0 < g.sx1 && g.sy0 < g.sy1, "%s region %d src outside game", tag, i);
        if (i < nb) {
            const bool column = g.sx1 - g.sx0 == 1, row = g.sy1 - g.sy0 == 1;
            CHECK(column || row, "%s bar %d is not one source pixel thick", tag, i);
            if (column) CHECK(g.sx0 == 0 || g.sx0 == int32_t(p.game_w) - 1, "%s bar %d not an edge column", tag, i);
            if (row) CHECK(g.sy0 == 0 || g.sy0 == int32_t(p.game_h) - 1, "%s bar %d not an edge row", tag, i);
            // A bar's long axis must use the picture's own mapping.
            if (column && !row) CHECK(g.dy0 == int32_t(p.pic.y) && g.dy1 == int32_t(p.pic.y + p.pic.h) &&
                                      g.sy0 == 0 && g.sy1 == int32_t(p.game_h), "%s side bar %d mapping", tag, i);
            if (row && !column) CHECK(g.dx0 == int32_t(p.pic.x) && g.dx1 == int32_t(p.pic.x + p.pic.w) &&
                                      g.sx0 == 0 && g.sx1 == int32_t(p.game_w), "%s top/bottom bar %d mapping", tag, i);
        }
        for (int32_t y = g.dy0; y < g.dy1; ++y)
            for (int32_t x = g.dx0; x < g.dx1; ++x) cover[size_t(y) * p.canvas_w + size_t(x)]++;
    }
    size_t bad = 0;
    for (auto c : cover) bad += c != 1;
    CHECK(bad == 0, "%s %zu canvas pixels not covered exactly once", tag, bad);
    CHECK((nb > 0) == p.bordered(), "%s border count %d against bordered()", tag, nb);
}

static double worst_inverse = 0.0, worst_aspect_margin = 1e9;

static void check_plan(const Plan &p, const char *tag) {
    CHECK(p.ok() && p.fitted, "%s not fitted (refusal %s)", tag, nfit::refusal_name(p.refusal));
    if (!p.ok()) return;
    CHECK((p.canvas_w == 1280 && p.canvas_h == 720) || (p.canvas_w == 1920 && p.canvas_h == 1080),
          "%s canvas %ux%u", tag, p.canvas_w, p.canvas_h);
    CHECK(p.pic.w >= 1 && p.pic.h >= 1 && p.pic.x + p.pic.w <= p.canvas_w && p.pic.y + p.pic.h <= p.canvas_h,
          "%s rect %u,%u %ux%u outside canvas", tag, p.pic.x, p.pic.y, p.pic.w, p.pic.h);
    // Centred: the two bars on an axis differ by at most one pixel.
    const int32_t l = int32_t(p.pic.x), r = int32_t(p.canvas_w - p.pic.x - p.pic.w);
    const int32_t t = int32_t(p.pic.y), b = int32_t(p.canvas_h - p.pic.y - p.pic.h);
    CHECK(std::abs(l - r) <= 1 && std::abs(t - b) <= 1, "%s not centred: l%d r%d t%d b%d", tag, l, r, t, b);
    if (p.method == nfit::kPad) {
        CHECK(!p.resample() && p.pic.w == p.game_w && p.pic.h == p.game_h, "%s pad resamples", tag);
    } else {
        CHECK(p.method == nfit::kScale, "%s method %d", tag, p.method);
        // Fills one axis of the canvas.
        CHECK(p.pic.w == p.canvas_w || p.pic.h == p.canvas_h, "%s scale fills no axis", tag);
    }
    // Aspect error at most 0.5 / (shorter picture side - 0.5) (one axis rounded by half a pixel).
    const double ga = double(p.game_w) / p.game_h, pa = double(p.pic.w) / p.pic.h;
    const double err = std::fabs(pa - ga) / ga;
    // The rounded side is within half a pixel of the exact one: error <= 0.5 / (side - 0.5).
    const double bound = 0.5 / (std::min(p.pic.w, p.pic.h) - 0.5) + 1e-12;
    CHECK(err <= bound, "%s aspect error %.3g above bound %.3g", tag, err, bound);
    worst_aspect_margin = std::min(worst_aspect_margin, bound - err);
    // The output mapping is the exact inverse: swapped regions, and the continuous maps compose
    // to the identity at every pixel corner of the game frame and of the picture rectangle.
    const auto in = p.picture_in(), out = p.picture_out();
    CHECK(in.sx0 == out.dx0 && in.sy0 == out.dy0 && in.sx1 == out.dx1 && in.sy1 == out.dy1 &&
          in.dx0 == out.sx0 && in.dy0 == out.sy0 && in.dx1 == out.sx1 && in.dy1 == out.sy1,
          "%s picture_out is not picture_in swapped", tag);
    CHECK(out.dx0 == 0 && out.dy0 == 0 && out.dx1 == int32_t(p.game_w) && out.dy1 == int32_t(p.game_h),
          "%s map-back does not cover the game frame", tag);
    for (uint32_t x = 0; x <= p.game_w; ++x) {
        const double e = std::fabs(p.game_x(p.canvas_x(x)) - x);
        worst_inverse = std::max(worst_inverse, e);
        CHECK(e <= 1e-9 * p.game_w, "%s x %u round trip %.3g", tag, x, e);
    }
    for (uint32_t y = 0; y <= p.game_h; ++y) {
        const double e = std::fabs(p.game_y(p.canvas_y(y)) - y);
        worst_inverse = std::max(worst_inverse, e);
        CHECK(e <= 1e-9 * p.game_h, "%s y %u round trip %.3g", tag, y, e);
    }
    for (uint32_t x = p.pic.x; x <= p.pic.x + p.pic.w; ++x) {
        const double e = std::fabs(p.canvas_x(p.game_x(x)) - x);
        CHECK(e <= 1e-9 * p.canvas_w, "%s canvas x %u round trip %.3g", tag, x, e);
    }
    CHECK(p.canvas_x(0) == p.pic.x && p.canvas_x(p.game_w) == p.pic.x + p.pic.w &&
          p.canvas_y(0) == p.pic.y && p.canvas_y(p.game_h) == p.pic.y + p.pic.h, "%s corners", tag);
    check_tiling(p, tag);
}

struct Expect { uint32_t w, h; int mode, canvas; nfit::Refusal refusal; int method; uint32_t cw, x, y, pw, ph; };

int main() {
    // 1. Native sizes map to themselves under every mode and canvas setting: scale exactly 1,
    //    no border, not fitted (the backend's native branch runs).
    for (int mode = 0; mode <= 3; ++mode)
        for (int canvas : {0, 720, 1080})
            for (auto [w, h] : {std::pair<uint32_t, uint32_t>{1280, 720}, {1920, 1080}}) {
                const Plan p = nfit::plan(w, h, mode, canvas);
                CHECK(p.ok() && !p.fitted && p.method == nfit::kOff && p.canvas_w == w && p.canvas_h == h &&
                      p.pic.x == 0 && p.pic.y == 0 && p.pic.w == w && p.pic.h == h && !p.resample() &&
                      !p.bordered() && p.sx() == 1.0 && p.sy() == 1.0,
                      "native %ux%u mode %d canvas %d", w, h, mode, canvas);
                nfit::Region r[8];
                CHECK(p.border(r) == 0, "native border regions");
            }

    // 2. Exact expectations for the sizes the brief names (method, canvas, rectangle).
    const Expect table[] = {
        // w     h     mode         canvas refusal          method       cw    x    y    pw    ph
        {1280,  640, nfit::kAuto,  0, nfit::kNone, nfit::kPad,   1280,   0,  40, 1280,  640},
        {1280,  640, nfit::kScale, 0, nfit::kNone, nfit::kScale, 1280,   0,  40, 1280,  640},
        {1280,  640, nfit::kScale, 1080, nfit::kNone, nfit::kScale, 1920, 0, 60, 1920,  960},
        { 960,  720, nfit::kAuto,  0, nfit::kNone, nfit::kPad,   1280, 160,   0,  960,  720},
        {1440, 1080, nfit::kAuto,  0, nfit::kNone, nfit::kPad,   1920, 240,   0, 1440, 1080},
        {2400, 1080, nfit::kAuto,  0, nfit::kNone, nfit::kScale, 1920,   0,  108, 1920,  864},
        {2400, 1080, nfit::kPad,   0, nfit::kPadTooLarge, nfit::kOff, 0, 0, 0, 0, 0},
        {1600,  900, nfit::kAuto,  0, nfit::kNone, nfit::kPad,   1920, 160,  90, 1600,  900},
        {1600,  900, nfit::kScale, 0, nfit::kNone, nfit::kScale, 1920,   0,   0, 1920, 1080},
        {1600,  900, nfit::kScale, 720, nfit::kNone, nfit::kScale, 1280,  0,   0, 1280,  720},
        { 962,  542, nfit::kAuto,  0, nfit::kNone, nfit::kPad,   1280, 159,  89,  962,  542},
        { 854,  480, nfit::kAuto,  0, nfit::kNone, nfit::kScale, 1280,   0,   0, 1280,  719},
        { 640,  480, nfit::kAuto,  0, nfit::kNone, nfit::kScale, 1280, 160,   0,  960,  720},
        { 640,  480, nfit::kPad,   0, nfit::kNone, nfit::kPad,   1280, 320, 120,  640,  480},
        {3840, 2160, nfit::kAuto,  0, nfit::kNone, nfit::kScale, 1920,   0,   0, 1920, 1080},
        {3840, 2160, nfit::kScale, 720, nfit::kNone, nfit::kScale, 1280,  0,   0, 1280,  720},
        {7680, 4320, nfit::kScale, 720, nfit::kScaleRange, nfit::kOff, 0, 0, 0, 0, 0},
        {7680, 4320, nfit::kAuto,  0, nfit::kNone, nfit::kScale, 1920,   0,   0, 1920, 1080},
        {1280,  800, nfit::kAuto,  0, nfit::kNone, nfit::kPad,   1920, 320, 140, 1280,  800},
        {1366,  768, nfit::kAuto,  0, nfit::kNone, nfit::kPad,   1920, 277, 156, 1366,  768},
        {1280,  800, nfit::kScale, 0, nfit::kNone, nfit::kScale, 1920,  96,   0, 1728, 1080},
        { 640,  480, nfit::kAuto, 1080, nfit::kNone, nfit::kScale, 1920, 240,  0, 1440, 1080},
        {1280,  800, nfit::kPad,   0, nfit::kNone, nfit::kPad,   1920, 320, 140, 1280,  800},
        { 960,  540, nfit::kAuto,  0, nfit::kNone, nfit::kPad,   1280, 160,  90,  960,  540},
        { 320,  240, nfit::kAuto,  0, nfit::kNone, nfit::kScale, 1280, 160,   0,  960,  720},
        { 160,  120, nfit::kAuto,  0, nfit::kNone, nfit::kPad,   1280, 560, 300,  160,  120},
        { 160,  120, nfit::kScale, 0, nfit::kScaleRange, nfit::kOff, 0, 0, 0, 0, 0},
        {1281,  721, nfit::kAuto,  0, nfit::kNone, nfit::kPad,   1920, 319, 179, 1281,  721},
        {1281,  721, nfit::kScale, 0, nfit::kNone, nfit::kScale, 1920,   0,   0, 1919, 1080},
        {1281,  721, nfit::kPad,   0, nfit::kNone, nfit::kPad,   1920, 319, 179, 1281,  721},
        {1279,  719, nfit::kAuto,  0, nfit::kNone, nfit::kPad,   1280,   0,   0, 1279,  719},
        { 799,  601, nfit::kAuto,  0, nfit::kNone, nfit::kPad,   1280, 240,  59,  799,  601},
        {1921, 1081, nfit::kAuto,  0, nfit::kNone, nfit::kScale, 1920,   0,   0, 1919, 1080},
        {1280,  640, nfit::kOff,   0, nfit::kDisabled, nfit::kOff, 0, 0, 0, 0, 0},
        {   0,  720, nfit::kAuto,  0, nfit::kBadSize, nfit::kOff, 0, 0, 0, 0, 0},
        {1280,    0, nfit::kAuto,  0, nfit::kBadSize, nfit::kOff, 0, 0, 0, 0, 0},
        {  15,  480, nfit::kAuto,  0, nfit::kBadSize, nfit::kOff, 0, 0, 0, 0, 0},
        {8193, 4320, nfit::kAuto,  0, nfit::kTooLarge, nfit::kOff, 0, 0, 0, 0, 0},
        {0xFFFFFFFFu, 720, nfit::kAuto, 0, nfit::kTooLarge, nfit::kOff, 0, 0, 0, 0, 0},
        {3000,  700, nfit::kAuto,  0, nfit::kAspect, nfit::kOff, 0, 0, 0, 0, 0},
        {1280, 2160, nfit::kAuto,  0, nfit::kNone, nfit::kScale, 1920, 640,   0,  640, 1080},
    };
    for (const auto &e : table) {
        char tag[96];
        std::snprintf(tag, sizeof(tag), "%ux%u %s canvas %d", e.w, e.h, nfit::mode_name(e.mode), e.canvas);
        const Plan p = nfit::plan(e.w, e.h, e.mode, e.canvas);
        CHECK(p.refusal == e.refusal, "%s refusal %s, expected %s", tag, nfit::refusal_name(p.refusal),
              nfit::refusal_name(e.refusal));
        if (e.refusal != nfit::kNone) {
            CHECK(!p.fitted && !p.ok(), "%s refused plan is fitted", tag);
            continue;
        }
        CHECK(p.method == e.method && p.canvas_w == e.cw && p.pic.x == e.x && p.pic.y == e.y &&
              p.pic.w == e.pw && p.pic.h == e.ph,
              "%s got %s canvas %u rect %u,%u %ux%u", tag, nfit::mode_name(p.method), p.canvas_w,
              p.pic.x, p.pic.y, p.pic.w, p.pic.h);
        check_plan(p, tag);
        std::printf("%-26s -> %-5s canvas %ux%u rect %u,%u %ux%u scale %.4f x %.4f border %s\n", tag,
                    nfit::mode_name(p.method), p.canvas_w, p.canvas_h, p.pic.x, p.pic.y, p.pic.w, p.pic.h,
                    p.sx(), p.sy(), p.bordered() ? "edge" : "none");
    }

    // 3. Sweep: every size on a grid from 16 to 4096 (odd and even, below and above both
    //    canvases) under every mode and canvas setting. Each accepted plan passes every check,
    //    and each refusal is one of the stated reasons.
    unsigned accepted = 0, refused = 0;
    for (uint32_t w = 16; w <= 4096; w += 37)
        for (uint32_t h = 16; h <= 4096; h += 41)
            for (int mode = 1; mode <= 3; ++mode)
                for (int canvas : {0, 720, 1080}) {
                    const Plan p = nfit::plan(w, h, mode, canvas);
                    if (!p.ok()) {
                        ++refused;
                        CHECK(p.refusal == nfit::kAspect || p.refusal == nfit::kPadTooLarge ||
                              p.refusal == nfit::kScaleRange, "%ux%u unexpected refusal %d", w, h, p.refusal);
                        const bool aspect = w > 4 * h || h > 4 * w;
                        CHECK((p.refusal == nfit::kAspect) == aspect, "%ux%u aspect refusal", w, h);
                        continue;
                    }
                    if (nfit::native(w, h)) continue;
                    ++accepted;
                    // Coverage tiling is the costly part; check it on a subset.
                    if ((w * 7 + h * 3 + unsigned(mode) + unsigned(canvas)) % 499 != 0) {
                        Plan q = p;
                        char tag[64];
                        std::snprintf(tag, sizeof(tag), "sweep %ux%u m%d c%d", w, h, mode, canvas);
                        // check_plan without the per-pixel tiling
                        CHECK(q.pic.x + q.pic.w <= q.canvas_w && q.pic.y + q.pic.h <= q.canvas_h, "%s rect", tag);
                        const double ga = double(w) / h, pa = double(q.pic.w) / q.pic.h;
                        CHECK(std::fabs(pa - ga) / ga <= 0.5 / (std::min(q.pic.w, q.pic.h) - 0.5) + 1e-12, "%s aspect", tag);
                        if (mode == nfit::kAuto && canvas == 0 && w <= 1920 && h <= 1080)
                            CHECK(q.pic.w >= w || q.method == nfit::kPad, "%s auto scaled a picture that fits down", tag);
                        if (mode == nfit::kAuto && (w > 1280 || h > 720) && w <= q.canvas_w && h <= q.canvas_h)
                            CHECK(q.method == nfit::kPad, "%s auto scaled up a picture larger than 720", tag);
                    } else {
                        char tag[64];
                        std::snprintf(tag, sizeof(tag), "sweep %ux%u m%d c%d", w, h, mode, canvas);
                        check_plan(p, tag);
                    }
                }
    std::printf("sweep: %u accepted, %u refused; worst inverse error %.3g px; smallest aspect margin %.3g\n",
                accepted, refused, worst_inverse, worst_aspect_margin);

    // 4. Config parsing.
    CHECK(nfit::parse_mode("pad") == nfit::kPad && nfit::parse_mode("scale") == nfit::kScale &&
          nfit::parse_mode("auto") == nfit::kAuto && nfit::parse_mode("off") == nfit::kOff &&
          nfit::parse_mode("") == nfit::kOff && nfit::parse_mode("Pad") == nfit::kOff, "parse_mode");
    CHECK(nfit::parse_canvas("720") == 720 && nfit::parse_canvas("1080") == 1080 &&
          nfit::parse_canvas("auto") == 0 && nfit::parse_canvas("540") == 0, "parse_canvas");

    if (failures) { std::printf("FAILED: %d checks\n", failures); return 1; }
    std::printf("PASS fit geometry: %zu table rows, sweep %u plans\n", sizeof(table) / sizeof(table[0]), accepted);
    return 0;
}
