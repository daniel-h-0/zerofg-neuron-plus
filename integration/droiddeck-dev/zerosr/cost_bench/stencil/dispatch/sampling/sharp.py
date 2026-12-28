"""Keep clamped texel selection independent of the one-dimensional color filter."""


def edit(tree, arm):
    p = tree / 'shaders/df/df_common.glsl'
    s = p.read_text()
    mark = s.index('vec3 real_sharp5(')
    if arm in ('axis', 'both'):
        i = s.index('    if (frame != 0)', s.index('  if (f != vec2(0.0)) {', mark))
        j = s.index('    s /= (wc + wl + wr + wt + wb);', i)
        block = """    if (frame != 0) {
      s = wc * textureLod(realB, c12, 0.0).rgb;
      if (f.x != 0.0)
        s = s + wl * textureLod(realB, vec2(c0.x, c12.y), 0.0).rgb + wr * textureLod(realB, vec2(c3.x, c12.y), 0.0).rgb;
      if (f.y != 0.0)
        s = s + wt * textureLod(realB, vec2(c12.x, c0.y), 0.0).rgb + wb * textureLod(realB, vec2(c12.x, c3.y), 0.0).rgb;
    }"""
        other = block[block.index('{') + 1:].replace('realB', 'realA')
        s = s[:i] + block + ' else {' + other + '\n' + s[j:]
    if arm in ('quad', 'both'):
        i = s.index('  // Gather the same clamped 2x2 footprint', mark)
        j = s.index('  return clamp(s,', i)
        block = """  // The existing gathers sit halfway between neighboring texel centers.
  // Keep that exact footprint and the original component order.
  ivec2 first = ivec2(floor(p - 0.5)), limit = ivec2(size) - 1;
  ivec2 lo = clamp(first, ivec2(0), limit), hi = clamp(first + 1, ivec2(0), limit);
  vec3 a, b, c, d;
  if (frame != 0) {
    a = texelFetch(realB, ivec2(lo.x, hi.y), 0).rgb;
    b = texelFetch(realB, hi, 0).rgb;
    c = texelFetch(realB, ivec2(hi.x, lo.y), 0).rgb;
    d = texelFetch(realB, lo, 0).rgb;
  }"""
        other = block[block.index('{') + 1:].replace('realB', 'realA')
        s = s[:i] + block + ' else {' + other + '\n' + s[j:]
    p.write_text(s)
