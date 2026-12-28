#version 450

// Accumulator 7/8. All that can be said per 2 x 2 source pixels.
// FLOW: which of a few motions explains this very spot, in output pixels, previous minus
//   current. Zero is always asked, so a held item or a display does not follow the world
//   behind it.
// BOX: what this neighbourhood has looked like lately, the range of the 4 x 4 around it, held
//   over a few frames along the motion: least and most luma; how far the two colour
//   differences go either way; and how many samples the history found there stands for, with
//   this frame's and less what does not fit, by COUNT, or 0 where nothing moves against the
//   contrast: that is drawn over the scene.
// MOVES: for how many more frames each of the four pixels counts as moving, two to a number. A
//   display is not drawn with the jitter: it repeats, but for what shines through the soft
//   edges of its letters. In a jittered picture some step of every cycle is over half a pixel
//   in any direction, which moves a slope by a quarter of its range or more; a jittered pixel
//   that never changes over a whole cycle looks the same either way. On top of that, how surely
//   the cell repeats itself with the jitter, below.
// GREEN: this cell's own pixels, for the next frame to compare with.
// BASE: the accumulated picture's luma at this size, for the next frame's motion. While it is in
//   doubt which phase the pictures show it is this frame's alone (jsr_acc_phase.frag). Beside it,
//   how far this frame has lately been off it, with its sign: ODD below.
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad for jsr_acc_quad.vert
    vec4 size;  // source w h, output w h
    vec4 jit;   // this frame's jitter in source pixels: content sits at +jit; zw: the last frame's
    vec4 st;    // x: the history is usable, z: u_four was drawn with this frame's jitter
    vec4 cfg;   // x: mode (2 split, 3 state map), w: continuous temporal filter
} pc;
layout(set = 0, binding = 0) uniform mediump sampler2D u_l0;
layout(set = 0, binding = 1) uniform mediump sampler2D u_l1;
layout(set = 0, binding = 2) uniform sampler2D u_tile;
layout(set = 0, binding = 3) uniform sampler2D u_phase;
layout(set = 0, binding = 4) uniform mediump sampler2D u_cur;
layout(set = 0, binding = 5) uniform mediump sampler2D u_box;    // these three: the last frame's
layout(set = 0, binding = 6) uniform mediump sampler2D u_moves;
layout(set = 0, binding = 7) uniform mediump sampler2D u_green;
layout(set = 0, binding = 8) uniform mediump sampler2D u_base;   // and what it accumulated
layout(set = 0, binding = 9) uniform mediump sampler2D u_four;   // the picture four frames ago
layout(location = 1) flat in vec2 move;                          // the jitter: this frame's,
layout(location = 2) flat in vec2 moved;                         // the last one's
layout(location = 0) out vec2 flow;
layout(location = 1) out mediump vec4 box;
#ifdef JSR_POST
layout(location = 2) out mediump vec4 moves;
#else
layout(location = 2) out mediump vec2 moves;
#endif
layout(location = 3) out mediump vec4 green;
layout(location = 4) out mediump vec2 base;
const float COUNT = 16.;  // samples the history may stand for: NMAX in jsr_acc.frag
const float LOSS = 1.8;   // forgetting when a fractional move resamples the history
const float SPD = .1;     // forgetting per output pixel moved
const float SAMPLE = .73; // what a frame adds, on the mean over the output pixels
const float HOLD = .65, HOLD_CALM = .8;   // of what the range was, how much is still held a frame later: in motion, and
const float WIDER = .1;   // where all around is calm; there the range is wider by this, too, for steadiness is worth more
// The misfit at which trust begins to end and has ended. At rest it is held against the range of
// the last frames: leaves that glitter from phase to phase are to be averaged. While the camera
// travels, or what is around moves, it is held against this frame's own range. What stands still
// there, a held item or a display, has to fit closely (FIT_HELD).
const vec2 FIT = vec2(.06, .24), FIT_FAST = vec2(.12, .4), FIT_HELD = vec2(.05, .15);
// For the rest that is generous, and has to be: one frame's jagged edges never fit a smooth
// picture. But a jag is off to the one side in this frame and to the other in the next, while a
// crown put down a little off its place every time, a smear, is off to the same side every time.
// So the misfit is also kept with its sign and averaged along the motion, and little of that ends
// the trust. The faster it goes the less, for errors grow with the speed, and there is less to win.
const vec2 ODD = vec2(.1, .3), ODD_FAST = vec2(.04, .12), QUICK = vec2(2, 5);   // the last: output pixels a frame
const float LATELY = .3;  // this frame's share of that average
// What is thinner than a source pixel shows another part in every phase of the jitter: an aerial seen
// from behind is dark, light, light and neither, over and over. No frame is like the average, so
// by the misfit alone the average would never be trusted and the thing would flash at a quarter of
// the frame rate. But each frame is like the one four before it. A cell that changed within the
// cycle and yet is as it was a cycle ago, but for a share of its range and the film grain (LIKE),
// repeats itself; far from it (UNLIKE) it does not. After four such frames the average is trusted
// for as far as they agree. A crown of leaves passing by does not come back four frames later.
// The last digit of a clock may: hundredths repeat every four frames at 40 a second. But a display
// carries no jitter, so its tile seems to move by the jitter's step, or by half of it where that
// step did not pay (jsr_acc_solve.frag). Grid excludes those cells (PINNED).
// The continuous filter admits a strong edge that repeats to about one code value.
const vec2 LIKE = vec2(.08, .008), UNLIKE = vec2(.4, .012);
const float SURE = 5., SUREST = 8., PINNED = .05;
const float ASK = 1.;     // output pixels squared by which a tile's motion differs enough to be asked for
vec2 half_size, uv, uw;
mediump float mid, wide;
mediump vec4 cur;
// How badly a motion explains this cell, those that touch its corners, and, at half the
// size again, what is around.
mediump float misfit(vec2 f) {
    vec2 d = f / pc.size.zw, h = 1. / half_size, u = uv + d;
    mediump vec4 e = abs(cur - vec4(textureLod(u_base, u - h, 0.).r, textureLod(u_base, u + vec2(h.x, -h.y), 0.).r,
                                    textureLod(u_base, u + vec2(-h.x, h.y), 0.).r, textureLod(u_base, u + h, 0.).r));
    return (abs(mid - textureLod(u_base, u, 0.).r) + dot(e, vec4(1)) + 2. * abs(wide - textureLod(u_l1, uw + d, 0.).g)) * (1. / 7.);
}
#ifdef JSR_POST
layout(set = 0, binding = 10) uniform sampler2D gridShift;
#endif
void main() {
    half_size = ceil(pc.size.xy * .5);
    ivec2 p = ivec2(gl_FragCoord.xy);
    mediump float mid0 = textureLod(u_l0, gl_FragCoord.xy / half_size, 0.).r;
    vec2 j = move * half_size / pc.size.xy, best = vec2(0), h = 1. / half_size;
    mediump float e = 0., count = 0., calm = 0., lost = 0., fast = 0., pinned = 1., odd = 0., over = 0.;
    // The shared-knot accumulator measures resampling loss per pixel.
    // Let nearby tiles agree over a wider range, leaving Grid unchanged.
    bool learned = pc.cfg.w > .5;
    bool known = pc.st.x > .5;
    // Phase doubt, stationary tile fraction and signed running share
    // of exact repeats (negative for a quiet scene).
    vec3 state = texelFetch(u_phase, ivec2(5, 0), 0).yzw;
    bool alone = state.x > .5;
    if (known) {
        // The motion here, between tiles, and the four it lies between.
        vec2 nt = vec2(textureSize(u_tile, 0)), t = gl_FragCoord.xy / 8. - .5, b = floor(t), w = t - b;
        vec4 X = textureGather(u_tile, (b + 1.) / nt, 0), Y = textureGather(u_tile, (b + 1.) / nt, 1);
        vec4 k = vec4((1. - w.x) * w.y, w.x * w.y, w.x * (1. - w.y), (1. - w.x) * (1. - w.y));
        uv = gl_FragCoord.xy * h;
        mid = textureLod(u_l0, uv, 0.).r;
        cur = vec4(textureLod(u_l0, uv - h, 0.).r, textureLod(u_l0, uv + vec2(h.x, -h.y), 0.).r, textureLod(u_l0, uv + vec2(-h.x, h.y), 0.).r, textureLod(u_l0, uv + h, 0.).r);
        uw = (vec2(p >> 1) + .5) * 2. * h;
        wide = textureLod(u_l1, uw, 0.).r;
        uv -= j * h; uw -= (move - moved) / pc.size.xy;            // u_l1 has the last frame as it came
        best = vec2(dot(X, k), dot(Y, k));
        vec2 around = textureLod(u_tile, (t + .5) / nt, 0.).zw;    // jsr_acc_smooth.frag
        lost = around.x;
        mediump float rest = smoothstep(.4, .6, state.y);
        fast = max(around.y, 1. - rest);
        vec4 speed = X * X + Y * Y;
        calm = clamp(1.2 - max(max(speed.x, speed.y), max(speed.z, speed.w)), 0., 1.);
        vec4 far = (X - best.x) * (X - best.x) + (Y - best.y) * (Y - best.y);
        if (max(max(far.x, far.y), max(far.z, far.w)) > (learned ? 3. : ASK)) best = w.x < .5 ? w.y < .5 ? vec2(X.w, Y.w) : vec2(X.x, Y.x) : w.y < .5 ? vec2(X.z, Y.z) : vec2(X.y, Y.y);
        vec2 back = (move - moved) * pc.size.zw / pc.size.xy;
        float step2 = max(dot(back, back), .01);
        vec2 off = best - clamp(dot(best, back) / step2, .5, 1.) * back;
        pinned = dot(off, off) / step2;
        // Where most of what is around moves, whatever stands still has to be plainly that.
        mediump float a = misfit(vec2(0)) * (1. + fast) - .001;
        // What moves is asked for its motion first. But while the camera rests, less than half a pixel
        // is as likely a glint that differs from phase to phase, and following it would never settle.
        mediump float sure = 1. - smoothstep(.5, .75, state.y) * max(1. - 4. * dot(best, best), 0.);
        e = misfit(best) * (1. - .15 * sure) - .002 * sure;
        if (a < e) { e = a; best = vec2(0); }
        // Nor is it hurried: a wire whose tile lost its way for a frame would flicker.
        rest *= max(1. - 4. * dot(best, best), 0.);
        fast *= 1. - rest; lost *= 1. - rest;
    }

    // The 4 x 4 pixels around: green by gathers, which hold (0,1) (1,1) (1,0) (0,0), and red and
    // blue by the mean of each four, for green is half of luma and most of its detail.
    mediump vec3 a = vec3(9), z = vec3(-9);
    mediump vec4 G[4];
    vec2 at = vec2(p * 2 + 1) / pc.size.xy;              // between this cell's own four
    mediump vec3 C[2] = vec3[2](textureLod(u_cur, at - 1. / pc.size.xy, 0.).rgb, textureLod(u_cur, at + 1. / pc.size.xy, 0.).rgb);
    for (int i = 0; i < 4; i++) {
        mediump vec3 c = i == 0 ? C[0] : i == 3 ? C[1] : .5 * (C[0] + C[1]);
        vec2 u = at + (vec2(i & 1, i >> 1) * 2. - 1.) / pc.size.xy;
        G[i] = textureGather(u_cur, u, 1);
        mediump float rb = .25 * (c.r + c.b), o = .5 * (c.r - c.b) + .5, lo = .5 * min(min(G[i].x, G[i].y), min(G[i].z, G[i].w)), hi = .5 * max(max(G[i].x, G[i].y), max(G[i].z, G[i].w));
        a = min(a, vec3(lo + rb, o, lo - rb + .5));
        z = max(z, vec3(hi + rb, o, hi - rb + .5));
    }
    mediump vec3 d3 = z - a;
    mediump float hold = mix(HOLD, HOLD_CALM, calm), now = d3.x;
    a.x -= WIDER * calm * d3.x; z.x += WIDER * calm * d3.x;
    mediump float range = max(d3.x, max(d3.y, d3.z));
    mediump float ext = .5 * max(d3.y, d3.z);
    mediump vec4 left = vec4(8);
    green = vec4(G[0].y, G[1].x, G[2].z, G[3].w);        // (0,0) (1,0) (0,1) (1,1)
    mediump float again = 0., drift = 0., agreement = 0.;
    mediump float trend = 0.;
    bool phaseLight = false;
    mediump float release = 0.;
    if (known) {
        mediump vec4 previous = texelFetch(u_green, p, 0);
        mediump vec4 between = green - previous;
        mediump vec2 m = floor(texelFetch(u_moves, p, 0).xy * 255. + .5), held = floor(m * (1. / 81.) + .003);
        // Ordinarily a byte holds two 0..8 motion ages and one base-3
        // digit of the repeat count. Bytes 243..254 imply two eights
        // plus one of four short-lived trends (-2, -1, +1, +2).
        mediump float priorTrend = 0.;
        if (m.x > 242.5) {
            mediump float flag = floor((m.x - 243.) * (1. / 3.) + .01);
            held.x = m.x - 243. - 3. * flag;
            m.x = 80. + 81. * held.x;
            priorTrend = flag >= 1.5 ? flag - 1. : flag - 2.;
        }
        m -= 81. * held;
        mediump vec2 hi = floor(m * (1. / 9.) + .01);
        mediump vec4 moving = vec4(m - 9. * hi, hi);
        if (max(max(moving.x, moving.y), max(moving.z, moving.w)) > 4.5) {     // within the last four frames
            mediump float d = 0., span = now;
            bool repeated = false, reversal = false;
            again = max(held.x + 3. * held.y - 1., 0.);
            if (pc.st.z > .5) {                          // or else a frame was dropped: as before, for a while
                mediump vec4 was = texelFetch(u_box, p, 0);
                span = max(now, was.y - was.x);
                // The four pixels, and what touches them at two corners: a leg swinging by may have one cell alike by chance.
                mediump vec4 delta = green - textureGather(u_four, at, 1).wzxy;
                d = dot(abs(delta), vec4(.25));
                mediump vec3 before0 = textureLod(u_four, at - 1. / pc.size.xy, 0.).rgb;
                mediump vec3 before1 = textureLod(u_four, at + 1. / pc.size.xy, 0.).rgb;
                d = max(d, .5 * (abs(dot(G[0], vec4(.25)) - before0.g) +
                                 abs(dot(G[3], vec4(.25)) - before1.g)));
                // A patch can repeat while its tile moves. Require a nearly
                // exact repeat unless a strong edge makes rounding visible.
                repeated = learned && ((d < .0002 && span > .012) || (d < .004 && span > .15));
                // Lighting tied to a projection can change every draw but
                // repeat one cycle later. Require the change within this
                // cell to have a consistent sign and exceed both local
                // contrast and the error against the same phase. Check
                // colour too, since a moving object can have constant green.
                if (learned && state.x < 1.5) {
                    mediump vec3 dc = max(abs(C[0] - before0), abs(C[1] - before1));
                    mediump float colour = max(dc.x, max(dc.y, dc.z));
                    mediump float swing = abs(dot(between, vec4(.25)));
                    mediump float magnitude = dot(abs(between), vec4(.25));
                    bool local = !alone && colour < .020 && d < .008 &&
                        dot(best, best) < .42 && calm > .52 &&
                        swing > max(max(.012, .58 * magnitude), max(2.6 * d, .45 * now));
                    bool uniformShift = colour < .025 && d < .011 &&
                        swing > max(max(.024, .84 * magnitude), max(3. * d, 1.5 * now));
                    // A real light beating against the projection cycle
                    // can pass the repeat test. Check the signed change
                    // since this phase last appeared. Require the four
                    // pixels and both corner averages to move together
                    // within about one code level. Keep a sign for two
                    // draws. A slow ramp has no abrupt sign reversal.
                    mediump float direction = sign(dot(delta, vec4(.25)));
                    mediump vec4 shift = direction * delta;
                    mediump vec2 corners = direction * vec2(C[0].g - before0.g, C[1].g - before1.g);
                    mediump float smallest = min(min(shift.x, shift.y), min(shift.z, shift.w));
                    mediump float largest = max(max(shift.x, shift.y), max(shift.z, shift.w));
                    mediump float low = min(corners.x, corners.y), high = max(corners.x, corners.y);
                    if (colour < .025 && d < .013 && swing > max(.010, .58 * now) &&
                        low > .002 && smallest > .001 && max(high, largest) - min(low, smallest) < .005)
                        trend = 2. * direction;
                    else if (abs(priorTrend) > 1.5)
                        trend = sign(priorTrend);
                    reversal = trend * priorTrend < 0.;
                    phaseLight = (local || uniformShift) && !reversal;

                    // A highlight can repeat within a code or two while
                    // the motion solver follows its change in brightness.
                    // Subtract the expected effect of jitter on the mean
                    // ramp of both draws. Require contrast, a firm phase
                    // and stationary evidence outside the cell too. A
                    // moving camera can also give small local errors.
                    mediump vec4 gpair = green - .5 * between;
                    mediump vec2 grad = .5 * vec2(dot(gpair, vec4(-1., 1., -1., 1.)),
                                                  dot(gpair, vec4(-1., -1., 1., 1.)));
                    mediump float glint = abs(dot(between, vec4(.25)) + dot(grad, move - moved));
                    // A thin stroke with high contrast can give a large
                    // gradient residual even when it barely changes.
                    // Bound all three colour ranges and require a real
                    // change in green relative to that range.
                    repeated = repeated || phaseLight ||
                        (colour < .012 && d < .006 && now > .020 && range < .17 &&
                         magnitude > .096 * range && state.z > .25 && state.y > .06 &&
                         !alone && glint > 2. * d);
                }
                // A point can leave a bright trail when either the
                // preceding sample or the corresponding phase of the
                // last cycle saw it. Require a flat footprint now and
                // a change since that phase. A stationary point missed
                // by the current projection alone should retain history.
                mediump float prior = max(max(previous.x, previous.y), max(previous.z, previous.w))
                                    - min(min(previous.x, previous.y), min(previous.z, previous.w));
                mediump float spread = max(max(delta.x, delta.y), max(delta.z, delta.w))
                                     - min(min(delta.x, delta.y), min(delta.z, delta.w));
                release = smoothstep(.022, .050, max(prior, spread) - 1.1 * now)
                        * smoothstep(.002, .008, d) * (1. - smoothstep(.012, .036, now));
                drift = smoothstep(.001 + .018 * span, .01 + .09 * span, d);
                // A noisy repeat can still offer useful samples. A moving
                // foreground or a missing same-phase comparison cannot.
                agreement = 1. - smoothstep(.028 + .17 * span, .05 + .6 * span, d);
                if (reversal) again = 0.;
                else if (repeated) again = min(again + 2., SUREST);
                else if (pinned < PINNED || d > UNLIKE.x * span + UNLIKE.y) again = 0.;
                else if (d < LIKE.x * span + LIKE.y) again = min(again + 2., SUREST);
            }
            // Only where all around stands still, or where this says far more than any motion does: what
            // creeps by less than half a pixel would smear at its edges.
            if (again > SURE - .5 && (dot(best, best) < .01 || pc.st.z > .5 && (repeated || d < .5 * e))) {
                best = vec2(0); lost = 0.;
                if (learned && span > .10) fast = 0.;
                e = min(e, max(d - LIKE.x * span - LIKE.y, 0.));
            }
        }
        vec2 w = (vec2(p * 2 + 1) - move + best * pc.size.xy / pc.size.zw + moved) * .5;
        mediump vec2 there = textureLod(u_base, uv + best / pc.size.zw, 0.).rg;
        over = mid0 - there.r;                                  // what enters the picture is simply as it is now
        if (all(greaterThan(w, vec2(0))) && all(lessThan(w, half_size))) {
            mediump vec4 was = texelFetch(u_box, ivec2(w), 0);
            a.x = min(a.x, mix(a.x, was.x, hold));
            z.x = max(z.x, mix(z.x, was.y, hold));
            ext = max(ext, was.z * hold);
            odd = mix(there.g, (mid - there.r) / (now + .03), LATELY);
            bool stays = dot(best, best) < .01;
            mediump vec2 fit = mix(FIT, stays ? FIT_HELD : FIT_FAST, fast);
            // The continuous filter also sees per-pixel disagreement. Give
            // it some history to work with even in a fast pan.
            float speed = smoothstep(QUICK.x, QUICK.y, length(best));
            mediump vec2 kept = learned ? mix(vec2(.16, .38), vec2(.10, .27), speed) : mix(ODD, ODD_FAST, speed);
            count = (1. - lost) * max(was.w * COUNT, SAMPLE) * (1. - smoothstep(fit.x, fit.y, e / mix(z.x - a.x + .03, now + .008, fast)))
                    * (stays ? 1. : 1. - fast * smoothstep(kept.x, kept.y, abs(odd)));
            vec2 f = fract(best);                                                  // the same for every pixel of the cell
            count /= 1. + (LOSS * dot(f, 1. - f) + (learned ? .065 : SPD) * length(best)) * count;    // each resampling costs detail
        }
        if (learned) {
            // A near-zero estimate on a moving surface can be a missed
            // match. Reuse more history only when the same phase repeats
            // and most of the picture is stationary.
            // Only after repeated matches have already stopped the local
            // motion estimate. Acting on a single match leaves trails.
            if (phaseLight && again >= SURE) count = max(count, 4.6);
            mediump float speed2 = dot(best, best);
            mediump float risk = (1. - smoothstep(.24, .67, state.y)) * drift * (1. - smoothstep(0., .036, speed2));
            count = mix(count, min(count, .4), risk * (1. - smoothstep(0., 6., again)));
            mediump float repeatTrust = smoothstep(.49, .72, state.y) * (1. - drift) * smoothstep(1., 6., again);
            if (pc.st.z > .5 && !alone && speed2 < .001) {
                count = max(count, 4.9 * repeatTrust);
                // As a camera settles, require agreement at this cell as
                // well as low motion in the surrounding tiles and scene.
                // Keep the area products at full precision.
                highp float quiet = smoothstep(.52, .86, state.y)
                                  * smoothstep(.095, .54, pc.size.x * pc.size.y / (pc.size.z * pc.size.w));
                count = mix(count, max(count, 5.), .47 * quiet * (1. - .83 * drift) * max(.23, calm) * agreement);
            }
            // Limit this to a nearly stationary estimate. A translating
            // edge can leave a flat cell behind on every draw.
            count *= 1. - release * (1. - smoothstep(.012, .30, speed2));
        }
        mediump vec4 d = abs(between);
        left = mix(max(moving - 1., 0.), vec4(8), greaterThanEqual(d, vec4(max(3. / 255., .25 * range))));
    }
    mediump float recent = max(max(left.x, left.y), max(left.z, left.w));
    bool still = recent < 1.5;
    if (learned && recent < 6.5) {
        // At a HUD edge a changing background can touch one or two
        // pixels. Require the stable pixels themselves to span the edge.
        mediump vec4 mask = 1. - step(vec4(2.5), left);
        mediump vec4 marked = green * mask;
        mediump float highEdge = max(max(marked.x, marked.y), max(marked.z, marked.w));
        marked += 1. - mask;
        mediump float lowEdge = min(min(marked.x, marked.y), min(marked.z, marked.w));
        still = still || highEdge - lowEdge > max(.10, .60 * range);
    }
    // The edge of a letter can leave just one stable pixel in this
    // cell. Look for the rest of its stroke in an adjacent cell that
    // was itself stationary. Only do this as the camera travels and
    // the patch does not repeat with the jitter. Otherwise the phase
    // changes on fine lines in the scene can look like a moving HUD.
    if (learned && known && state.y < .30 && again < 3.5 && !still && range > .045 &&
            min(min(left.x, left.y), min(left.z, left.w)) < 3.5) {
        mediump float edge = 0.;
        const ivec2 offsets[4] = ivec2[4](ivec2(1, 0), ivec2(0, 1), ivec2(-1, 0), ivec2(0, -1));
        for (int i = 0; i < 4; i++) {
            ivec2 cell = clamp(p + offsets[i], ivec2(0), ivec2(half_size) - 1);
            if (texelFetch(u_box, cell, 0).w == 0.) {
                mediump vec4 g = texelFetch(u_green, cell, 0);
                mediump float hi = max(max(g.x, g.y), max(g.z, g.w));
                mediump float lo = min(min(g.x, g.y), min(g.z, g.w));
                edge = max(edge, hi - lo);
            }
        }
        if (edge > max(.12, .5 * range)) still = true;
    }
    // A fine world edge can repeatedly change with the phase even
    // at rest. A truly stationary overlay never earns this repeat count.
    if (learned && !alone && pc.st.z > .5 && again > 5.5 && drift < .01 && state.y > .72 && dot(best, best) < .001)
        still = false;
#ifdef JSR_POST
    // The grid is valid only after the current screen vote. Preserve
    // stillness and the existing count and overlay decisions.
    if (pc.cfg.z > .5 && dot(best, best) > .12)
        best += textureLod(gridShift, gl_FragCoord.xy * (.5 / vec2(textureSize(gridShift, 0))), 0.).yz;
#endif
    flow = best;
    box = vec4(a.x, z.x, ext, still ? 0. : min(count + SAMPLE, COUNT) * (1. / COUNT));
    mediump float three = floor(again * (1. / 3.) + .01);
#ifdef JSR_POST
    moves.xy = (left.xy + 9. * left.zw + 81. * vec2(again - 3. * three, three)) * (1. / 255.);
#else
    moves = (left.xy + 9. * left.zw + 81. * vec2(again - 3. * three, three)) * (1. / 255.);
#endif
    // Only use the spare codes if the decoded ages will be exact.
    if (trend != 0. && min(left.x, left.z) > 7.5) {
        mediump float flag = trend > 0. ? trend + 1. : trend + 2.;
        moves.x = (243. + 3. * flag + (again - 3. * three)) * (1. / 255.);
    }
#ifdef JSR_POST
    // Compare the same projection four frames apart. Do not turn grain
    // into a motion cue, or a stable weak line into an overlay.
    moves.zw = vec2(0.);
    if (learned && known && !alone && pc.st.z > .5 && state.y >= 0.23) {
        vec4 delta = abs(green - textureGather(u_four, at, 1).wzxy);
        vec3 c0 = abs(C[0] - textureLod(u_four, at - 1. / pc.size.xy, 0.).rgb);
        vec3 c1 = abs(C[1] - textureLod(u_four, at + 1. / pc.size.xy, 0.).rgb);
        vec3 diff = max(c0, c1);
        float largest = max(max(delta.x, delta.y), max(delta.z, delta.w));
        float colour = max(diff.r, max(diff.g, diff.b));
        vec2 guard = round(texelFetch(u_moves, p, 0).zw * 255.);
        vec4 step1 = abs(green - texelFetch(u_green, p, 0));
        float varies = max(max(step1.x, step1.y), max(step1.z, step1.w));
        float age = (largest < 0.00075 && colour < 0.0015) ? min(guard.x + 1., 15.) : 0.;
        float activeAge = varies > 0.35 / 255. ? 4.0 : max(0., guard.y - 1.);
        moves.zw = vec2(age, activeAge) / 255.;
    }
#endif
    vec2 u = gl_FragCoord.xy * h;
    base = vec2(alone || !known ? textureLod(u_l0, (gl_FragCoord.xy + j) * h, 0.).r : mid0, odd);
    if (known && !still && !alone) {
        vec2 x = u + best / pc.size.zw, f = fract(x * half_size - .5); f -= f * f;
        mediump float B = textureLod(u_base, x, 0.).r;
        B += .5 * (f.x + f.y) * (B - .25 * (textureLod(u_base, x - h, 0.).r + textureLod(u_base, x + h, 0.).r + textureLod(u_base, x + vec2(h.x, -h.y), 0.).r + textureLod(u_base, x + vec2(-h.x, h.y), 0.).r));
        base.r = clamp(B + over * SAMPLE / (count + SAMPLE), a.x, z.x);
    }
}
