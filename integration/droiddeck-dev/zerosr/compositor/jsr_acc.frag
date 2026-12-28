#version 450
#extension GL_GOOGLE_include_directive : enable

// Accumulator 8/8. One recursive picture at the output size. Each frame adds its samples
// where its jitter put them; how many samples a pixel stands for is counted per 2 x 2 source
// pixels. Whatever lowers trust lowers the count, and a low count shows the spatial answer of
// this frame alone: that is all there is after a cut, or where motion fails.
//
// This is the only pass at the output size. The continuous route can take seven extra
// samples on settled surfaces or three to check a suspected overlay.
// What can be said per 2 x 2 source pixels
// is said by jsr_acc_half.frag, and what is linear in the place by jsr_acc_quad.vert; and
// detail is a matter of luma. The history is kept as luma and two colour differences, as the
// ranges are, with the bend of its luma: what its bilinear reads lose of it.
//
// JSR_SHOW adds two debug views. JSR_ANY combines the continuous model's
// correction (zsr_cell.glsl) with one reprojected history sample. The learned
// filter is the same for GPU and NPU corrections.
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad
    vec4 size;  // source w h, output w h
    vec4 jit;   // this frame's jitter in source pixels: content sits at +jit
    vec4 st;    // x: grid side, yz: what the network's bytes are worth: y b + z, w: sharpness
    vec4 cfg;   // x: mode (2 split, 3 state map), w: complete phase cycle
#ifdef JSR_ANY
    vec4 er[3]; // xy: preceding three jitter offsets, newest first
#endif
} pc;
layout(set = 0, binding = 0) uniform mediump sampler2D u_cur;
layout(set = 0, binding = 1) uniform sampler2D u_hist;
layout(set = 0, binding = 4) uniform sampler2D u_flow;          // these two at half size: jsr_acc_half.frag
layout(set = 0, binding = 5) uniform mediump sampler2D u_box;
layout(set = 0, binding = 6) uniform mediump sampler2D u_res;
layout(location = 0) in vec2 uv;             // 0 to 1
layout(location = 1) flat in vec2 move;      // from where a picture without jitter has it to where this frame does, in source pixels
layout(location = 3) in vec2 src;            // the place in this frame, in pixels from the middle of the first
layout(location = 4) in float noise;
layout(location = 0) out mediump vec4 col;   // the picture shown
layout(location = 1) out mediump vec4 keep;
const float SPAN = .5, GAIN = 2.25;
const float W0 = .5, W0_FAST = .9;   // weight of a frame while its spatial answer stands in: as good in every phase. The
                                     // second where the picture moves: there the history loses by each resampling, and holds fewer frames
const float TRAVEL = .5;  // sharpening for what each resampling of a moving picture softens, on top of the caller's
const float NMAX = 16.;   // samples the history may stand for
const float SAMPLE = .73; // jsr_acc_half.frag
const float NONE = SAMPLE + .032;     // no history: this frame alone, and half a step of the eight bits it comes in
const float ZERO = 128. / 255.;       // what the eight bits hold for none, exactly: a grey stays one
const float CALM = .15;   // share of a plain average: without it a still picture grows sharper than the scene for ever
#ifdef JSR_ANY
#include "zsr_cell.glsl"
#include "zsr_temporal_weights.glsl"
#include "zsr_placement.glsl"
#endif
#ifdef JSR_HTP_CELLS
layout(set = 1, binding = 0) uniform mediump samplerBuffer u_cells;
// The NPU's output order (jitter_sr.frag, cell_index).
uint cell_index(ivec2 op) {
    uvec2 p = uvec2(op);
    if (pc.st.x < 3.5) { uvec2 c = (p * 1366u) >> 12u; return c.y * 5751u + c.x * 6u + p.y * 3u + p.x; }
    return (p.y >> 2u) * 7664u + (p.x >> 2u) * 12u + p.y * 4u + p.x;
}
#endif

#ifdef JSR_ANY
layout(set = 0, binding = 7) uniform mediump sampler2D prior1;
layout(set = 0, binding = 8) uniform mediump sampler2D prior2;
layout(set = 0, binding = 9) uniform mediump sampler2D prior3;

// Choose one sharpened sample per phase. The ratio of the two weights
// on each axis gives its subpixel location. Their sum gives the phase
// weight, so a phase very close to a real sample has more influence.
// At small output footprints prefer the fourth power for a tighter fit.
mediump vec4 placed(mediump sampler2D p, vec2 x, vec2 inv, float width) {
    vec2 f = fract(x);
    vec4 d = vec4(f, 1. - f);
    vec4 pair = mix(d * d * d * d, d * d, width);
    vec2 r = pair.xy + pair.zw;
    vec2 u = (floor(x) + .5 + pair.xy / r) * inv;
    // Keep the unweighted colour too. A phase may be brighter
    // everywhere on a surface, regardless of which sample is closest.
    return vec4(textureLod(p, u, 0.).rgb, r.x * r.y);
}
#endif

#ifdef JSR_POST
#include "jsr_post.glsl"
#endif
void main() {
    vec2 kc = 1. / pc.size.xy, kh = 1. / pc.size.zw;
    ivec2 cell = ivec2(src * .5 + .25);
    vec2 F = texelFetch(u_flow, cell, 0).xy;
    mediump vec4 B = texelFetch(u_box, cell, 0);
#ifdef JSR_SHOW
    if (pc.cfg.x < 2.5 && uv.x < .5) B.w = min(B.w, SAMPLE / NMAX);
#endif
    // No samples: nothing here moves against the local contrast, so this is drawn over the scene
    // and not jittered. This frame is already right in place.
#ifdef JSR_POST
    // Reject movement of content fixed in screen space. An edge that
    // repeats at the same projection can instead be stable world detail.
    float absent = texelFetch(fit, ivec2(3, 1), 0).x;
    vec2 guard = round(texelFetch(u_moves, cell, 0).zw * 255.);
    float calm = pc.cfg.w > .5 && guard.x >= 4. && distance(move, pc.jit.xy) < .05 ? 1. : 0.;
    mediump float pin = 0.;
    float world = 0.;
    if (pc.cfg.w > .5 && distance(move, pc.jit.xy) < .05) {
        vec2 query = (src + .5) * (.25 / vec2(textureSize(u_screen, 0)));
        vec4 evidence = textureLod(u_screen, query, 0.);

        vec4 ask = textureGather(u_screen, query, 0);
        float peak = max(max(ask.x, ask.y), max(ask.z, ask.w));
        float runner = max(max(min(ask.x, ask.y), min(ask.z, ask.w)), min(max(ask.x, ask.y), max(ask.z, ask.w)));
        float centered = evidence.x;
        float vote = max(centered, min(peak - 1., runner + 1.4));
        pin = smoothstep(1.5, 3.7, vote);
        world = 1. - smoothstep(-.1, 2.45, vote);
        pin *= 1. - calm;

        B.w *= 1. - pin;
    }
    // Strong evidence for a centred source. Discard history here, too,
    // so a change in assistance cannot bring shifted text back.
    if (absent > .5) {
        B.w = 0.;
        F = vec2(0.);
        pin = 0.;
        calm = 0.;
        world = 0.;
    }
    vec2 s = src + (B.w > 0. ? (1. - pin) * move : vec2(0)), us = s * kc + .5 * kc, uh = uv + F * kh;

    // Evaluate the wire estimate here, while s and B are live. Only the
    // resulting scalar needs to survive the moving reconstruction.
    float wire = 0.;
    if (pc.cfg.w > .5 && B.w > 0. && pin < .25 && distance(move, pc.jit.xy) < .05)
        wire = world * (1. - pin) * post_wire(kc, s, B.z);
#else
    vec2 s = src + (B.w > 0. ? move : vec2(0)), us = s * kc + .5 * kc, uh = uv + F * kh;
#endif

    // With q = f(1 - f), a bilinear value plus q times its excess over the mean of its two
    // neighbours, for each axis, is Catmull-Rom. The colour of this frame bends as its green does.
    mediump vec3 c = texture(u_cur, us).rgb;
#ifdef JSR_ANY
    mediump vec3 left = texture(u_cur, us - vec2(kc.x, 0)).rgb;
    mediump vec3 right = texture(u_cur, us + vec2(kc.x, 0)).rgb;
    mediump vec3 up = texture(u_cur, us - vec2(0, kc.y)).rgb;
    mediump vec3 down = texture(u_cur, us + vec2(0, kc.y)).rgb;
#else
    mediump float g1 = texture(u_cur, us - vec2(kc.x, 0)).g, g2 = texture(u_cur, us + vec2(kc.x, 0)).g;
    mediump float g3 = texture(u_cur, us - vec2(0, kc.y)).g, g4 = texture(u_cur, us + vec2(0, kc.y)).g;
#endif
    vec4 M4 = texture(u_hist, uh);
    float M = M4.x;
    mediump float was = (M4.w - ZERO) * SPAN;
    mediump vec2 tint = M4.yz - ZERO;
#ifdef JSR_HTP_CELLS
    mediump float res = texelFetch(u_cells, int(cell_index(clamp(ivec2((s + .5) * (pc.size.zw * kc)), ivec2(0), ivec2(pc.size.zw) - 1)))).r;
#elif defined(JSR_ANY)
    // The indirect fallback draw sets st.y to zero if a reply was late.
    mediump float res = zsr_correction(s, pc.size.xy) * pc.st.y;
#else
    mediump float res = texture(u_res, us).r;
#endif
    mediump vec2 fs = fract(s), qs = fs - fs * fs, fh = fract(F), qh = fh - fh * fh, near = min(fs, 1. - fs);

    // ZeroSR's spatial answer: that, within the range of what it was made from, and what the
    // network adds to it, which is no help where a pixel stands alone.
    mediump float half_rb = .25 * (c.r + c.b), half_g = .5 * c.g;
    mediump vec3 now = vec3(half_g + half_rb, .5 * (c.r - c.b), half_g - half_rb);
#ifdef JSR_ANY
    // The continuous network predicts a luma correction to the RGB
    // base in zsr_out.frag. The history stores that base in YCoCg.
    mediump vec3 dx = c - .5 * (left + right), dy = c - .5 * (up + down);
    mediump vec3 bent = clamp(c + qs.x * dx + qs.y * dy,
                              min(c, min(min(left, right), min(up, down))),
                              max(c, max(max(left, right), max(up, down)))) - c;
    const vec3 ycc = vec3(.25, .5, .25);
    mediump float bend = dot(bent, ycc), lap = .5 * dot(dx + dy, ycc);
    mediump float cnt = max(B.w * NMAX - NONE, 0.);
    mediump float trust = cnt / (cnt + .75);
    mediump float range = B.y - B.x;
    mediump vec4 guide = zsr_colour(left - c, right - c, up - c, down - c);
    // On quiet surfaces, sharpening each noisy observation creates
    // texture and shimmer. Let either the local range or an edge at
    // this exact pixel protect detail. Use the same test on both routes.
    mediump float detail = max(smoothstep(.023, .06, range + .4 * abs(res)),
                               smoothstep(.18, .75, guide.w + 2. * abs(res)));

    mediump float norm = 1. / (range + .045);
    mediump float f2 = min(dot(F, F), 90.);
    // The offset controls how much curvature the bilinear history
    // read loses. The history keeps its own curvature in alpha.
    mediump float warp = qh.x + qh.y;
    mediump float hp = warp * was;
    mediump float d = M + hp;
    mediump vec2 dc = abs(tint - now.yz);
    mediump float cut = abs(d - clamp(d, B.x, B.y));
    mediump vec2 uvbreak = max(dc - B.z, 0.);
    // Motion that left the picture, a cut, or a large colour change
    // must be able to suppress the history regardless of the network.
    mediump float support = min(4. * cnt, 1.) * clamp(1.12 - 5.5 * cut - 3.85 * (uvbreak.x + uvbreak.y), 0., 1.);
    mediump float area = (pc.size.x / pc.size.z) * (pc.size.y / pc.size.w);
    // Restore small corrections when there are too few independent
    // samples to average during motion or close to native resolution.
    detail = mix(max(detail, smoothstep(1., 4., f2)), 1., smoothstep(.42, .67, area));
    res *= detail;

    // Trained over 12-step sequences from both routes. The four
    // outputs steer the history weight, base, spatial correction and
    // resampling compensation. When the match fails, zero every input
    // from the old image. The spatial gains can still use this frame.
    mediump float validNorm = support * norm;

    // Spatial edge and phase cues come from the same five samples
    // as the base filter. Drift measures motion across the edge.
    mediump vec2 gradient = .5 * vec2(dot(right - left, ycc), dot(down - up, ycc));
    mediump float edge = dot(abs(gradient), vec2(norm));
    mediump float bias = abs(dot(gradient, fs - .5)) * norm;
    mediump float asym = abs(dot(dx - dy, ycc)) * norm;
    mediump float drift = abs(dot(gradient, F)) * norm;
    // Keep the two slope components in a single register while the
    // learned filter runs. The test below changes the display only.
    uint rampSlope = packHalf2x16(gradient);
    mediump float curvature = zsr_curvature(dx, dy);
    mediump float rampGain = smoothstep(.047, .057, guide.w)
                           * (1. - smoothstep(.235, .37, 255. * curvature));

    // Compare history to local curvature, to the current correction
    // relative to its size, and to the estimates before resampling.
    mediump vec4 adjust;
    mediump vec4 z = zsr_gates(
        vec4(trust, min(f2 * 3., 1.), min(f2 * .012, 1.), warp * 2.),
        vec4(area, (qs.x + qs.y) * 2., dot(near, near) * 2., range * 2.),
        min(abs(vec4(d - now.x, d - now.x - bend - res, d - now.x - bend, res))
            * vec4(validNorm, validNorm, validNorm, norm), 2.),
        min(abs(vec4(lap, bend, was, dc.x + dc.y)) * vec4(norm, norm, validNorm, validNorm), 2.),
        min(vec4(edge, bias, asym, drift), 2.),
        min(vec4(abs(was - 2.25 * area * lap) * validNorm,
                 abs(d - now.x - bend - res) * support / (.008 + .10 * range + .36 * abs(lap) + abs(bend + res)),
                 abs(d - now.x - was) * validNorm, abs(M - now.x - bend - res) * validNorm), 2.), adjust);
    z *= detail;
    adjust *= detail;
    mediump float a = clamp(.09 + trust * .66 + z.x * .20, 0., .845) * support;
    mediump float b = now.x + bend * clamp(1. + z.y * .38, .12, 1.72)
                            + res * clamp(1. + z.z * .35, .1, 1.7);
    b -= (1. - detail) * (.35 * bend);
    b = clamp(b, min(B.x, now.x) - .026, max(B.y, now.x) + .026);
    float prev = clamp(M + hp + was * clamp(z.w * .24, -.25, .7), B.x, B.y);

    // Once a fixed surface has several consistent observations, integrate
    // the placed samples with a bounded gain. Re-sharpening a settled
    // history here would amplify noise every time the phase repeats.
    mediump float still = clamp((cnt - 1.35) * .6, 0., 1.) * max(1. - 12. * f2, 0.) * support;
    mediump float w = 1. - 1.26 * dot(near, near);
    mediump float update = (w / (w + cnt)) * (1. - .78 * clamp((cnt - 2.) / 6., 0., 1.));
    mediump float fixedLuma = now.x + .82 * was * (qs.x + qs.y) / max(.125, area) + .17 * (bend + res);
    a = mix(a, 1. - update, still);
    prev = mix(prev, M, float(still));
    b = mix(b, fixedLuma, still);
    // Sharpen only the displayed value. Feeding it back would also
    // make the slider alter what the next frame learns from history.
    float luma = mix(b, prev, float(a));
    mediump vec2 hue = now.yz + clamp(tint - now.yz, -B.z, B.z) * a;
    // Only a supported, moving estimate may change the curvature stored
    // for future interpolation. Keep the original scale at rest and on cuts.
    mediump float available = (1. - still) * support;
    mediump float gain = GAIN + clamp(.58 * adjust.w, -1.15, 1.25) * available;
    mediump float curve = mix(gain * lap * area, was, a);
    mediump vec3 shown = vec3(luma + pc.st.w * 2. * a * was * (1. - .91 * area * still), hue);

#ifdef JSR_POST
    // History is already complete. Round it before the display-only work
    // to avoid keeping luma, hue, curve and noise live through both fits.
    vec4 next = vec4(luma, hue + ZERO, curve / SPAN + ZERO);
    vec4 written = floor(next * 255. + fract(noise)) * (1. / 255.);
    keep = written;
#endif

    // Blend the current spatial result directly into the display. Do not
    // feed these three adjustments back into the history.
    available *= detail;
    mediump float direct = clamp(.22 + .22 * adjust.x, -.15, .93) * available;
    mediump float edgeGain = clamp(.16 * adjust.y, -.4, .48) * was
                            + clamp(.16 * adjust.z, -.44, .52) * lap * area;
    shown.x = mix(shown.x, now.x + bend + res, direct) + available * clamp(edgeGain, -.035, .035);
    shown.yz = mix(shown.yz, now.yz, max(direct, 0.));

    // The spatial model predicts brightness. Reconstruct colour from
    // the same edge using the part of the display estimate that is
    // missing from the current frame. Account for the chroma already
    // carried by history. With a weak match, use some of the current
    // cubic colour instead. Leave the saved tint untouched.
    const mediump vec3 greenAxis = vec3(-.25, .5, -.25);
    mediump vec2 along = vec2(.5 * (guide.r - guide.b), dot(guide.rgb, greenAxis));
    mediump float confidence = min(1., 3.8 * (abs(along.x) + abs(along.y)));
    mediump float wc = .52 * (1. - a);
    mediump vec2 cubic = wc * vec2(.5 * (bent.r - bent.b), dot(bent, greenAxis));
    mediump vec2 guided = (shown.x - now.x - wc * bend) * along + guide.w * (cubic - (shown.yz - now.yz));
    // Near greys, a neighbouring patch of colour is weak evidence for
    // changing this pixel. Keep most of the neutral reconstruction.
    mediump float saturation = min(1., 7. * (abs(now.y) + abs(now.z)) + .18);
    mediump vec2 amount = saturation * .97 * clamp(mix(cubic, guided, confidence), -.05, .05);
    shown.yz += amount;
    // A small amount of the original low pass on quiet pixels only.
    shown.x -= .1 * (1. - detail) * lap;
    // Compensate 60% of the Rec. 709 brightness shift caused
    // by adding colour at fixed YCoCg brightness.
    shown.x -= .60 * dot(amount, vec2(.1404, .4304));

#ifdef JSR_POST
    // A zero sample count can coexist with high flow. Fit a shallow
    // ramp independently of the motion decision. Applying the result
    // later preserves both the overlay and the display-only correction.
    bool ramp = B.w == 0. && rampGain > 0.;
    mediump float rampWeight = 0.;
    vec3 rampTarget = vec3(0.);
    float rampTrust = 0.;
    if (pc.cfg.w > .5 && ramp && distance(move, pc.jit.xy) < .05) {
        vec2 s1 = src;
        vec2 s2 = src;
        vec2 s3 = src;
        mediump vec3 q1 = textureLod(prior1, (s1 + .5) * kc, 0.).rgb;
        mediump vec3 q2 = textureLod(prior2, (s2 + .5) * kc, 0.).rgb;
        mediump vec3 q3 = textureLod(prior3, (s3 + .5) * kc, 0.).rgb;
#include "jsr_acc_ramp.glsl"
        rampWeight = rampGain;
        rampTarget = estimate;
        rampTrust = confidence;
    }

    // Reproject the source colours independently of the recursive
    // estimate. Keep raw samples local to the moving branch.
    if (pc.cfg.w > .5 && world > .001 && calm < .5 && f2 > 0.25) {
        vec2 rsz = pc.size.xy / pc.size.zw;
        vec2 v0 = F * rsz;
        vec2 old = textureLod(u_lastflow, uv + F * kh, 0.).xy;
        vec2 v1 = old * rsz;
        float mismatch = length(v1 - v0);
        float stable = 1. - smoothstep(.24, 1.75, mismatch);
        vec2 p0 = src + move;
        vec2 p1 = src + v0 + pc.er[0].xy;
        vec2 p2 = src + v0 + v1 + pc.er[1].xy;
        vec2 p3 = src + v0 + 2. * v1 + pc.er[2].xy;
        vec3 q0 = textureLod(u_cur, (p0 + .5) * kc, 0.).rgb;
        vec3 q1 = textureLod(prior1, (p1 + .5) * kc, 0.).rgb;
        vec3 q2 = textureLod(prior2, (p2 + .5) * kc, 0.).rgb;
        vec3 q3 = textureLod(prior3, (p3 + .5) * kc, 0.).rgb;
        float jump = max(max(dot(abs(left - c), ycc), dot(abs(right - c), ycc)),
                         max(dot(abs(up - c), ycc), dot(abs(down - c), ycc)));
        // Pinned pixels take no raw correction. Keeping the fit inside
        // this gate also shortens register lifetimes on Adreno.
        if (pin < 1.) {
            vec3 error = vec3(dot(abs(q1 - q0), ycc), dot(abs(q2 - q0), ycc), dot(abs(q3 - q0), ycc)) / (.019 + range);
            vec3 match = 1. - smoothstep(vec3(.10), vec3(0.65), error);
            match *= vec3(1.0, 0.9, 0.7);
            vec3 go = vec3(1., stable, stable);
            match *= go * (.55 + .45 * support);
            float total = dot(match, vec3(1.));
            vec3 mid = (q0 + q1 * match.x + q2 * match.y + q3 * match.z) / (1. + total);
            float yy = dot(mid, ycc);
            vec3 proposal = vec3(yy, .5 * (mid.r - mid.b), mid.g - yy);
            float cover = total / (1. + total);
            float wmix = clamp(1.1 * cover, 0., 1.);

            float steep = smoothstep(.014, .065, jump);
            float fade = steep * 0.69;
            vec3 spatialOnly = vec3(dot(q0, ycc), .5 * (q0.r - q0.b), q0.g - dot(q0, ycc));
            vec3 supportOnly = vec3(d, tint);
            vec3 change = mix(shown, proposal, wmix * 0.58);
            vec3 deflicker = mix(change, mix(spatialOnly, supportOnly, 0.7 * support), fade * (1. - wmix));
            float frequency = texelFetch(fit, ivec2(3, 0), 0).x;
            float rawAmount = mix(0.55, 1., frequency);
            shown = mix(shown, deflicker, rawAmount *
                        (1. - pin) * world * (1. - smoothstep(2.25, 16.0, f2)) *
                            (.5 + .5 * (1. - smoothstep(.02, .10, abs(M - now.x)))));

            vec2 grad = .5 * vec2(dot(right - left, ycc), dot(down - up, ycc));
            float gg = abs(grad.x) + abs(grad.y);
            float sz = max(.36 * range, .67 * gg + .6 * abs(lap)) + .025;
            float r = 1. / sz;
            float mc = (M - now.x) * r, ds = (d - now.x) * r, errML = (shown.x - now.x) * r;
            float vv = dot(F, F);
            float mt = (dot(q0, ycc) - now.x) * r;
            vec3 past = vec3(dot(q1 - q0, ycc), dot(q2 - q0, ycc), dot(q3 - q0, ycc)) * r;
            vec3 pdist = vec3(dot(abs(q1 - q0), ycc), dot(abs(q2 - q0), ycc), dot(abs(q3 - q0), ycc)) * r;
            float cc = dot(textureLod(u_cur, uv, 0.).rgb, ycc);
            float cl = (cc - now.x) * r;

            float ridge = max(abs(dot(dx, ycc)) - abs(grad.x), abs(dot(dy, ycc)) - abs(grad.y));
            vec4 patchY = textureGather(u_cur, (p0 + .5) * kc, 1);
            float fine = abs(dot(patchY, vec4(1.,-1.,1.,-1.)));
            float jumpY = hi4(patchY) - low4(patchY);

            mediump vec4 h0,h1,h2,h3,t0,t1,t2,t3;
            mediump vec4 y0 = rawPhase(u_cur, p0, kc, q0.g, r, h0, t0);
            mediump vec4 y1 = rawPhase(prior1, p1, kc, q0.g, r, h1, t1);
            mediump vec4 y2 = rawPhase(prior2, p2, kc, q0.g, r, h2, t2);
            mediump vec4 y3 = rawPhase(prior3, p3, kc, q0.g, r, h3, t3);
            mediump vec4 radii = vec4(h0.x,h1.x,h2.x,h3.x);
            mediump vec4 spread = vec4(h0.y,h1.y,h2.y,h3.y);
            mediump vec4 mass = vec4(h0.z,h1.z,h2.z,h3.z);
            mediump vec4 variation = vec4(h0.w,h1.w,h2.w,h3.w);
            mediump vec4 nearDelta = vec4(y0.x,y1.x,y2.x,y3.x);
            mediump vec4 perPhase = vec4(y0.y,y1.y,y2.y,y3.y);
            mediump vec4 gain = vec4(y0.z,y1.z,y2.z,y3.z);
            mediump vec4 secant = vec4(y0.w,y1.w,y2.w,y3.w);
            mediump vec4 changeY = abs(perPhase - perPhase.x);
            mediump vec4 agree = vec4(length(t0.xy),length(t1.xy-t0.xy),length(t2.xy-t0.xy),length(t3.xy-t0.xy));
            mediump vec4 unitMass = mass / dot(mass,vec4(1.));
            mediump float combined = dot(perPhase,unitMass);
            mediump vec4 diagnostics = vec4(dot(abs(perPhase-combined),unitMass),frequency,stable,abs(combined));
            mediump vec4 combinedY = vec4(combined, dot(secant,unitMass), dot(nearDelta,unitMass), dot(gain,unitMass));
            float result = zsr_learn(
                vec4(area, .025 * r, support, sign(B.w)),
                vec4(gg * r, abs(lap * r), abs(errML), abs(res * r)),
                vec4(abs(mc), pdist.x, abs(cl), abs(mt)),
                vec4(vv / (vv + 4.), mismatch / (mismatch + .8), pdist.yz),
                vec4(abs(ds), abs(dot(dx - dy, ycc) * r), abs(dot(grad, fs - .5) * r), abs(was * r)),
                vec4(wmix, fade, max(ridge, 0.) * r, abs(bend * r)),
                vec4(fine * r, jumpY * r, a, pin),
                radii * 3.,
                spread,
                variation,
                changeY,
                agree,
                diagnostics,
                vec4(-errML, res * r, lap * r, ds),
                vec4(past, cl),
                vec4(mt, bend * r, dot(grad, fs - .5) * r, was * r),
                nearDelta,
                perPhase,
                gain,
                secant,
                combinedY);
            shown.x += clamp(result * world * sz * (1. - pin), -.155, .155);

            // On a filtered source use the supported in-frame curvature
            // in place of some of the learned anti-flicker correction.
            float edgeSoft = smoothstep(.008, .052, gg + abs(lap));
            float extra = (.15 * lap + .36 * bend + .1 * res) * edgeSoft;
            shown.x += (1. - frequency) * world * (1. - pin) * clamp(extra, -.048, .048);
        }
        shown.x += wire;
        if (pin > .01) {
            vec3 mid = textureLod(u_cur, uv, 0.).rgb;
            float y = dot(mid, ycc);
            vec3 unshifted = vec3(y, .5 * (mid.r - mid.b), mid.g - y);
            unshifted.x += clamp(bend + .6 * res, -.065, .065);
            shown = mix(shown, unshifted, smoothstep(.2, .95, pin));
        }
    } else {
        // High flow excludes a settled fit. Keep its inputs out of
        // the moving branch so the two paths can reuse registers.
        shown.x += wire;
#endif
    // For a settled surface the four original taps are sharper than
    // recursively sampling history. Keep the moving estimate warm in
    // parallel. A phase correction, a cut or an overlay cancels the blend.
    // This changes the displayed colour only, never the history.
    mediump float settled = smoothstep(1., 4., cnt) * (1. - smoothstep(.001, .015, f2)) * support;
#ifdef JSR_POST
    if (pin > .01) {
        vec3 mid = textureLod(u_cur, uv, 0.).rgb;
        float y = dot(mid, ycc);
        vec3 unshifted = vec3(y, .5 * (mid.r - mid.b), mid.g - y);
        unshifted.x += clamp(bend + .6 * res, -.065, .065);
        shown = mix(shown, unshifted, smoothstep(.2, .95, pin));
        settled *= 1. - pin;
    }
    float baseSettled = settled;
    settled = max(settled, calm);

    // Only settled pixels use the phase-aligned taps here. The
    // motion path has already evaluated any unshifted ramp above.
    if (pc.cfg.w > .5 && settled > 0. && !ramp && distance(move, pc.jit.xy) < .05) {
#else
    bool ramp = B.w == 0. && rampGain > 0.;
    if (pc.cfg.w > .5 && (settled > 0. || ramp) && distance(move, pc.jit.xy) < .05) {
#endif
        vec2 s1 = ramp ? src : src + pc.er[0].xy;
        vec2 s2 = ramp ? src : src + pc.er[1].xy;
        vec2 s3 = ramp ? src : src + pc.er[2].xy;
        mediump vec3 q1 = textureLod(prior1, (s1 + .5) * kc, 0.).rgb;
        mediump vec3 q2 = textureLod(prior2, (s2 + .5) * kc, 0.).rgb;
        mediump vec3 q3 = textureLod(prior3, (s3 + .5) * kc, 0.).rgb;
#ifndef JSR_POST
        if (ramp) {
#include "jsr_acc_ramp.glsl"
            shown = mix(mix(shown, now, rampGain), estimate, confidence);
        } else
#endif
        {
            // Use the phase coordinate here even when the screen vote
            // adjusted s. Keep that expression local on Adreno.
            float width = .10 + .79 * area;
            mediump vec4 p0 = placed(u_cur, src + move, kc, width);
            mediump vec4 p1 = placed(prior1, s1, kc, width);
            mediump vec4 p2 = placed(prior2, s2, kc, width);
            mediump vec4 p3 = placed(prior3, s3, kc, width);
            mediump vec4 sharp = vec4(dot(p0.rgb, ycc), dot(p1.rgb, ycc), dot(p2.rgb, ycc), dot(p3.rgb, ycc));
            mediump vec4 weights = vec4(p0.a, p1.a, p2.a, p3.a);

            // A uniform brightness difference between projections can print
            // the sampling pattern onto a surface. For each projection compare
            // the placed sample to a linear read at the same location.
#ifdef JSR_POST
            mediump vec3 q0 = textureLod(u_cur, (src + move + .5) * kc, 0.).rgb;
            mediump vec4 linear = vec4(dot(q0, ycc), dot(q1, ycc), dot(q2, ycc), dot(q3, ycc));
#else
            mediump vec4 linear = vec4(dot(c, ycc), dot(q1, ycc), dot(q2, ycc), dot(q3, ycc));
#endif
            weights /= dot(weights, vec4(1.));

            // These features are symmetric in the four observations. They
            // measure disagreement between phases and the amount explained
            // by subpixel placement. All lumas here are normalised to 0..1.
            mediump vec4 offset = linear - dot(linear, vec4(.25));
            mediump vec4 delta = sharp - linear;
            mediump float shift = dot(delta, vec4(.25));
            mediump float light = dot(offset, weights);
            mediump float diff = dot(delta, weights) - shift;
            mediump float level = dot(abs(offset), vec4(.25));
            mediump float change = dot(abs(delta), vec4(.25));
            mediump float scale = 1. / (1. / 255. + level + change);
            mediump vec3 gains = zsr_placement(
                vec4(area, level * scale, change * scale, level / (level + 5. / 255.)),
                vec4(change / (change + 2.5 / 255.), (2. * scale) * abs(vec3(shift, light, diff))));

            // Each phase can have its own flat colour. With no within-phase
            // structure all three gains must vanish, regardless of the fit.
            mediump float signal = smoothstep(.06, .28, change / (.007 + level));
            gains = signal * mix(gains, vec3(1.), .75 * smoothstep(.46, .82, area));

            // Zero gains give the equal-weight bilinear mean. Unit gains
            // recover the original position-weighted sharp reconstruction.
#ifdef JSR_POST
            mediump vec3 meanRGB = .25 * (q0 + q1 + q2 + q3);
#else
            mediump vec3 meanRGB = .25 * (c + q1 + q2 + q3);
#endif
            mediump vec3 meanSharp = .25 * (p0.rgb + p1.rgb + p2.rgb + p3.rgb);
#ifdef JSR_POST
            mediump vec3 nearRGB = q0 * weights.x + q1 * weights.y + q2 * weights.z + q3 * weights.w;
#else
            mediump vec3 nearRGB = c * weights.x + q1 * weights.y + q2 * weights.z + q3 * weights.w;
#endif
            mediump vec3 nearSharp = p0.rgb * weights.x + p1.rgb * weights.y + p2.rgb * weights.z + p3.rgb * weights.w;
            mediump vec3 meanShift = meanSharp - meanRGB;
            mediump vec3 actual = meanRGB + gains.x * meanShift + gains.y * (nearRGB - meanRGB)
                               + gains.z * (nearSharp - nearRGB - meanShift);
            mediump float reliable = clamp(gains.y, 0., 1.);
            mediump float centre = dot(actual, ycc);
            mediump vec3 fresh = vec3(centre, .5 * (actual.r - actual.b), actual.g - centre);
            fresh.x += pc.st.w * .6 * (1. - area) * was;
            // At larger ratios retain more of the learned estimate on fine
            // detail. Otherwise prefer the balanced cycle, still respecting
            // all the motion, history and disocclusion checks above.
#ifdef JSR_POST
            mediump float stationary = mix(.5, .9, smoothstep(.32, .62, area)) * baseSettled;
            stationary = mix(stationary, baseSettled, 1. - reliable);

            if (calm > .5) {
                vec4 u = textureGather(u_cur, uv, 1), v = textureGather(prior1, uv, 1), w = textureGather(prior2, uv, 1),
                     z = textureGather(prior3, uv, 1);
                vec4 hi = max(max(u, v), max(w, z)), lo = min(min(u, v), min(w, z));
                float band = hi4(hi) - low4(lo);
                float drift = hi4(hi - lo);
                float mark = smoothstep(.09, .28, drift / (band + .01));
                float softY = dot(linear, vec4(.25));
                fresh.x += 0.23 * (1. - smoothstep(.025, .08, band)) * mark * clamp(centre - softY, -.035, .035);
                calm *= mark;
            }
            shown = mix(shown, fresh, max(stationary, calm));
#else
            mediump float stationary = mix(.5, .9, smoothstep(.32, .62, area)) * settled;
            stationary = mix(stationary, settled, 1. - reliable);
            shown = mix(shown, fresh, stationary);
#endif
        }
    }
#ifdef JSR_POST
    } // moving or settled
    if (rampWeight > 0.)
        shown = mix(mix(shown, now, rampWeight), rampTarget, rampTrust);
#endif
#ifdef JSR_SHOW
    mediump float n = B.w * NMAX;
#endif
#else
    mediump vec2 bend = c.g - .5 * vec2(g1 + g2, g3 + g4);
    mediump float x = now.x + clamp(dot(qs, bend), min(min(min(g1, g2), min(g3, g4)) - c.g, 0.), max(max(max(g1, g2), max(g3, g4)) - c.g, 0.));
    x += (res * pc.st.y + pc.st.z) * clamp(1.4 - 16. * min(abs(bend.x), abs(bend.y)), .05, 1.);

    // The history, within what this place has looked like lately. c itself is the mean of the
    // samples around s. What the history says of those, each at its own place, is its value less
    // its bend times their spread. Only the difference is news: a still picture that agrees with
    // every phase stays as it is, and an edge does not lean towards the nearest sample.
    float H = M + (qh.x + qh.y) * was, old = clamp(H, B.x, B.y);
    mediump vec2 hue = clamp(tint, now.yz - B.z, now.yz + B.z);
    mediump float cnt = max(B.w * NMAX - NONE, 0.) * clamp(1.1 - 5.5 * abs(H - old) - 3.85 * (abs(tint.x - hue.x) + abs(tint.y - hue.y)), 0., 1.);
    mediump float between = min(4. * dot(F, F), 1.);         // 0 at rest, 1 from half a pixel a frame on: then the history is read between its pixels
    mediump float t = min(cnt * (1. / 3.), 1.), w = mix(mix(W0, W0_FAST, min(16. * between, 1.)), 1. - 1.26 * dot(near, near), t), n = min(cnt + w, NMAX);
    mediump vec2 zoom = pc.size.zw * kc;
    now.x = mix(x, now.x + (1. - CALM) * (old - M + zoom.x * zoom.y * (qs.x + qs.y) * was), t);
    mediump float part = w / n;
    float luma = old + (now.x - old) * part;
    hue += (now.yz - hue) * part;
    mediump vec3 shown = vec3(luma, hue);
    // Shown: that, with the softness of its resampling taken back as far as the samples behind
    // it carry detail, within the range. In motion there is more of that, as soon as there is any history.
    shown.x += clamp(was * (pc.st.w * 2. * clamp(.4 * n - .2, 0., 1.) + TRAVEL * between * min(cnt, 1.)), min(B.x - shown.x, 0.), max(B.y - shown.x, 0.));
#endif
    mediump float rb = shown.x - shown.z;
    shown = vec3(rb + shown.y, shown.x + shown.z, rb - shown.y);
#ifdef JSR_SHOW
    if (pc.cfg.x > 2.5) shown = mix(shown, mix(vec3(1, .2, .15), vec3(.15, 1, .35), clamp(n / 8., 0., 1.)), .45);
    else if (abs(uv.x - .5) * pc.size.z < 1.2) shown = vec3(.15, .95, .45);
#endif
    col = vec4(shown, 1);
#ifndef JSR_POST
    // Eight bits would hold on to what is up to eight steps off. A step's worth of noise lets it go.
    // The rounding is done here, in full precision: what a GPU makes of a number by itself may be a
    // sixteenth of a step low, and a still picture adds that up more than twenty times over.
#ifdef JSR_ANY
    vec4 next = vec4(luma, hue + ZERO, curve / SPAN + ZERO);
#else
    vec4 next = vec4(luma, hue + ZERO, mix(was, GAIN * .5 * (bend.x + bend.y) / (zoom.x * zoom.y), part) / SPAN + ZERO);
#endif
    keep = floor(next * 255. + fract(noise)) * (1. / 255.);
#endif
}
