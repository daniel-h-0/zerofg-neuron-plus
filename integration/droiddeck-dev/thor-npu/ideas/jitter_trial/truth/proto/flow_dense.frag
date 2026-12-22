// Half size: which of a few motions explains this very spot. Zero is always asked,
// so a held item or a display does not follow the world behind it.
layout(location=0) uniform vec4 size; layout(location=1) uniform vec4 jit;
layout(binding=0) uniform sampler2D u_cur; layout(binding=1) uniform sampler2D u_old; layout(binding=2) uniform sampler2D u_tile;
layout(location=0) out vec4 o;
vec2 half_size;
float sad(ivec2 p, vec2 f) {
    vec2 d = f * .5 * size.xy / size.zw; float e = 0.; ivec2 n = textureSize(u_cur, 0) - 1;
    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) { ivec2 q = clamp(p + ivec2(x, y), ivec2(0), n); e += abs(texelFetch(u_cur, q, 0).r - textureLod(u_old, (vec2(q) + .5 - .5 * jit.xy + d) / half_size, 0.).r); }
    ivec2 q = p >> 1; e += 2. * abs(texelFetch(u_cur, q, 1).r - textureLod(u_old, ((vec2(q) + .5) * 2. - .5 * jit.xy + d) / half_size, 1.).r);
    return e / 11.;
}
void main() {
    half_size = vec2(textureSize(u_cur, 0)); ivec2 p = ivec2(gl_FragCoord.xy), nt = textureSize(u_tile, 0); vec2 t = gl_FragCoord.xy / 8. - .5; ivec2 b = ivec2(floor(t));
    vec2 best = textureLod(u_tile, (t + .5) / vec2(nt), 0.).xy; float e = sad(p, best) * .85 - .002, k = sad(p, vec2(0)) - .001; if (k < e) { e = k; best = vec2(0); }
    for (int i = 0; i < 4; i++) { vec2 f = texelFetch(u_tile, clamp(b + ivec2(i & 1, i >> 1), ivec2(0), nt - 1), 0).xy; k = sad(p, f); if (k < e) { e = k; best = f; } }
    o = vec4(best, e, 1);
}
