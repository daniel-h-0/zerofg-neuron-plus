#version 450
#extension GL_GOOGLE_include_directive : enable
#extension GL_EXT_control_flow_attributes : require

// Accumulator 5/8. Which phase does the picture really show? The label names the newest
// frame the game has announced, and the picture may be one or two behind it, by a number
// that changes whenever the game hitches. The label is then wrong by one of the pattern's
// own steps, and the whole scene has moved by exactly that much more than its motion of
// the last frame. A step on uneven ground does the same for a frame, so no single frame
// decides, unless next to all of the picture says so. Evidence is added up, of two kinds:
//   The tiles that agree with a phase, against those that agree with the one held. It is plain
//   in the frame of the hitch, where every other frame is right. If it was not enough, the
//   accumulated picture becomes a mixture of frames put down in different wrong places, no
//   tile agrees with anything, and that is what to doubt by.
//   In doubt the search compares with the last frame alone (BASE in jsr_acc_half.frag). One
//   tile then measures half a pixel badly, for that frame has jagged edges, but the mean of
//   them all measures it well, and it has to follow the pattern from frame to frame.
// Clouds, smoke and HUD are drawn without jitter. By this label they follow a pattern of their own,
// close to that of a slip by one frame. Such tiles say nothing (jsr_acc_solve.frag).
// Seven texels:
//   0  this label's error in source pixels, the rotation it stands for, shares for the record
//   1  the last label's error, and how far the history moves now because an older error came
//      to light: that part of the flow is not motion
//   2  evidence for each of the phases
//   3, 4  how far off the picture the search compares with was, if phase 0, 1; 2, 3 was right
//   5  usual agreement, whether to use the last frame alone (1 for doubt, 2 for an
//      inferred repeat, plus a short countdown in steps of 1/64 below .5),
//      the share at rest and the usual exact agreement. A negative
//      fourth component means too little activity to call a repeat on the next frame.
//   6  how far what carries no jitter seemed to move, against the last frame alone; zw: against the mixture
#include "jsr_acc_pc.glsl"
layout(set = 0, binding = 0) uniform sampler2D u_now;
layout(set = 0, binding = 1) uniform sampler2D u_ago;
layout(set = 0, binding = 2) uniform sampler2D u_all;
layout(set = 0, binding = 3) uniform sampler2D u_was;
layout(set = 0, binding = 4) uniform sampler2D u_fine;
layout(set = 0, binding = 5) uniform sampler2D u_pair;
layout(location = 0) out vec4 o;
const float MIX = .5;       // the last frame's share of what the search compares with, in motion
const float ENOUGH = .8;    // evidence to change the phase for, in units of the tiles that usually agree to the point,
const float MARGIN = .35;   // and by how much more than for the next best
const float FEWEST = .08;   // but of no fewer than this share: in a tumbling view hardly any do, and chance is no evidence
const float MOST = 3.;      // evidence there can be
const float RARE = .12;     // Where fewer than this share usually agree to the point (a jet that shakes in
const float WARY = 2.;      // turbulence, nothing else in sight), so much more is asked for, up to this many times
const float COOL = 1.;      // and just after a change. A true one holds; after a false one the next would follow at once
const float LAST = .9;      // of the evidence, what is left a frame later
const float HINT = .3;      // evidence that is a doubt
const float DROP = .55;     // and so it is while fewer than this agree of those that usually do
const float STILL = .15;    // output pixels a tile that stands still may seem to move
const float GAIN = .4;      // what jagged edges leave of a shift
const float WEIGH = 1.4;    // evidence for a mean shift one source pixel nearer, squared,
const float FAR = 1.5;      // but for no more than this many times the shift itself: what goes further is motion
const float AGREE = .4;     // and in full only if so many of the tiles that usually agree to the point do: a jolt
                            // of any size and direction has a mean as well
void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    vec4 was = vec4(0), sum = vec4(0), a = vec4(0), b = vec4(0), state = vec4(0);
    if (pc.st.y < 7.5) {
        was = texelFetch(u_was, ivec2(0), 0);
        sum = texelFetch(u_was, ivec2(2, 0), 0);
        a = texelFetch(u_was, ivec2(3, 0), 0); b = texelFetch(u_was, ivec2(4, 0), 0);
        state = texelFetch(u_was, ivec2(5, 0), 0);
    }
    int prior = pc.st.y > 7.5 ? 0 : (int(was.z + .5) + int(pc.st.y + .5)) & 3, t = prior, rep = 0;
    vec2 seen = pc.jit.zw - was.xy;                                        // where the last picture's samples were
    for (int i = 0; i < 4; i++) if (distance(pc.jit.xy - cur(i), seen) < .05) rep = i;    // its phase, by this label
    float usual = state.x > 0. ? state.x : .1;
    float exact = state.w != 0. ? abs(state.w) : .1;
    // With too little evidence to run a vote, suppress any inference
    // that the following picture is a repeat. Preserve the legacy path.
    bool quiet = pc.cfg.w > .5;
    bool alone = state.y > .5;                     // compared with the last frame alone
    // If phase i was right all along: how far off the last frame was put down, and so how much
    // further than the motion before it a tile's motion goes now.
    vec4 offa = vec4(old(0), old(1)) - was.xyxy, offb = vec4(old(2), old(3)) - was.xyxy, fura = offa - a, furb = offb - b;
    a = mix(a, offa, alone ? 1. : MIX); b = mix(b, offb, alone ? 1. : MIX); fura += a; furb += b;
    if (pc.st.y > .5) sum = vec4(0);               // it was counted by another label
    // A repeated picture can leave a queue several frames behind.
    // Reserve 0..16/64 after the integer flag. These steps are exact
    // in half precision, even at 2, and leave the .5 and 1.5 tests
    // intact. Discard this hint when the layer revises the labels.
    float pending = pc.st.y < .5 ? fract(state.y) : 0.;
    bool heldBack = pending > 0.;
    bool onHold = false;
    bool doubt = false;
    float rest = 0.;                               // the share of tiles that stand still
    float share = 0.;                              // tiles for the winner in per cent, and for the next best
    vec2 jump = vec2(0);
    if (pc.st.x > .5) {
        vec4 now = vec4(0), ago = vec4(0);
        float all = 0., stood = 0., asked = 0.;
        float changed = 0.;
        vec2 apart = vec2(textureSize(u_fine, 0)) / vec2(8, 5);
        vec2 went = vec2(0);                       // the tiles' mean: how much further than the motion before
        // Shares of 3600 tiles. at.y is 0: without it nothing here would depend on the pixel,
        // and the driver would run all of it once ahead of the pass, read after read.
        [[unroll]] for (int i = 0; i < 40; i++) {
            vec2 u = vec2(float(i % 8 * 2 + 1 + at.y) / 16., i < 32 ? float(i / 8 * 2 + 1) / 9. : 8.5 / 9.);
            float w = i < 32 ? 50. : 25.;                                  // tiles: 2 x 2 blocks of 5 x 5, by half
            now += w * textureLod(u_now, u, 0.); ago += w * textureLod(u_ago, u, 0.);
            vec4 c = w * textureLod(u_all, u, 0.);
            all += c.x; stood += c.y; went += c.zw;
            vec4 f = texelFetch(u_fine, ivec2((vec2(i % 8, i / 8) + .5 + .01 * at.y) * apart), 0);
            if (f.w > 4e-3) { asked++; if (dot(f.xy, f.xy) < STILL * STILL) rest++; }
        }
        if (pc.cfg.w > .5) {
            // Compare current and previous luma at scattered points in the
            // existing quarter-size pair. A regular grid can miss motion
            // between stationary bars. Equal samples alone prove little
            // on a menu, so track whether the last frame was active.
            [[unroll]] for (int i = 0; i < 40; i++) {
                vec2 offset = fract(vec2(i + 1) * vec2(.75487766, .56984029));
                vec2 point = (vec2(i % 8, i / 8) + offset + float(at.y)) * vec2(.125, .2);
                vec2 samplePair = textureLod(u_pair, point, 0.).rg;
                changed += float(samplePair.x != samplePair.y);
            }
        }
        went /= max(all, 1.); rest /= max(asked, 8.);
        now *= 2.; ago *= 2.; all *= 2.; stood *= 2.;
        if (all > 32.) {
            now[rep] *= .25;                                               // a cockpit or a menu stands still as well
            float own = max(now[prior], prior == rep ? stood : 0.), top = 0., second = 0.;
            vec4 x = max(now, ago);
            // When very few tiles usually agree on a displacement, the
            // largest of four small counts can be a poor phase detector.
            // Use the projection of the mean change onto the expected shift.
            bool continuous = pc.cfg.w > .5;
            float sparse = continuous ? 1. - smoothstep(.052, .105, exact) : 0.;
            int expected = (rep + 1) & 3;
            bool gap = continuous && prior != expected;
            vec4 previous = sum;
            float stepEvidence = 0.;
            for (int i = 0; i < 4; i++) if (i != prior) {
                float other = own, unit = max(exact, FEWEST) * all;
                for (int q = 0; q < 4; q++) if (q != i && q != prior) other = max(other, x[q]);
                vec2 p = GAIN * (cur(i) - cur(prior) - (i == 0 ? fura.xy : i == 1 ? fura.zw : i == 2 ? furb.xy : furb.zw));
                float mean = WEIGH * (min(dot(went, went), FAR * dot(p, p)) - dot(went - p, went - p));
                mean = mix(mean, 1.9 * (dot(went, p) - .26 * dot(p, p)), sparse);
                if (mean > 0.) mean *= mix(min(x[i] / (AGREE * unit), 1.), 1., .79 * sparse);
                float e = alone ? mean * mix(1., 1.72, sparse) + max(x[i] - other, 0.) / unit
                                : mix((x[i] - own) / unit, mean, .79 * sparse);
                // A gap can be in the pictures or just in their labels.
                // Favour the next picture only with direct tile support.
                // Discount a motion estimate that contradicts that vote.
                if (gap && i == expected && x[i] > own && x[i] > .073 * all) e += .54;
                if (continuous && x[i] < own && e > 0.) e *= .76;
                if (i == ((prior + 1) & 3)) stepEvidence = e;
                sum[i] = max(sum[i] * LAST + e, min(sum[i] * LAST, 0.));
                if (sum[i] > top) { second = top; top = sum[i]; t = i; } else second = max(second, sum[i]);
                doubt = doubt || sum[i] > HINT;
            }
            sum = max(sum - max(top - MOST, 0.), min(sum, 0.));                    // all alike, so that who leads still does
            float need = ENOUGH * clamp(RARE / exact, 1., WARY);
            if (continuous) {
                // A skipped label can still have a picture in the expected
                // place. In a regular sequence, require new support as well
                // as a lead carried over from the last vote. A clear match
                // to the older picture can also correct the phase at once.
                bool follows = gap && t == expected;
                float added = top - LAST * previous[t];
                bool fresh = added >= .12 && (x[t] > own || sparse > .67 || added > .85);
                bool sustained = previous[t] >= .15 && fresh;
                // A broad, unambiguous current match can decide at once.
                // Guard against a lone vote from the older frame while
                // the current one still favours the supplied label.
                bool distinct = !alone && exact > .225 && now[t] > .28 * all && now[t] > 5. * own;
                bool premature = !gap && !alone && now[t] < .04 * ago[t]
                               && now[t] < own && previous[t] <= 0.;
                // In a small moving region, require both an absolute tile
                // count and a fraction of the active tiles.
                bool clear = alone && ago[t] > max(12., .025 * all) && top - second > need;
                bool strong = distinct || clear || (!premature && ago[t] >= .06 * all && top >= 1.25 * need);
                // Weak matches can still recover from a genuine slip.
                // Require a larger margin when a pan leaves few voters.
                bool reliable = x[t] > own && x[t] > .017 * all;
                if (follows) need *= reliable ? .63 : 1.45;
                else if (gap && !reliable) t = prior;
                else if (!reliable && top < 1.12 * need) t = prior;
                else if (!sustained && !strong) t = prior;
                if (!gap && !distinct && ago[t] < .04 * all && ago[t] < .14 * x[t]) t = prior;
            }
            if (top < need || top - second < MARGIN) t = prior;
            // A flash can change most brightness probes while leaving
            // very few tiles with usable texture. Require twelve votes
            // before moving an uninterrupted label in that case. Keep
            // recovery in small moving windows independent of this test.
            if (continuous && prior == 0 && t != prior && !gap && !heldBack &&
                changed >= 20. && all < 96. && x[t] < 12.)
                t = prior;

            // When the motion fit is weak, a pan can line up with a
            // different offset for one draw. Keep weak corrections that
            // fit the older picture. Discount them if many tiles appear
            // stationary or the current vote clearly favours the label.
            // A timing gap, a recent repeat or a small moving window
            // still uses the recovery rules above.
            if (continuous && t != prior && alone && !gap && !heldBack &&
                exact < RARE && changed >= 20.) {
                bool opposed = (own > FEWEST * all && x[t] < .017 * all);
                if (x[t] < RARE * all && dot(went, went) < .90 &&
                    (now[t] > ago[t] || stood > .20 * all || opposed)) {
                    sum = vec4(0.);
                    t = prior;
                }
                // A shake across half the screen can imitate an offset
                // without any current match. A genuine initial offset
                // can look just as empty until the older vote settles.
                if (all >= 1800. && now[t] == 0. &&
                    dot(now, vec4(1.)) < .017 * all &&
                    (ago[t] < FEWEST * all || dot(went, went) < 2.)) t = prior;
            }
            bool older = t != prior && (alone || ago[t] > now[t]);          // wrong for a while: the history is off as well
            // A new label can arrive with the very same picture.
            onHold = continuous && state.w > 0. && asked >= 4.
                  && changed == 0. && now[prior] < .11 * all;
            if (continuous && !gap && !onHold && (heldBack || state.y > 1.5)) {
                int k = (prior + 1) & 3;
                int l = (prior + 2) & 3, r = (prior + 3) & 3;
                if (state.y > 1.5) {
                    // Right after a repeat, look for a fresh match to the
                    // last picture. When older samples agree too, require
                    // a wider lead over the alternative phases.
                    float other = max(now[prior], max(now[l], now[r]));
                    bool direct = now[k] > max(0.012 * all, 1.4 * other)
                               && (ago[k] < 0.1 * now[k]
                                   || now[k] > 2.0 * other);
                    if (direct) { t = k; older = false; }
                } else if (changed >= 12.) {
                    // A queue can also catch up several frames later.
                    float rivals = max(x[l], x[r]);
                    // A match to the last raw picture can follow camera
                    // motion. Require a plausible mean shift or a wide lead.
                    bool supported = !alone || ago[k] > now[k] || stepEvidence >= 1.25 * HINT;
                    if (supported &&
                        x[k] > max(.016 * all, max(own * (alone ? 0.91 : 1.6), rivals * 1.12))) {
                        t = k; older = alone || ago[k] > now[k];
                    }
                }
            }
            // A still border or a small animated window can dominate
            // the flow. Respect a real ledger gap even in this case.
            quiet = continuous && changed < 8. && !onHold;
            // Below half the probes, require a lead over the current
            // choice. Bound the 12-tile floor to 2.5 to 3.5% of all votes.
            bool uncertain = continuous && changed < 20.
                          && x[t] < max(min(.035 * all, max(12., .025 * all)), own * 1.5);
            if (uncertain && !gap) { t = prior; older = false; }
            if (quiet && !gap) { t = prior; older = false; sum = vec4(0.); doubt = false; }
            // A steady pan may cancel a projection step, giving the
            // same optical flow as a repeated picture. On the continuous
            // route use the raw luma comparison for this override.
            if ((!continuous && stood > .7 * all) || onHold) {
                t = rep; older = false;
            }
            if (t != prior) { sum = vec4(-COOL); doubt = true; }
            if (older) jump = -(t == 0 ? a.xy : t == 1 ? a.zw : t == 2 ? b.xy : b.zw);
            float says = max(now[t], ago[t]) / all;
            doubt = doubt || says < DROP * usual;
            usual = mix(usual, says, doubt ? .05 : .1);
            exact = mix(exact, min(ago[t] / all, says), doubt ? .02 : .1);   // slower: it is what a slip has to be found by
            float next = 0.;
            for (int i = 0; i < 4; i++) if (i != t) next = max(next, max(now[i], ago[i]));
            share = floor(100. * max(now[t], ago[t]) / all) + min(next / all, .99);
        }
    }
    // Renew for another 16 decisions after a repeat or one step
    // forward. A return to the submitted phase clears it immediately.
    bool advanced = heldBack && t == ((prior + 1) & 3);
    pending = onHold || advanced ? 16. / 64. : max(0., pending - 1. / 64.);
    if (t == 0) pending = 0.;
    o = at.x == 3 ? a : at.x == 4 ? b
      : at.x == 5 ? vec4(usual, (onHold ? 2. : float(doubt)) + pending, rest, quiet ? -exact : exact)
      : at.x == 6 ? vec4(pc.jit.xy - seen, pc.jit.xy - MIX * seen) - cur(t).xyxy
      : at.x == 0 ? vec4(cur(t), t, share)
      : at.x == 1 ? vec4(was.xy, jump) : sum;
}
