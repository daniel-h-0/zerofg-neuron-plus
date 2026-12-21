#version 450

// Accumulator 4/9. Which phase does the picture really show? The label names the newest
// frame the game has announced, and the picture may be one or two behind it, by a number
// that changes whenever the game hitches. The label is then wrong by one of the pattern's
// own steps, and every textured tile of the scene has moved by exactly that much more
// than its motion of the last frame. Five texels:
//   0  this label's error in source pixels, the rotation it stands for, shares for the record
//   1  the last label's error, and how far the history moves now because an older error came
//      to light: that part of the flow is not motion
//   2  evidence gathered over the last frames that the label has been wrong for a while
//   3, 4  how far off the last picture was drawn if it was one, two or three phases on
layout(push_constant) uniform PC {
    vec4 ndc;   // full-screen quad for upscale.vert
    vec4 size;  // source w h, output w h
    vec4 jit;   // this frame's jitter in source pixels: content sits at +jit
    vec4 st;    // x: the history is usable, y: rotation the caller has added since, 8 to forget, w: last frame's motion is known
    vec4 cfg;   // x: mode (2 split, 3 state map), y: sharpness
    vec4 er[3]; // xy: the label's error if the picture is 1, 2, 3 phases on; zw: the same for the last frame's
} pc;
layout(set = 0, binding = 0) uniform sampler2D u_raw;
layout(set = 0, binding = 1) uniform sampler2D u_last;
layout(set = 0, binding = 2) uniform sampler2D u_was;
layout(location = 0) out vec4 o;
const float NEAR = .2;     // source pixels within which a tile speaks for a phase; two phases lie .56 apart
vec2 cur(int t) { return t == 0 ? vec2(0) : pc.er[t - 1].xy; }
vec2 old(int t) { return t == 0 ? vec2(0) : pc.er[t - 1].zw; }
void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    vec4 was = vec4(0), before = vec4(0), a = vec4(0), b = vec4(0), sum = vec4(0);
    if (pc.st.y < 7.5) {
        was = texelFetch(u_was, ivec2(0), 0); before = texelFetch(u_was, ivec2(1, 0), 0);
        sum = texelFetch(u_was, ivec2(2, 0), 0);
        a = texelFetch(u_was, ivec2(3, 0), 0); b = texelFetch(u_was, ivec2(4, 0), 0);
    }
    if (at.x > 2) { o = at.x == 3 ? vec4(old(1), old(2)) - was.xyxy : vec4(old(3) - was.xy, 0, 0); return; }
    int prior = pc.st.y > 7.5 ? 0 : (int(was.z + .5) + int(pc.st.y + .5)) & 3, t = prior;
    float share = 0.;                              // tiles for the winner in per cent, and for the next best
    vec2 jump = vec2(0);
    if (pc.st.x > .5) {
        vec2 k = pc.size.xy / pc.size.zw, seen = pc.jit.zw - was.xy;       // where the last picture's samples were
        ivec2 n = textureSize(u_raw, 0), step = ivec2(max(n.x / 40, 1), max(n.y / 24, 1));
        bool warm = pc.st.w > .5;
        float all = 0., now[4], ago[4], stood = 0.;
        vec2 late[4];
        int rep = 0;                                                       // the phase of the last picture
        for (int i = 0; i < 4; i++) {
            now[i] = ago[i] = 0.;
            if (distance(pc.jit.xy - cur(i), seen) < .05) rep = i;
            // Wrong for a while already: then the history is off as well, and so is the last motion.
            vec2 off = old(i) - was.xy, older = i == 0 ? vec2(0) : i == 1 ? a.xy : i == 2 ? a.zw : b.xy;
            late[i] = cur(i) - off - (warm ? off - older : vec2(0));
        }
        for (int y = step.y / 2; y < n.y; y += step.y) for (int x = step.x / 2; x < n.x; x += step.x) {
            vec4 f = texelFetch(u_raw, ivec2(x, y), 0);
            if (f.z < 4e-3) continue;                                      // nothing here to measure by
            vec2 d = f.xy * k + cur(prior), r = d;
            if (warm) r -= texelFetch(u_last, ivec2(x, y), 0).xy * k - before.zw;
            all++;
            stood += float(distance(d, cur(rep)) < NEAR);
            for (int i = 0; i < 4; i++) {
                now[i] += float(distance(r, cur(i)) < NEAR);
                ago[i] += float(distance(r, late[i]) < NEAR);
            }
        }
        if (all > 8.) {
            now[rep] *= .25;                                               // a cockpit or a menu stands still as well
            float own = max(now[prior], prior == rep ? stood : 0.), best = max(own * 1.5 + .04 * all, .10 * all), next = 0.;
            for (int i = 0; i < 4; i++) if (i != prior && max(now[i], ago[i]) > best) { best = max(now[i], ago[i]); t = i; }
            bool late_one = t != prior && ago[t] > now[t];
            // In fast or broken motion few tiles speak, but the same ones do so in every frame.
            if (stood > .7 * all) { t = rep; late_one = false; }           // the same picture once more
            else if (t == prior && int(pc.st.y + .5) == 0) for (int i = 0; i < 4; i++) if (i != prior) {
                float other = own;
                for (int q = 0; q < 4; q++) if (q != i && q != prior) other = max(other, ago[q]);
                sum[i] = max(sum[i] * .85 + (ago[i] - other) / all, 0.);
                if (sum[i] > .14) { t = i; late_one = true; }
            }
            if (t != prior) sum = vec4(0);
            if (t != prior && late_one) jump = was.xy - old(t);
            for (int i = 0; i < 4; i++) if (i != t) next = max(next, max(now[i], ago[i]));
            share = floor(100. * max(now[t], ago[t]) / all) + min(next / all, .99);
        }
    }
    o = at.x == 0 ? vec4(cur(t), t, share) : at.x == 1 ? vec4(was.xy, jump) : sum;
}
