#version 450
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
//   5  the share of tiles that usually agree; in doubt; the share that stand still: does the camera?
//      and the share that usually agree to the point, with no allowance for uneven frame times
//   6  how far what carries no jitter seemed to move, against the last frame alone; zw: against the mixture
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad for upscale.vert
    vec4 size;  // source w h, output w h
    vec4 jit;   // this frame's jitter in source pixels: content sits at +jit
    vec4 st;    // x: the history is usable, y: rotation the caller has added since, 8 to forget, w: last frame's motion is known
    vec4 cfg;   // x: mode (2 split, 3 state map), y: sharpness
    vec4 er[3]; // xy: the label's error if the picture is 1, 2, 3 phases on; zw: the same for the last frame's
} pc;
layout(set = 0, binding = 0) uniform sampler2D u_now;
layout(set = 0, binding = 1) uniform sampler2D u_ago;
layout(set = 0, binding = 2) uniform sampler2D u_all;
layout(set = 0, binding = 3) uniform sampler2D u_was;
layout(set = 0, binding = 4) uniform sampler2D u_fine;
layout(location = 0) out vec4 o;
vec2 cur(int t) { return t == 0 ? vec2(0) : pc.er[t - 1].xy; }
vec2 old(int t) { return t == 0 ? vec2(0) : pc.er[t - 1].zw; }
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
    vec4 was = vec4(0), before = vec4(0), sum = vec4(0), a = vec4(0), b = vec4(0), state = vec4(0);
    if (pc.st.y < 7.5) {
        was = texelFetch(u_was, ivec2(0), 0); before = texelFetch(u_was, ivec2(1, 0), 0);
        sum = texelFetch(u_was, ivec2(2, 0), 0);
        a = texelFetch(u_was, ivec2(3, 0), 0); b = texelFetch(u_was, ivec2(4, 0), 0);
        state = texelFetch(u_was, ivec2(5, 0), 0);
    }
    int prior = pc.st.y > 7.5 ? 0 : (int(was.z + .5) + int(pc.st.y + .5)) & 3, t = prior, rep = 0;
    vec2 seen = pc.jit.zw - was.xy;                                        // where the last picture's samples were
    for (int i = 0; i < 4; i++) if (distance(pc.jit.xy - cur(i), seen) < .05) rep = i;    // its phase, by this label
    float usual = state.x > 0. ? state.x : .1;
    float exact = state.w > 0. ? state.w : .1;
    bool alone = state.y > .5;                     // compared with the last frame alone
    // If phase i was right all along: how far off the last frame was put down, and so how much
    // further than the motion before it a tile's motion goes now.
    vec4 offa = vec4(old(0), old(1)) - was.xyxy, offb = vec4(old(2), old(3)) - was.xyxy, fura = offa - a, furb = offb - b;
    a = mix(a, offa, alone ? 1. : MIX); b = mix(b, offb, alone ? 1. : MIX); fura += a; furb += b;
    if (pc.st.y > .5) sum = vec4(0);               // it was counted by another label
    bool doubt = false;
    float rest = 0.;                               // the share of tiles that stand still
    float share = 0.;                              // tiles for the winner in per cent, and for the next best
    vec2 jump = vec2(0);
    if (pc.st.x > .5) {
        vec4 now = vec4(0), ago = vec4(0);
        float all = 0., stood = 0., asked = 0.;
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
        went /= max(all, 1.); rest /= max(asked, 8.);
        now *= 2.; ago *= 2.; all *= 2.; stood *= 2.;
        if (all > 32.) {
            now[rep] *= .25;                                               // a cockpit or a menu stands still as well
            float own = max(now[prior], prior == rep ? stood : 0.), next = 0., top = 0., second = 0.;
            vec4 x = max(now, ago);
            for (int i = 0; i < 4; i++) if (i != prior) {
                float other = own, unit = max(exact, FEWEST) * all;
                for (int q = 0; q < 4; q++) if (q != i && q != prior) other = max(other, x[q]);
                vec2 p = GAIN * (cur(i) - cur(prior) - (i == 0 ? fura.xy : i == 1 ? fura.zw : i == 2 ? furb.xy : furb.zw));
                float mean = WEIGH * (min(dot(went, went), FAR * dot(p, p)) - dot(went - p, went - p));
                if (mean > 0.) mean *= min(x[i] / (AGREE * unit), 1.);
                float e = alone ? mean + max(x[i] - other, 0.) / unit : (x[i] - own) / unit;
                sum[i] = max(sum[i] * LAST + e, min(sum[i] * LAST, 0.));
                if (sum[i] > top) { second = top; top = sum[i]; t = i; } else second = max(second, sum[i]);
                doubt = doubt || sum[i] > HINT;
            }
            sum = max(sum - max(top - MOST, 0.), min(sum, 0.));                    // all alike, so that who leads still does
            if (top < ENOUGH * clamp(RARE / exact, 1., WARY) || top - second < MARGIN) t = prior;
            bool older = t != prior && (alone || ago[t] > now[t]);          // wrong for a while: the history is off as well
            if (stood > .7 * all) { t = rep; older = false; }              // the same picture once more
            if (t != prior) { sum = vec4(-COOL); doubt = true; }
            if (older) jump = -(t == 0 ? a.xy : t == 1 ? a.zw : t == 2 ? b.xy : b.zw);
            float says = max(now[t], ago[t]) / all;
            doubt = doubt || says < DROP * usual;
            usual = mix(usual, says, doubt ? .05 : .1);
            exact = mix(exact, min(ago[t] / all, says), doubt ? .02 : .1);   // slower: it is what a slip has to be found by
            for (int i = 0; i < 4; i++) if (i != t) next = max(next, max(now[i], ago[i]));
            share = floor(100. * max(now[t], ago[t]) / all) + min(next / all, .99);
        }
    }
    o = at.x == 3 ? a : at.x == 4 ? b : at.x == 5 ? vec4(usual, doubt, rest, exact) : at.x == 6 ? vec4(pc.jit.xy - seen, pc.jit.xy - MIX * seen) - cur(t).xyxy : at.x == 0 ? vec4(cur(t), t, share) : at.x == 1 ? vec4(was.xy, jump) : sum;
}
