#version 450

// Accumulator 8/8. One recursive picture at the output size. Each frame adds its samples
// where its jitter put them; how many samples a pixel stands for is counted per 2 x 2 source
// pixels. Whatever lowers trust lowers the count, and a low count shows the spatial answer of
// this frame alone: that is all there is after a cut, or where motion fails.
//
// This is the only pass at the output size, and it runs for every pixel of every frame. So
// it has no branches and waits for its reads once; what can be said per 2 x 2 source pixels
// is said by jsr_acc_half.frag, and what is linear in the place by jsr_acc_quad.vert; and
// detail is a matter of luma. The history is kept as luma and two colour differences, as the
// ranges are, with the bend of its luma: what its bilinear reads lose of it.
//
// Built with JSR_SHOW for the two debug views.
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad
    vec4 size;  // source w h, output w h
    vec4 jit;   // this frame's jitter in source pixels: content sits at +jit
    vec4 st;    // x: grid side, yz: what the network's bytes are worth: y b + z, w: sharpness
    vec4 cfg;   // x: mode (2 split, 3 state map)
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
#ifdef JSR_HTP_CELLS
layout(set = 1, binding = 0) uniform mediump samplerBuffer u_cells;
// The NPU's output order (jitter_sr.frag, cell_index).
uint cell_index(ivec2 op) {
    uvec2 p = uvec2(op);
    if (pc.st.x < 3.5) { uvec2 c = (p * 1366u) >> 12u; return c.y * 5751u + c.x * 6u + p.y * 3u + p.x; }
    return (p.y >> 2u) * 7664u + (p.x >> 2u) * 12u + p.y * 4u + p.x;
}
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
    vec2 s = src + (B.w > 0. ? move : vec2(0)), us = s * kc + .5 * kc, uh = uv + F * kh;

    // With q = f(1 - f), a bilinear value plus q times its excess over the mean of its two
    // neighbours, for each axis, is Catmull-Rom. The colour of this frame bends as its green does.
    mediump vec3 c = texture(u_cur, us).rgb;
    mediump float g1 = texture(u_cur, us - vec2(kc.x, 0)).g, g2 = texture(u_cur, us + vec2(kc.x, 0)).g;
    mediump float g3 = texture(u_cur, us - vec2(0, kc.y)).g, g4 = texture(u_cur, us + vec2(0, kc.y)).g;
    vec4 M4 = texture(u_hist, uh);
    float M = M4.x;
    mediump float was = (M4.w - ZERO) * SPAN;
    mediump vec2 tint = M4.yz - ZERO;
#ifdef JSR_HTP_CELLS
    mediump float res = texelFetch(u_cells, int(cell_index(clamp(ivec2((s + .5) * (pc.size.zw * kc)), ivec2(0), ivec2(pc.size.zw) - 1)))).r;
#else
    mediump float res = texture(u_res, us).r;
#endif
    mediump vec2 fs = fract(s), qs = fs - fs * fs, fh = fract(F), qh = fh - fh * fh, near = min(fs, 1. - fs);

    // ZeroSR's spatial answer: that, within the range of what it was made from, and what the
    // network adds to it, which is no help where a pixel stands alone.
    mediump float half_rb = .25 * (c.r + c.b), half_g = .5 * c.g;
    mediump vec3 now = vec3(half_g + half_rb, .5 * (c.r - c.b), half_g - half_rb);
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
    mediump float rb = shown.x - shown.z;
    shown = vec3(rb + shown.y, shown.x + shown.z, rb - shown.y);
#ifdef JSR_SHOW
    if (pc.cfg.x > 2.5) shown = mix(shown, mix(vec3(1, .2, .15), vec3(.15, 1, .35), clamp(n / 8., 0., 1.)), .45);
    else if (abs(uv.x - .5) * pc.size.z < 1.2) shown = vec3(.15, .95, .45);
#endif
    col = vec4(shown, 1);
    // Eight bits would hold on to what is up to eight steps off. A step's worth of noise lets it go.
    // The rounding is done here, in full precision: what a GPU makes of a number by itself may be a
    // sixteenth of a step low, and a still picture adds that up more than twenty times over.
    vec4 next = vec4(luma, hue + ZERO, mix(was, GAIN * .5 * (bend.x + bend.y) / (zoom.x * zoom.y), part) / SPAN + ZERO);
    keep = floor(next * 255. + fract(noise)) * (1. / 255.);
}
