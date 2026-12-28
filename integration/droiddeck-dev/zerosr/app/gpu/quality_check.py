"""Compare cold ReallyZero decisions on deterministic, game-independent RGBA8 inputs.

Use the exact pinned df_check.cc device, allocation and teardown code. Only
replace its inputs and workload. The applied library needs no debug flags.
"""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile

import numpy as np

W, H = 1280, 720


def background(seed):
    rng = np.random.default_rng(seed)
    rgb = np.zeros((H + 96, W + 768, 3), 'u1')
    h, w = rgb.shape[:2]
    for size, extent in ((39, 100), (13, 70), (4, 48), (1, 20)):
        cells = rng.integers(extent, size=(h//size+1, w//size+1, 3), dtype='u1')
        rgb += cells.repeat(size, 0).repeat(size, 1)[:h, :w]
    return rgb


def make_cases(seed=1261):
    first, second = background(seed), background(seed + 10)
    y, x = np.ogrid[:H, :W]

    def frame(dx, dy=0, alt=False, light=0):
        sx, sy = 384 + dx, 48 + dy
        src = (second if alt else first)[sy:sy+H, sx:sx+W]
        out = np.full((H, W, 4), 255, dtype='u1')
        out[..., :3] = np.clip(src.astype('i2') + light, 0, 255)
        return out

    def lattice(t, centered=False, edit=False):
        u, v = x + 4*t, y - t
        a = frame(3*t, -2*t, edit, 40 if edit else 0)
        mask = ((u + (v//26)*7) % 34 < 14) | (v % 26 < 4)
        if centered:
            mask &= (x > 324) & (x < 956)
        a[mask] = [13, 17, 32, 255]
        return a

    def padded(a, bars):
        axis, count, value = bars
        b = np.swapaxes(a.copy(), 0, axis)
        b[:count, :, :3] = b[-count:, :, :3] = value
        return np.swapaxes(b, 0, axis)

    def checker(t):
        b = frame(4*t)
        mask = (x >= 940) & (x < 1148) & (y >= 94) & (y < 222)
        pattern = ((x//4 + y//4) % 2)[mask]
        b[mask, :3] = np.where(pattern[:, None], [255, 10, 90], [55, 240, 170])
        return b

    a = frame(0)
    for mult in (2, 3, 4):
        yield 'fast', [frame(t*96) for t in range(mult+1)]
        yield 'stopped', [a] + [frame(82)]*mult
        yield 'slats', [lattice(t) for t in range(mult+1)]
        yield 'center', [lattice(t, True) for t in range(mult+1)]
        yield 'covered_edit', [lattice(0)] + [lattice(mult, edit=True)]*mult
    for name, bars in (('wide', (0, 105, 0)), ('lift', (0, 76, 16)),
                       ('thin', (0, 45, 0)), ('side', (1, 120, 0))):
        b = padded(a, bars)
        low = frame(0, alt=True, light=-60)
        # Keep a less distinguishable, predominantly darker edit as a
        # control. The second splice has two strongly separated regions.
        yield name+'_low', [b] + [padded(low, bars)]*2
        bands = low.copy()
        bands[..., :3] = low[..., :3]//3 + np.where(y < 350, 180, 40)[..., None]
        yield name+'_edit', [b] + [padded(bands, bars)]*2
        yield name+'_motion', [padded(frame(96*t), bars) for t in range(3)]
        yield name+'_ramp', [padded(frame(t*96, light=t*32), bars) for t in range(3)]
    # Equally good camera shifts of +192 and -192 give the very same
    # endpoints. Neither can establish a unique middle picture.
    for sign in (1, -1):
        name = 'periodic_forward' if sign > 0 else 'periodic_reverse'
        yield name, [a[:, (np.arange(W)+sign*offset) % 384] for offset in (0, 96, 192)]
    yield 'panel', [checker(t) for t in range(3)]
    yield 'exposure', [frame(0, light=i) for i in (0, 32, 64)]
    white = np.full_like(a, 255)
    # A one-real-frame pulse with known linear rise and fall. Its peak is
    # already a real sample, so the midpoint is below full brightness.
    half = ((a.astype(np.uint16) + 255)//2).astype(np.uint8)
    yield 'flash', [a, half, white]
    yield 'flash_recover', [white, half, a]
    yield 'steady', [a]*3


# Add a readback only to the test fixture. Inspect the actual reduction
# immediately before its one-lane decision, then capture the decision bit
# after interpolation. Regular synchronization tests run uninstrumented.
TRACE = '''
VkBuffer cleanup, staging;
VkDeviceSize dst_offset;
bool captured;

VKAPI_ATTR VkResult VKAPI_CALL Create(VkDevice d, const VkBufferCreateInfo* info,
                                      const VkAllocationCallbacks* allocator, VkBuffer* out) {
  auto ci = *info;
  const bool scratch = (ci.usage & VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT) != 0;
  if (scratch) ci.usage |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
  auto status = vkCreateBuffer(d, &ci, allocator, out);
  if (scratch && status == VK_SUCCESS) cleanup = *out;
  return status;
}

VKAPI_ATTR void VKAPI_CALL Push(VkCommandBuffer cmd, VkPipelineLayout layout, VkShaderStageFlags stages,
                                uint32_t offset, uint32_t size, const void* data) {
  uint32_t p[16]{};
  if (offset == 0 && size == sizeof(p)) std::memcpy(p, data, size);
  if (staging && p[0] == 80 && p[1] == 45 && p[2] == 1 && p[4] == 300 && p[6] == 400 && p[8] == 400) {
    REQUIRE(!captured && cleanup && staging);
    captured = true;
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    b.srcAccessMask = b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    auto order = [&] {
      vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                           0, 1, &b, 0, nullptr, 0, nullptr);
    };
    order();
    VkBufferCopy copy{0, dst_offset, 27 * sizeof(uint32_t)};
    vkCmdCopyBuffer(cmd, cleanup, staging, 1, &copy);
    order();
  }
  vkCmdPushConstants(cmd, layout, stages, offset, size, data);
}
'''


def trace_fixture(replace):
    # Only the candidate has the declaration API. The baseline remains
    # callable with the earlier ABI and the exact same endpoint inputs.
    replace('    const float phase = float(k + 1) / float(factor);', '''    const float phase = probe == '3' ? 0x1.fffffep-2f :
                        probe == '4' ? 0x1.000002p-1f : float(k + 1) / float(factor);''')
    replace('  REQUIRE(vkQueueWaitIdle(queue) == VK_SUCCESS);\n  if (split) {',
            '''  fg->EndReallyZeroBatch(true);
  REQUIRE(vkQueueWaitIdle(queue) == VK_SUCCESS);
  if (split) {''')
    replace('VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL DeviceFn',
            TRACE + 'VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL DeviceFn')
    replace('  if (!std::strcmp(name, "vkCmdFillBuffer"))', '''  if (!std::strcmp(name, "vkCreateBuffer")) return PFN_vkVoidFunction(Create);
  if (!std::strcmp(name, "vkCmdPushConstants")) return PFN_vkVoidFunction(Push);
  if (!std::strcmp(name, "vkCmdFillBuffer"))''')
    replace('  const int factor =', '''  const bool declared = argv[4][0] == '2';
  const char probe = argv[4][0];
  if (declared) fg->BeginReallyZeroCutBatch();
  else if (probe == '3' || probe == '4' || probe == '5') fg->BeginReallyZeroNearestBatch();
  else fg->BeginReallyZeroBatch();
  staging = buffer;
  dst_offset = 5 * w * h * 4;  // the unused sixth frame in the fixture
  REQUIRE(bi.size >= dst_offset + 28 * sizeof(uint32_t));
  const int factor =''')
    replace('  REQUIRE(vkEndCommandBuffer(cmd) == VK_SUCCESS);\n  VkSubmitInfo si', '''  REQUIRE(captured);
  VkBufferCopy read{14 * sizeof(uint32_t), dst_offset + 27 * sizeof(uint32_t), sizeof(uint32_t)};
  vkCmdCopyBuffer(cmd, cleanup, staging, 1, &read);
  barrier();
  REQUIRE(vkEndCommandBuffer(cmd) == VK_SUCCESS);
  VkSubmitInfo si''')
    replace('  REQUIRE(std::fclose(out) == 0);', '''  REQUIRE(std::fwrite(data + 5 * w * h, sizeof(uint32_t), 28, out) == 28);
  REQUIRE(std::fclose(out) == 0);''')


def diagnostics(raw):
    # Header words 5..7 are packed camera and warped luma sums, 8..13
    # the unwarped sums, 15 the warped cross product. Words 16..26 are
    # the temporary tile flags. Word 27 is the separately sampled cut.
    if raw.nbytes != 28*4:
        raise ValueError('Incomplete reduction readback')
    p = [int(v) for v in raw.view(np.uint32)]
    n = p[13]
    if (n != 80*45 or not p[5] or p[25] > 1 or p[27] > 1 or p[26] < abs(p[8] - p[9])
            or not 0 <= p[24] <= p[23] <= n - p[22]):
        raise ValueError('Unexpected ReallyZero reduction counters')

    def corr(b, bb, ab):
        va, vb = n*p[10] - p[8]**2, n*bb - b**2
        if va*vb <= n**4:
            return None
        return (n*ab - p[8]*b) / (va*vb)**0.5

    cost, shift = divmod(0xffffffff - p[5], 1024)
    if shift >= 25*25 or cost > 255*256 or p[26] > 255*n:
        raise ValueError('Invalid camera or luma reduction')
    return dict(cut=p[27], camera_x=shift % 25 - 12, camera_y=shift//25 - 12,
                cost=cost/256, ambiguous=p[25], correlation=corr(p[9], p[11], p[12]),
                warped=corr(p[6], p[7], p[15]), total=n, dark=p[22],
                landings=p[23], support=p[24], luma_change=p[26]/n,
                minority=(p[26] - abs(p[8] - p[9])) / (2*max(1, p[26])))


def fixture(source, trace):
    def replace(old, new):
        nonlocal source
        if source.count(old) != 1:
            raise ValueError(f"Unexpected fixture at {old!r}")
        source = source.replace(old, new)

    replace('info.vulkan =', 'info.mode = zerofg::Mode::kReallyZero; info.vulkan =')
    replace('for (int i = 2;', 'for (int i = 5;')
    replace('w = 641, h = 361;', f'w = {W}, h = {H};')
    start = source.index('    // Shift a tiled pattern')
    end = source.index('    copy.bufferOffset = k * w * h * 4;', start)
    source = source[:start] + '''    if (k == 0) {
      auto* in = std::fopen(argv[2], "rb");
      REQUIRE(in && std::fread(data, w * h * 4, 2, in) == 2);
      REQUIRE(std::fclose(in) == 0);
    }
''' + source[end:]
    start = source.index('  zerofg::Interpolator::HudPlanes overlay')
    end = source.index('  REQUIRE(vkEndCommandBuffer(cmd)', start)
    source = source[:start] + '''  // The flash return continues B -> white -> B in one command buffer.
  int slot = 0;
  if (argv[4][0] == '1') {
    auto previous = images[1];
    previous.sequence = 1;
    images[0].sequence = 2;
    images[1].sequence = 3;
    REQUIRE(fg->Interpolate(cmd, 0, previous, images[0], 0.5f, images[2]) == zerofg::Status::kSuccess);
    barrier();
    slot = 1;
  }
  const int factor = argv[3][0] - '0';
  REQUIRE(factor >= 2 && factor <= 4);
  for (int k = 0; k < factor - 1; ++k) {
    const float phase = float(k + 1) / float(factor);
    REQUIRE(fg->Interpolate(cmd, slot + k, images[0], images[1], phase, images[2]) == zerofg::Status::kSuccess);
    barrier();
    copy.bufferOffset = (k + 2) * w * h * 4;
    vkCmdCopyImageToBuffer(cmd, images[2].image, images[2].layout, buffer, 1, &copy);
    barrier();
  }
''' + source[end:]
    replace('  REQUIRE(std::memcmp(frames, frames + 2 * w * h, w * h * 4) != 0);', '')
    replace('std::fwrite(frames, w * h * 4, 4, out) == 4',
            'std::fwrite(frames, w * h * 4, factor - 1, out) == size_t(factor - 1)')
    replace('  REQUIRE(picture_fills == (hud ? 3u : 1u));', '')
    if trace:
        trace_fixture(replace)
    return source


def compile_check(folder, temp, name, *, layer_repair=False):
    from export_zerofg import verify_tree

    cache = (folder / 'CMakeCache.txt').read_text()
    paths = dict(re.findall(r'^([A-Z_]+):(?:FILEPATH|PATH)=(.+)$', cache, re.M))
    fg = Path(paths['FG_DIR'])
    pin = json.loads(Path(__file__).with_name('zerofg.json').read_text())
    if name == 'candidate':
        verify_tree(fg, pin, patched=True, layer_repair=layer_repair)
    source = (fg / 'tools/df_check.cc').read_bytes()
    if hashlib.sha256(source).hexdigest() != pin['inputs']['tools/df_check.cc']:
        raise ValueError('ZeroFG fixture differs from the reviewed source')
    src, binary = temp / (name + '.cc'), temp / name
    src.write_text(fixture(source.decode(), name == 'candidate'))
    subprocess.run([paths['CMAKE_CXX_COMPILER'], '-std=c++17', '-O2', '-I', fg / 'include',
                    '-I', paths['ZEROFG_VULKAN_HEADERS_DIR'], src, folder / 'zerofg/libzerofg.a',
                    '-lvulkan', '-o', binary], check=True)
    return binary


def render(binary, frames, compat, warm, *, probe=None):
    from host_check import run

    src, dst = binary.with_suffix('.input'), binary.with_suffix('.output')
    with src.open('wb') as file:
        for image in (frames[0], frames[-1]):
            image.tofile(file)
    factor = len(frames)-1
    flags = ['--compat'] if compat else []
    dst.unlink(missing_ok=True)
    mode = str(int(warm)) if probe is None else {'declared': '2', 'before': '3', 'after': '4', 'nearest': '5'}[probe]
    run(binary, [dst, src, str(factor), mode, *flags], 0, validation=True)
    raw = np.fromfile(dst, 'u1')
    if binary.name == 'candidate':
        raw, trace = raw[:-28*4], diagnostics(raw[-28*4:])
    else:
        trace = {}
    return raw.reshape(factor-1, H, W, 4)[..., :3], trace


def neighbors(mask):
    h, w = mask.shape
    border = np.pad(mask, 1)
    near = np.zeros_like(mask)
    for y in range(3):
        for x in range(3):
            if (x, y) != (1, 1):
                near |= border[y:y+h, x:x+w]
    return near


def compare(reference, img, target, endpoints=None):
    truth = target[..., :3].astype(np.int16)
    old, new = abs(truth-reference), abs(truth-img)
    a, b = old.max(axis=2) >= 64, new.max(axis=2) >= 64
    near_a, near_b = neighbors(a), neighbors(b)
    iso_a, iso_b = a & ~near_a, b & ~near_b
    diff = (new-old).mean(axis=2)
    h, w = diff.shape
    y, x = np.arange(0, h, 32), np.arange(0, w, 32)

    def totals(field):
        return np.add.reduceat(np.add.reduceat(field, y, 0), x, 1)

    area = np.minimum(h-y, 32)[:, None] * np.minimum(w-x, 32)[None, :]
    tiles = totals(diff)/area
    ty, tx = np.unravel_index(tiles.argmax(), tiles.shape)
    edge = np.zeros((h, w), dtype=bool)
    edge[:-1, :-1] = np.maximum(abs(truth[1:, :-1] - truth[:-1, :-1]),
                                abs(truth[:-1, 1:] - truth[:-1, :-1])).max(axis=2) >= 40
    motion = edge.copy()
    if endpoints is not None:
        first, last = endpoints
        motion &= abs(first.astype(np.int16)-last).max(axis=2) >= 12
    active = totals(motion)
    per_edge = totals(motion*diff)/np.maximum(active, 1)
    # Avoid treating one changing pixel as a whole boundary.
    moving = active >= 32
    return dict(old_mae=old.mean(), mae=new.mean(),
                fixed=int((a & ~b).sum()), introduced=int((b & ~a).sum()),
                isolated_before=int(iso_a.sum()), isolated_after=int(iso_b.sum()),
                fixed_isolated=int((iso_a & ~b).sum()), introduced_isolated=int((iso_b & ~a).sum()),
                cleared_neighborhood=int((iso_a & ~b & ~near_b).sum()),
                spoiled_neighborhood=int((iso_b & ~a & ~near_a).sum()),
                worst_tile=tiles[ty, tx], tile_x=x[tx], tile_y=y[ty],
                edge_delta=diff[edge].mean() if edge.any() else None,
                moving_edge_delta=diff[motion].mean() if motion.any() else None,
                worst_moving_edge=per_edge[moving].max() if moving.any() else None)


def check_decision(row, baseline):
    """An edit has a copy policy. A sustained pan has an actual withheld target."""
    name = row['case']
    edits = {'wide_edit', 'lift_edit', 'thin_edit'}
    if name in edits | {'covered_edit', 'stopped', 'steady'} or name.startswith('periodic_'):
        if not row['copy_B']:
            raise AssertionError(('expected the safe endpoint', row))
    if row['cut'] and not row['copy_B']:
        raise AssertionError(('cut without a copy', row))
    if name.startswith('periodic_') and not row['ambiguous']:
        raise AssertionError(('missed camera tie', row))
    if row['backend'] == 'Auto' and name in {'fast', 'slats'}:
        if row['copy_A'] or row['copy_B'] or row['mae'] >= 24:
            raise AssertionError(('expected coherent motion', row))
    if name in {'flash', 'flash_recover'} and (row['copy_A'] or row['copy_B'] or row['mae'] >= 32):
        raise AssertionError(('lost the light pulse', row))
    if name in {'center', 'panel'} and row['mae'] >= 10:
        raise AssertionError(('layer or HUD regression', row))
    if baseline and row['changed']:
        if name not in edits | {'fast', 'slats'}:
            raise AssertionError(('unexpected change to a control', row))
        if row['mae'] >= row['old_mae'] or row['fixed'] <= row['introduced']:
            raise AssertionError(('no paired improvement', row))


def check_cut_batches(first, last, ordinary, cut, nearest, declared):
    """Cross-check actual output bytes and the GPU decision word for each opt-in."""
    routed, near_trace = nearest
    held, hold_trace = declared
    if near_trace['cut'] != cut:
        raise AssertionError('nearest changed the cut detector')
    if not hold_trace['cut'] or len(held) != len(ordinary) or any(not np.array_equal(img, first) for img in held):
        raise AssertionError('declared switch at B did not hold A')
    factor = len(ordinary) + 1
    for j, (actual, ref) in enumerate(zip(routed, ordinary, strict=True), 1):
        endpoint = first if 2 * j <= factor else last
        if not np.array_equal(actual, endpoint if cut else ref):
            raise AssertionError(('nearest changed an ordinary phase or chose the wrong endpoint', j, factor))


def check(candidate, control):
    for compat in (False, True):
        for name, frames in make_cases():
            first, last = frames[0][..., :3], frames[-1][..., :3]
            factor = len(frames)-1
            warm = name == 'flash_recover'
            previous = render(control, frames, compat, warm)[0] if control else [last]*(factor-1)
            source = hashlib.sha256(frames[0].tobytes() + frames[-1].tobytes()).hexdigest()
            results, trace = render(candidate, frames, compat, warm)
            if name in {'fast', 'stopped', 'covered_edit', 'panel'}:
                nearest = render(candidate, frames, compat, False, probe='nearest')
                declared = render(candidate, frames, compat, False, probe='declared')
                check_cut_batches(first, last, results, trace['cut'], nearest, declared)
            if name == 'covered_edit' and factor == 2:
                # Neighbouring floats use the midpoint warp. Independent
                # batches keep the readback to one cut reduction per run.
                for probe, target in (('before', first), ('after', last)):
                    edge, decision = render(candidate, frames, compat, False, probe=probe)
                    if not decision['cut'] or not np.array_equal(edge[0], target):
                        raise AssertionError(('lost raw phase around the midpoint', probe))
            for p, (img, ref, truth) in enumerate(zip(results, previous, frames[1:-1], strict=True), 1):
                a, b = np.array_equal(first, img), np.array_equal(last, img)
                row = dict(case=name, backend='Compat' if compat else 'Auto', factor=factor, warm=int(warm),
                           phase=p, copy_A=int(a), copy_B=int(b), changed=int(not np.array_equal(img, ref)),
                           input_sha256=source, rgb_sha256=hashlib.sha256(img.tobytes()).hexdigest(),
                           **trace, **compare(ref, img, truth, (first, last)))
                print(row['backend'], name, factor, p, 'A' if a else 'B' if b else '-',
                      f"cut={row['cut']} votes={row['support']}/{row['landings']}",
                      f"{row['old_mae']:.2f}", f"{row['mae']:.2f}", flush=True)
                check_decision(row, control is not None)
                yield row


def main():
    if not __debug__:
        raise SystemExit("Run without -O so all checks execute")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--baseline', type=Path,
                        help='previous trusted probe build with the same fixture (default reference is frame B)')
    parser.add_argument('--layer-repair', action='store_true', help='check the opt-in layer export')
    parser.add_argument('--expect-identical', action='store_true',
                        help='require default pixel parity with the immediately preceding build')
    parser.add_argument('--report', type=Path)
    args = parser.parse_args()
    if args.expect_identical and not args.baseline:
        parser.error('--expect-identical requires --baseline')
    with tempfile.TemporaryDirectory(dir=args.build) as work:
        temp = Path(work)
        candidate = compile_check(args.build, temp, 'candidate', layer_repair=args.layer_repair)
        baseline = compile_check(args.baseline, temp, 'control') if args.baseline else None
        rows = list(check(candidate, baseline))
    if args.expect_identical:
        if any(r['changed'] for r in rows):
            raise AssertionError('default output changed')
    elif baseline:
        for backend in ('Auto', 'Compat'):
            changed = [r for r in rows if r['backend'] == backend and r['changed']]
            if not changed or sum(r['isolated_after'] - r['isolated_before'] for r in changed) > 0:
                raise AssertionError(f'Check the baseline and isolated outliers for {backend}')
    if args.report:
        with args.report.open('w', newline='') as file:
            writer = csv.DictWriter(file, fieldnames=list(rows[0]))
            writer.writeheader()
            writer.writerows(rows)


if __name__ == '__main__':
    main()
