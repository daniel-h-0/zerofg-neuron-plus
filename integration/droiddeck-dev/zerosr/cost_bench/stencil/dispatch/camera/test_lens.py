"""Check the camera pruning bound, lane order, vote capture and paired statistics."""
import json
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lens_probe as probe
from lens_report import ARMS, HERE, audit, halo_report
import scores


def fixtures():
    refs = scores.reference('descriptor', 'system', 1080)
    for r, i, phase in scores.ordered_schedule('descriptor', 1080, refs, 4):
        pair, start, n, _, a, b, ref = refs[i, phase]
        for slot in range(4):
            name = halo_report.order(i, r, slot, ARMS)
            elapsed = 10 + ((-2, 1, 3, -6)[r] if name == 'rows' else 0)
            values = (8, 1080, i, r, pair, start, n, phase, int(r == 3), slot, name, a, b, ref, ref,
                      0, 0, 0, elapsed)
            yield dict(zip(scores.FIELDS['shaders'], map(str, values), strict=True))


class Camera(unittest.TestCase):
    def test_overlap_bound_and_strict_half(self):
        for w, h, rejected, visits, saved in ((40, 23, 162, 353636, 64508),
                                             (30, 17, 328, 159786, 58964),
                                             (24, 24, 268, 197136, 62152)):
            area = [max(0, w - abs(dx)) * max(0, h - abs(dy))
                    for dx in range(-12, 13) for dy in range(-12, 13)]
            discard = [v for v in area if 2 * v < w * h]
            self.assertEqual((len(discard), sum(area), sum(discard)), (rejected, visits, saved))
            if h == 24:
                self.assertEqual(area.count(w * h // 2), 12)

    def test_duo_indices_and_unchanged_addition_order(self):
        # Compare the old and new loop bounds directly, including partial
        # 64-wide rows and cases where a shift lies outside the picture.
        for w, h in ((40, 23), (30, 17), (24, 24), (13, 31), (1, 1), (9, 5)):
            indices = []
            for group in range(625):
                if group >= 13 * 25:
                    continue
                row, j = divmod(group, 13)
                dy = row - 12
                begin, stop = max(-dy, 0) * w, (h - max(dy, 0)) * w
                for col in (2 * j, 2 * j + 1):
                    if col >= 25:
                        continue
                    dx = col - 12
                    indices.append(row * 25 + col)
                    ordinary = [p for p in range(w * h) if 0 <= p % w + dx < w and 0 <= p // w + dy < h]
                    self.assertEqual(len(ordinary), max(0, w - abs(dx)) * max(0, h - abs(dy)))
                    if 2 * len(ordinary) < w * h:
                        continue
                    reduced = [p for p in range(begin & ~63, stop) if p >= begin and 0 <= p % w + dx < w]
                    self.assertEqual(ordinary, reduced)
                    self.assertEqual((begin & ~63) % 64, 0)
            self.assertEqual(indices, list(range(625)))

    def test_vote_and_host_receipts(self):
        modules = probe.receipt()
        self.assertEqual(tuple(modules), ARMS)
        self.assertEqual(len(set(modules.values())), 4)
        manifest = HERE / 'lens.sha256'
        self.assertEqual(probe.build.digest(manifest), probe.PACKET)
        old = (HERE.parent / 'vote.sha256').read_text().splitlines()
        self.assertEqual([s for s in manifest.read_text().splitlines() if '  fg-' not in s],
                         [s for s in old if '  fg-' not in s])
        path = HERE / 'lens-software.json'
        self.assertEqual(probe.build.digest(path), 'a987b8e2c0360940557fbb40f4c5c8eca22068179376edff6d4efef410ba61db')
        data = json.loads(path.read_text())
        self.assertEqual(sum(r['rounds'] * r['phases'] for r in data), 1362)
        self.assertEqual(sum(r['audit']['votes'] for r in data if 'audit' in r), 53750)
        for h in (80, 67):
            self.assertEqual([r['mode'] for r in data if r['height'] == h],
                             ['DIRECT', 'COMPAT', 'PACKED', 'TRANSFER'])

    def test_hardware_results(self):
        path = HERE / 'lens-results.json'
        self.assertEqual(probe.build.digest(path), 'ff24278f4184684cbc3557d409203548b9aebf394f1d7a7a720a6692d31491f5')
        data = json.loads(path.read_text())
        self.assertEqual(sum(r['rounds'] * r['phases'] for r in data), 1680)
        self.assertEqual([(r['driver'], r['height']) for r in data],
                         [(d, h) for d in ('system', 'turnip') for h in (720, 1080)])
        for name, warm, averaged in zip(ARMS[1:], (344, 353, 378), (199, 198, 210), strict=True):
            costs = [r[name]['all'] for r in data]
            self.assertEqual(sum(s['pairs'] for s in costs), 424)
            self.assertEqual(sum(s['faster'] for s in costs), warm)
            self.assertEqual(sum(s['four_round_faster'] for s in costs), averaged)
        for row in data:
            for key in ('first', 'paired', 'retry', 'four_round_paired', 'ordinary_first', 'trial_first'):
                self.assertLess(row['duo']['all'][key], 0)
            self.assertTrue(all(row['duo'][str(k)]['paired'] < 0 for k in (2, 3, 4)))
        self.assertGreater(data[1]['rows']['all']['ordinary_first'], 0)
        self.assertLess(data[3]['limit']['all']['paired'], data[3]['duo']['all']['paired'])

    def test_reject_vote_corruption(self):
        full = [int(i >= 15 or i % 3 == 0) for i in range(53)]
        lines = [f'camera {i} 0 {flag} 0 {162 * flag} 42' for i, flag in enumerate(full)]
        self.assertEqual(audit(lines, 720)['full_sets'], 43)
        for broken in (lines[1:], lines[::-1], [lines[1], *lines[1:]],
                       ['camera 0 0 0 0 0 42', *lines[1:]], ['camera 0 0 1 1 162 42', *lines[1:]],
                       ['camera 0 0 1 0 328 42', *lines[1:]], ['camera 0 0 1 0 162 -1', *lines[1:]]):
            with self.assertRaises(ValueError):
                audit(broken, 720)

    def test_complete_pair_scores(self):
        def check(rows):
            return halo_report.score(rows, 'system', 1080, arms=ARMS, periods=True)

        rows = list(fixtures())
        costs = check(rows)['rows']['all']
        self.assertEqual((costs['pairs'], costs['first'], costs['paired'], costs['retry']), (106, -2, 2, -6))
        self.assertEqual((costs['four_round_paired'], costs['four_round_faster']), (-1, 53))
        for key in ('ref', 'changed', 'arm', 'abandon', 'maximum', 'slot', 'phase', 'ms'):
            broken = [{**rows[0], key: '0' if key == 'ms' else '123'}, *rows[1:]]
            with self.subTest(key=key), self.assertRaises(ValueError):
                check(broken)


if __name__ == '__main__':
    unittest.main()
