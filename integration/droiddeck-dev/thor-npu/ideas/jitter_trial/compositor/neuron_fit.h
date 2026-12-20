/*
 * neuron_fit.h - where a game frame of any size goes on one of Neuron+'s two worker canvases.
 *
 * Plain C++17, no Vulkan. framegen_neuron.cpp turns the regions below into transfer commands;
 * suite/fit_geometry_test.cpp checks them on the host.
 *
 * Neuron+ is compiled for exactly 1280x720 and 1920x1080. The fit stage places a game frame of
 * another size on one of those canvases on the GPU before the worker reads it, and maps each
 * generated canvas back to the game's size afterwards. It resamples and copies only: it never
 * makes a frame. Generation stays on the NPU, and a size the stage cannot fit keeps today's
 * pass-through of real frames.
 *
 * Methods
 *   pad    1:1 copy, centred on the smallest canvas that holds the picture. Refused when the
 *          picture is larger than that canvas (never a silent resample).
 *   scale  bilinear resample that keeps the aspect ratio and fills the canvas on one axis.
 *          Bars remain on the other axis. Stretching was rejected: it changes the shape of the
 *          motion the worker estimates (a circle's motion becomes an ellipse's) and gains at
 *          most the bar area.
 *   auto   PROVISIONAL rule, see plan() below. Nothing behind it is measured on our side.
 *
 * Border: edge replication. Every border pixel is the nearest source edge pixel (the picture's
 * own mapping extended with clamp-to-edge). Reasons:
 *   - Black bars are static. They meet the picture in a hard edge that does not move with it,
 *     and the worker's tiles there see a strong still edge next to motion. The scene-cut vote
 *     counts tiles over the whole canvas (report item M5) and black tiles would vote "good"
 *     on every frame. Edge fill moves with the picture's edge. Its effect on the cut and HUD
 *     decisions is still unmeasured (M5).
 *   - The map-back blit filters bilinearly from the picture rectangle and reads up to half a
 *     canvas pixel across its edge. With edge fill that pixel is the picture's own edge
 *     colour; with black it would darken the returned frame's outermost pixels.
 */
#ifndef NEURON_FIT_H
#define NEURON_FIT_H

#include <cstdint>
#include <cstring>

namespace nfit {

enum Mode : int { kOff = 0, kPad = 1, kScale = 2, kAuto = 3 };

enum Refusal : int {
    kNone = 0,       // the plan can run (fitted, or a native size that needs no fit)
    kDisabled,       // neuron_fit=off and the size is not native: today's pass-through
    kBadSize,        // a side is zero or below kMinSide
    kTooLarge,       // a side is above kMaxSide
    kAspect,         // longer side more than kMaxAspect times the shorter
    kPadTooLarge,    // pad asked for a picture larger than its canvas
    kScaleRange,     // the resample factor is outside [1/kMaxDown, kMaxUp]
};

constexpr uint32_t kMinSide   = 16;
constexpr uint32_t kMaxSide   = 8192;   // Vulkan's guaranteed maxImageDimension2D is 4096; Adreno
                                        // and Lavapipe report 16384. 8192 bounds the arithmetic.
constexpr uint32_t kMaxAspect = 4;
constexpr uint32_t kMaxUp     = 4;      // bilinear upscale beyond x4 only adds blur
constexpr uint32_t kMaxDown   = 4;      // a bilinear blit has no mip chain; below 1/4 it skips
                                        // source pixels entirely and aliases
/* PROVISIONAL (auto): pad when the 1:1 picture covers at least this share of its canvas,
 * otherwise scale it up within the same canvas. Evidence, the tester's GPU-side study only:
 *   Katamari, 4:3 content: scaling onto the 16:9 canvas beat padding by 0.3-0.5 dB. At 640x480
 *     the 1:1 picture covers 33 % of the 720 canvas.
 *   Arkham City, 1280x640: scaling up x1.5 into the 1080 canvas cost 0.5-1.0 dB against
 *     padding. At 1:1 it covers 89 % of the 720 canvas.
 * Any threshold between 34 and 89 separates the two; 50 is a midpoint, not a measurement. */
constexpr uint32_t kAutoPadSharePct = 50;

struct Rect { uint32_t x, y, w, h; };

/* A transfer region: source rectangle [sx0,sx1) x [sy0,sy1) onto destination [dx0,dx1) x [dy0,dy1).
 * Same extents in source and destination means a 1:1 copy. */
struct Region { int32_t sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1; };

struct Plan {
    Refusal  refusal = kDisabled;
    bool     fitted  = false;    // the stage runs (game size differs from the canvas)
    Mode     method  = kOff;     // kPad or kScale when fitted; kOff otherwise
    uint32_t game_w = 0, game_h = 0;
    uint32_t canvas_w = 0, canvas_h = 0;
    Rect     pic{};              // the picture's rectangle on the canvas

    bool ok() const { return refusal == kNone; }
    /* Resampled (bilinear blit) or 1:1 (copy). A scale plan whose rectangle has the game's size
     * is a copy too: 960x720 under scale lands at 1:1. */
    bool resample() const { return pic.w != game_w || pic.h != game_h; }
    bool bordered() const { return pic.w != canvas_w || pic.h != canvas_h; }
    /* Scale factors as exact ratios; double only for logging. */
    double sx() const { return game_w ? static_cast<double>(pic.w) / game_w : 0.0; }
    double sy() const { return game_h ? static_cast<double>(pic.h) / game_h : 0.0; }

    /* Continuous coordinates (pixel corners at integers). to_game is the exact inverse of
     * to_canvas: both are the one affine map between [0,game) and [pic.x, pic.x+pic.w). */
    double canvas_x(double gx) const { return pic.x + gx * pic.w / game_w; }
    double canvas_y(double gy) const { return pic.y + gy * pic.h / game_h; }
    double game_x(double cx) const { return (cx - pic.x) * game_w / pic.w; }
    double game_y(double cy) const { return (cy - pic.y) * game_h / pic.h; }

    /* The game frame onto the canvas, and the canvas back onto a frame of the game's size.
     * picture_out is picture_in with source and destination swapped. */
    Region picture_in() const {
        return {0, 0, static_cast<int32_t>(game_w), static_cast<int32_t>(game_h),
                static_cast<int32_t>(pic.x), static_cast<int32_t>(pic.y),
                static_cast<int32_t>(pic.x + pic.w), static_cast<int32_t>(pic.y + pic.h)};
    }
    Region picture_out() const {
        const Region r = picture_in();
        return {r.dx0, r.dy0, r.dx1, r.dy1, r.sx0, r.sy0, r.sx1, r.sy1};
    }

    /* Edge fill, read from the source frame and drawn with nearest filtering: up to four bars
     * and four corners. Bars are one source pixel thick and stretched; the bar's long axis uses
     * the picture's own mapping. Returns the count written to out (at most 8). Empty bars are
     * left out. Together with picture_in() they tile the canvas exactly once. */
    int border(Region out[8]) const {
        if (!fitted) return 0;
        const int32_t w = static_cast<int32_t>(game_w), h = static_cast<int32_t>(game_h);
        const int32_t x0 = static_cast<int32_t>(pic.x), y0 = static_cast<int32_t>(pic.y);
        const int32_t x1 = x0 + static_cast<int32_t>(pic.w), y1 = y0 + static_cast<int32_t>(pic.h);
        const int32_t cw = static_cast<int32_t>(canvas_w), ch = static_cast<int32_t>(canvas_h);
        int n = 0;
        auto add = [&](int32_t sx0, int32_t sy0, int32_t sx1, int32_t sy1,
                       int32_t dx0, int32_t dy0, int32_t dx1, int32_t dy1) {
            if (dx1 > dx0 && dy1 > dy0) out[n++] = {sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1};
        };
        add(0, 0, 1, h,         0, y0, x0, y1);        // left
        add(w - 1, 0, w, h,     x1, y0, cw, y1);       // right
        add(0, 0, w, 1,         x0, 0, x1, y0);        // top
        add(0, h - 1, w, h,     x0, y1, x1, ch);       // bottom
        add(0, 0, 1, 1,         0, 0, x0, y0);         // top left
        add(w - 1, 0, w, 1,     x1, 0, cw, y0);        // top right
        add(0, h - 1, 1, h,     0, y1, x0, ch);        // bottom left
        add(w - 1, h - 1, w, h, x1, y1, cw, ch);       // bottom right
        return n;
    }
};

/* A check of a filled canvas read back on the CPU (neuron_fit_check=1 on the device, the Lavapipe
 * test on the host). px is the canvas, row stride in pixels. Returns the number of border pixels
 * that break the edge fill:
 *   1:1 plans: every border pixel must equal the picture's own edge pixel next to it (the nearest
 *     source edge pixel is the picture's edge pixel when nothing is resampled);
 *   resampled plans: a side bar's row (a top or bottom bar's column, a corner) must be constant
 *     along the bar's short axis, since every pixel in it stretches one source pixel.
 * *checked receives the number of border pixels looked at. */
inline uint32_t border_mismatches(const Plan &p, const uint32_t *px, size_t stride, uint32_t *checked) {
    uint32_t bad = 0, seen = 0;
    if (p.fitted) {
        const uint32_t x0 = p.pic.x, y0 = p.pic.y, x1 = p.pic.x + p.pic.w, y1 = p.pic.y + p.pic.h;
        auto at = [&](uint32_t x, uint32_t y) { return px[size_t(y) * stride + x]; };
        auto clampu = [](uint32_t v, uint32_t lo, uint32_t hi) { return v < lo ? lo : v > hi ? hi : v; };
        for (uint32_t y = 0; y < p.canvas_h; ++y)
            for (uint32_t x = 0; x < p.canvas_w; ++x) {
                const bool inside_x = x >= x0 && x < x1, inside_y = y >= y0 && y < y1;
                if (inside_x && inside_y) continue;
                ++seen;
                uint32_t ref;
                if (!p.resample()) {
                    ref = at(clampu(x, x0, x1 - 1), clampu(y, y0, y1 - 1));
                } else if (inside_y) {          // side bar: constant along its row
                    ref = at(x < x0 ? 0 : x1, y);
                } else if (inside_x) {          // top or bottom bar: constant along its column
                    ref = at(x, y < y0 ? 0 : y1);
                } else {                        // corner: one source pixel
                    ref = at(x < x0 ? 0 : x1, y < y0 ? 0 : y1);
                }
                bad += at(x, y) != ref;
            }
    }
    if (checked) *checked = seen;
    return bad;
}

inline bool native(uint32_t w, uint32_t h) {
    return (w == 1280 && h == 720) || (w == 1920 && h == 1080);
}

inline const char *mode_name(int m) {
    switch (m) {
    case kPad: return "pad";
    case kScale: return "scale";
    case kAuto: return "auto";
    default: return "off";
    }
}

inline const char *refusal_name(int r) {
    switch (r) {
    case kNone: return "none";
    case kDisabled: return "fit off";
    case kBadSize: return "size below 16 px";
    case kTooLarge: return "size above 8192 px";
    case kAspect: return "aspect beyond 4:1";
    case kPadTooLarge: return "picture larger than the pad canvas";
    case kScaleRange: return "scale outside 1/4..4";
    default: return "unknown";
    }
}

/* neuron_fit value: off|pad|scale|auto. Anything else is off. */
inline int parse_mode(const char *v) {
    if (std::strcmp(v, "pad") == 0) return kPad;
    if (std::strcmp(v, "scale") == 0) return kScale;
    if (std::strcmp(v, "auto") == 0) return kAuto;
    return kOff;
}

/* neuron_fit_canvas value: auto (0), 720 or 1080. Anything else is auto. */
inline int parse_canvas(const char *v) {
    if (std::strcmp(v, "720") == 0) return 720;
    if (std::strcmp(v, "1080") == 0) return 1080;
    return 0;
}

/*
 * The plan for a game frame of w x h.
 *
 *   mode    kOff, kPad, kScale or kAuto (the neuron_fit setting)
 *   canvas  0 (auto), 720 or 1080 (neuron_fit_canvas). Auto takes the 720 canvas when the game
 *           frame fits inside 1280x720 and the 1080 canvas otherwise. The 720 worker is the
 *           cheaper one (shifted-still floor 2.463 ms against 4.983 ms, LAB-ANSWERS section 1), and
 *           a game larger than 720 loses least on the 1080 canvas.
 *
 * The two native sizes always return an identity plan (ok, not fitted) whatever the mode, so a
 * change of neuron_fit never touches a native session.
 *
 * auto (PROVISIONAL), on the canvas chosen above:
 *   1. The picture does not fit the canvas at 1:1 (it is larger than 1920x1080 on a side, or
 *      neuron_fit_canvas=720 was forced): scale down. The only alternative is today's
 *      pass-through. No measurement of fitting down exists (report M1).
 *   2. It fits, and it is larger than 1280x720 on a side (so only the 1080 canvas holds it): pad.
 *      Scaling up into 1080 is what lost for Arkham City (x1.5), and nothing measured supports it
 *      for these sizes. Without this branch the threshold below would decide on the 1080 canvas
 *      too, where it was never justified: 1280x800 (49.4 %) would scale x1.35 while 1366x768
 *      (50.6 %) would pad, and 1281x721 would take Arkham's x1.5.
 *   3. It fits inside 1280x720 and covers at least kAutoPadSharePct of its canvas: pad. Arkham
 *      City at 1280x640 (89 % of the 720 canvas). Never move to the bigger canvas only to scale up.
 *   4. It fits inside 1280x720 and covers less: scale up on the same canvas. Katamari's 4:3
 *      content (33 % at 640x480; it gained at x1.5 into 720 and, with neuron_fit_canvas=1080, at
 *      x2.25 into 1080). When the factor would exceed kMaxUp, pad instead.
 */
inline Plan plan(uint32_t w, uint32_t h, int mode, int canvas) {
    Plan p;
    p.game_w = w;
    p.game_h = h;
    if (native(w, h)) {
        p.refusal = kNone;
        p.canvas_w = w;
        p.canvas_h = h;
        p.pic = {0, 0, w, h};
        return p;
    }
    if (mode != kPad && mode != kScale && mode != kAuto) { p.refusal = kDisabled; return p; }
    if (w < kMinSide || h < kMinSide) { p.refusal = kBadSize; return p; }
    if (w > kMaxSide || h > kMaxSide) { p.refusal = kTooLarge; return p; }
    if (w > kMaxAspect * h || h > kMaxAspect * w) { p.refusal = kAspect; return p; }

    const bool fits720 = w <= 1280 && h <= 720;
    const bool big = canvas == 1080 || (canvas != 720 && !fits720);
    const uint64_t cw = big ? 1920 : 1280, ch = big ? 1080 : 720;
    const bool fits = w <= cw && h <= ch;

    /* The aspect-keeping rectangle that fills one axis, rounded to the nearest pixel (half up).
     * The other axis is off by at most half a pixel, so the relative aspect error is at most
     * 0.5/(side - 0.5), side being the rounded one. */
    uint64_t sw, sh;
    if (cw * h <= ch * w) {
        sw = cw;
        sh = (2 * h * cw + w) / (2 * static_cast<uint64_t>(w));
    } else {
        sh = ch;
        sw = (2 * w * ch + h) / (2 * static_cast<uint64_t>(h));
    }
    const bool scale_ok = sw <= kMaxUp * static_cast<uint64_t>(w) && sh <= kMaxUp * static_cast<uint64_t>(h) &&
                          kMaxDown * sw >= w && kMaxDown * sh >= h && sw >= 1 && sh >= 1;

    Mode method;
    if (mode == kPad) {
        if (!fits) { p.refusal = kPadTooLarge; return p; }
        method = kPad;
    } else if (mode == kScale) {
        if (!scale_ok) { p.refusal = kScaleRange; return p; }
        method = kScale;
    } else if (!fits) {
        if (!scale_ok) { p.refusal = kScaleRange; return p; }
        method = kScale;
    } else {
        const bool small = static_cast<uint64_t>(w) * h * 100 < kAutoPadSharePct * cw * ch;
        method = (fits720 && small && scale_ok) ? kScale : kPad;
    }

    const uint64_t pw = method == kPad ? w : sw;
    const uint64_t ph = method == kPad ? h : sh;
    p.refusal = kNone;
    p.fitted = true;
    p.method = method;
    p.canvas_w = static_cast<uint32_t>(cw);
    p.canvas_h = static_cast<uint32_t>(ch);
    p.pic = {static_cast<uint32_t>((cw - pw) / 2), static_cast<uint32_t>((ch - ph) / 2),
             static_cast<uint32_t>(pw), static_cast<uint32_t>(ph)};
    return p;
}

}  // namespace nfit

#endif  // NEURON_FIT_H
