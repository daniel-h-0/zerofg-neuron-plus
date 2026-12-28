"""Check independent HUD/edge controls, reversible shader receipts and paired timing logic."""
import json
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import short
from edge_report import score
from tap_probe import ARMS, HERE, MODS, PACKET, PATCHES, build
from tap_report import profile
from test_edge_report import sample


class TestTap(unittest.TestCase):
    def test_modules_and_control_receipts(self):
        self.assertEqual(build.digest(HERE / 'tap.sha256'), PACKET)
        self.assertEqual(build.digest(HERE / 'tap-modules.json'), MODS)
        for name, expected in PATCHES.items():
            self.assertEqual(build.digest(HERE / f'tap-{name}.patch'), expected)
        data = json.loads((HERE / 'tap-modules.json').read_text())
        self.assertEqual(tuple(data), ARMS)
        self.assertEqual(len({v for stages in data.values() for v in stages.values()}), 16)
        prior = json.loads((HERE / 'edge-modules.json').read_text())
        self.assertEqual(data['whole'], prior['whole'])
        first = (HERE / 'edge.sha256').read_text().splitlines()
        second = (HERE / 'tap.sha256').read_text().splitlines()
        self.assertEqual([s for s in first if '  fg-' not in s], [s for s in second if '  fg-' not in s])
        self.assertTrue(all(a != b for a, b in zip(first[1:3], second[1:3], strict=True)))

    def test_host_and_small_route_results(self):
        path = HERE / 'tap-software.json'
        self.assertEqual(build.digest(path), 'a831214b21fc078728f5611c7e0ec3447f022879163b27266389f0d5c0c42cd4')
        data = json.loads(path.read_text())
        prior = json.loads((HERE / 'edge-software.json').read_text())
        for a, b in zip(data[:2], prior, strict=True):
            self.assertEqual(a['digest_without_timings'], b['digest_without_timings'])
        self.assertEqual(sum(r['quality']['phases'] for r in data[:2]), 217)
        self.assertEqual(sum(r['rounds'] * r['phases'] for r in data[2:]), 1152)
        for h in (67, 80):
            self.assertEqual([r['mode'] for r in data[2:] if r['height'] == h],
                             ['DIRECT', 'COMPAT', 'PACKED', 'TRANSFER'])

    def test_hardware_holds_pixels_but_adds_cost(self):
        path = HERE / 'tap-results.json'
        self.assertEqual(build.digest(path), '3c5f4a586b456b62617914126c06aea022e8812c92f7507c2277281c0eb689a9')
        data = json.loads(path.read_text())
        prior = json.loads((HERE / 'edge-results.json').read_text())
        for row, ref in zip(data, prior, strict=True):
            for key in ('driver', 'height', 'pairs', 'rounds', 'digest_without_timings', 'quality'):
                self.assertEqual(row[key], ref[key])
        for name, warm, all_passes in zip(ARMS[1:], (4, 81, 1), (1, 19, 1), strict=True):
            results = [row[name]['all'] for row in data]
            self.assertEqual(sum(t['warm']['pairs'] for t in results), 468)
            self.assertEqual(sum(t['warm']['faster'] for t in results), warm)
            self.assertEqual(sum(t['faster_averaged'] for t in results), all_passes)
            for t in results:
                self.assertGreater(t['averaged'], 0)
                for key in ('first', 'warm', 'retry'):
                    self.assertGreater(t[key]['paired'], 0)
                for key in ('ordinary_first', 'trial_first'):
                    self.assertGreater(t['warm'][key], 0)

    def test_shortcuts_and_problem_clips(self):
        for name, expected in short.PATCHES.items():
            self.assertEqual(build.digest(HERE / f'short-{name}.patch'), expected)
        self.assertEqual(build.digest(HERE / 'short-modules.json'), short.MODULES)
        stages = json.loads((HERE / 'short-modules.json').read_text())
        self.assertEqual(stages['ahead'], json.loads((HERE / 'tap-modules.json').read_text())['ahead'])
        self.assertEqual(stages['control'], json.loads((HERE / 'modules.json').read_text())['control'])
        self.assertEqual(len({v for group in stages.values() for v in group.values()}), 24)
        path = HERE / 'short.json'
        self.assertEqual(build.digest(path), 'c0dc7068c989b0ff6bfc3dd55acf3e84c232ae6ecc47f02814dad771d103e62e')
        data = json.loads(path.read_text())
        self.assertEqual(data['new']['cached']['hud'], 3)
        self.assertEqual(data['new']['ahead']['frames'], 150)
        self.assertEqual(data['real']['ahead']['frames'], 240)
        self.assertEqual(data['real']['foot']['regressed']['f_level_r1'], [104, 312])
        self.assertEqual(data['real']['axis']['regressed']['h1_r1'], [14, 0])

    def test_first_warm_and_retry_counts(self):
        for h in (720, 1080):
            rows = list(sample(h))
            for row in rows:
                row['ms1'] = (5, 10, 10, 11)[row['round']]
            result = score(rows, 'system', h, profile=profile)
            first, second = result['still']['all'], result['texel']['all']
            self.assertEqual([first[k]['paired'] for k in ('first', 'warm', 'retry')], [-3, 2, 3])
            self.assertEqual(first['averaged'], 1)
            self.assertEqual(first['faster_averaged'], 0)
            count = 64 if h == 720 else 53
            self.assertEqual(first['warm']['pairs'], 2 * count)
            self.assertEqual(second['faster_averaged'], count)
            self.assertEqual(second['warm']['faster'], 2 * count)
            self.assertEqual(second['warm']['ordinary_first'], -3)
            self.assertEqual(second['warm']['trial_first'], -3)
            self.assertEqual(sum(result['texel'][str(n)]['warm']['pairs'] for n in (2, 3, 4)), 2 * count)


if __name__ == '__main__':
    unittest.main()
