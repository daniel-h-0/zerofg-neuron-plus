"""Keep the channel decoding location and accumulation order independent."""
BOX = 'dec(tile[ly + j][lx + k])'
CACHED = 'box[ly + j - 2][lx + k - 2]'


def edit(source, change, *, decode=False, unroll=False, fixed=False):
    if decode:
        anchor = 'shared uint rows[TB][TL / 4u];'
        source = change(source, anchor, anchor + """
// Only the interior and its two-pixel border feed the color filter.
const uint RGB = TL + 4u;
shared vec3 box[RGB][RGB];""")
        anchor = '  for (uint k = li; k < TB * (TL / 4u); k += THREADS) {'
        source = change(source, anchor, """  // Decode once. The existing row-vote barrier also releases the colors.
  for (uint k = li; k < RGB * RGB; k += THREADS) {
    uint y = k / RGB, x = k % RGB;
    box[y][x] = dec(tile[y + 2u][x + 2u]);
  }
""" + anchor)
        source = change(source, 'vec3 c = dec(tile[ly + 4][lx + 4]);', 'vec3 c = box[ly + 2][lx + 2];')
        source = change(source, BOX, CACHED, 2)
    if unroll:
        anchor = """        for (int j = 2; j <= 6; ++j)
          for (int k = 2; k <= 6; ++k) s += """ + (CACHED if decode else BOX) + ';'
        lines = ['        // Preserve the original row-major addition order.']
        for j in range(2, 7):
            for k in range(2, 7):
                tap = (f'box[ly + {j - 2}][lx + {k - 2}]' if decode
                       else f'dec(tile[ly + {j}][lx + {k}])')
                lines.append('        s += ' + tap + ';')
        source = change(source, anchor, '\n'.join(lines))
    if fixed:
        source = source.replace('pc.a.z', 'filterMode')
        source = change(source, 'void main() {', """// The measured host always sends filter 1 (the 5x5 box).
// Retain the dynamic mode in ordinary and alternate builds.
#ifdef ZFG_DF_FIXED_FILTER
const int filterMode = 1;
#else
#define filterMode pc.a.z
#endif
void main() {""")
    return source
