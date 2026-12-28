#version 450
// Predict four correction samples at each source pixel. Each column of
// a matrix holds four output weights for one input. The CPU combines
// the six scale and slider terms when the footprint changes.
precision mediump float;
precision highp int;
const int GROUPS = 11;
layout(push_constant) uniform PC { highp vec4 ndc; highp vec4 size; highp vec4 out_size; } pc;
layout(set = 0, binding = 0) uniform sampler2D u_scene;
layout(set = 1, binding = 0) uniform Net {
    vec4 scale;
    vec4 head[16];
    vec4 slope3[4];
    mat4 w3[16];
    vec4 slope2[4];
    vec4 slope[GROUPS];
    mat4 w2[4 * GROUPS];
    vec4 w[19 * GROUPS];
} net;
layout(location = 0) in highp vec2 fragTexCoord;
layout(location = 0) out highp vec4 outCell;       // four shared knots, signed bytes centred at 128

vec4 bent(vec4 v, vec4 slope) { return max(v, vec4(0)) + min(v, vec4(0)) * slope; }

vec4 lumaBlock(highp vec2 uv) {
    return textureGather(u_scene, uv, 0) * .2126 +
           textureGather(u_scene, uv, 1) * .7152 +
           textureGather(u_scene, uv, 2) * .0722;
}

float outerLuma(highp vec2 pixel) {
    vec3 tap = textureLod(u_scene, pixel * pc.size.xy, 0.).rgb;
    return tap.r * .2126 + tap.g * .7152 + tap.b * .0722;
}

void main() {
    // Four 2x2 gathers per channel cover the patch. Sample between
    // texels, including on the border where the sampler clamps to edge.
    highp vec2 c = gl_FragCoord.xy - .5;
    vec4 tl = lumaBlock(c * pc.size.xy);
    vec4 tr = lumaBlock((c + vec2(2, 0)) * pc.size.xy);
    vec4 bl = lumaBlock((c + vec2(0, 2)) * pc.size.xy);
    vec4 br = lumaBlock((c + vec2(2, 2)) * pc.size.xy);
    // Gather order is BL, BR, TR, TL. Keep the four blocks in registers.
    // Use explicit taps for byte-stable desktop replays. The first layer
    // has zero DC response, so subtracting the same reference leaves
    // the response unchanged and keeps flat patches exactly flat.
    float mid = tl.y;
    tl -= mid; tr -= mid; bl -= mid; br -= mid;
    // One bilinear pair on the centre of each outer edge extends the
    // patch to six texels in both directions. The subtracted reference
    // itself never needs a weight in the table.
    float tap0 = outerLuma(c + vec2(-1.5, 1.0)) - mid;
    float tap1 = outerLuma(c + vec2(3.5, 1.0)) - mid;
    float tap2 = outerLuma(c + vec2(1.0, -1.5)) - mid;
    float tap3 = outerLuma(c + vec2(1.0, 3.5)) - mid;
    // The loop bound also travels as a push constant. Keeping this
    // loop dynamic avoids unrolling a 44-channel network on Adreno.
    vec4 a = vec4(0), b = vec4(0), h = vec4(0), d = vec4(0);
    int groups = min(int(pc.out_size.z), GROUPS);
    for (int g = 0; g < groups; ++g) {
        vec4 v = vec4(0);
        v += tl.w * net.w[g * 19 + 0];
        v += tl.z * net.w[g * 19 + 1];
        v += tr.w * net.w[g * 19 + 2];
        v += tr.z * net.w[g * 19 + 3];
        v += tl.x * net.w[g * 19 + 4];  // skip tl.y - mid
        v += tr.x * net.w[g * 19 + 5];
        v += tr.y * net.w[g * 19 + 6];
        v += bl.w * net.w[g * 19 + 7];
        v += bl.z * net.w[g * 19 + 8];
        v += br.w * net.w[g * 19 + 9];
        v += br.z * net.w[g * 19 + 10];
        v += bl.x * net.w[g * 19 + 11];
        v += bl.y * net.w[g * 19 + 12];
        v += br.x * net.w[g * 19 + 13];
        v += br.y * net.w[g * 19 + 14];
        v += tap0 * net.w[g * 19 + 15];
        v += tap1 * net.w[g * 19 + 16];
        v += tap2 * net.w[g * 19 + 17];
        v += tap3 * net.w[g * 19 + 18];
        v = bent(v, net.slope[g]);
        a += net.w2[g * 4] * v;
        b += net.w2[g * 4 + 1] * v;
        h += net.w2[g * 4 + 2] * v;
        d += net.w2[g * 4 + 3] * v;
    }
    // Two pointwise transforms share the same 16-channel layout.
    a = bent(a, net.slope2[0]);
    b = bent(b, net.slope2[1]);
    h = bent(h, net.slope2[2]);
    d = bent(d, net.slope2[3]);
    vec4 i = net.w3[0] * a + net.w3[4] * b + net.w3[8] * h + net.w3[12] * d;
    i = bent(i, net.slope3[0]);
    vec4 j = net.w3[1] * a + net.w3[5] * b + net.w3[9] * h + net.w3[13] * d;
    j = bent(j, net.slope3[1]);
    vec4 k = net.w3[2] * a + net.w3[6] * b + net.w3[10] * h + net.w3[14] * d;
    k = bent(k, net.slope3[2]);
    vec4 m = net.w3[3] * a + net.w3[7] * b + net.w3[11] * h + net.w3[15] * d;
    m = bent(m, net.slope3[3]);
    vec4 r = vec4(
        dot(i, net.head[0]) + dot(j, net.head[1]) + dot(k, net.head[2]) + dot(m, net.head[3]),
        dot(i, net.head[4]) + dot(j, net.head[5]) + dot(k, net.head[6]) + dot(m, net.head[7]),
        dot(i, net.head[8]) + dot(j, net.head[9]) + dot(k, net.head[10]) + dot(m, net.head[11]),
        dot(i, net.head[12]) + dot(j, net.head[13]) + dot(k, net.head[14]) + dot(m, net.head[15]));
    outCell = (clamp(floor(r * 127. + .5), -127., 127.) + 128.) / 255.;
}
