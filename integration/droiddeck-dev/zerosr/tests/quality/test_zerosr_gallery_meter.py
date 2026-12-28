"""Compare the browser's local patch readings with the offline measurements."""

import json
import shutil
import subprocess
import sys
import unittest
from pathlib import Path

try:
    import numpy as np
except ImportError:
    np = None

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "temporal_bench/zerosr_gallery_meter.js"
NODE = shutil.which("node")
if np is not None:
    sys.path.insert(0, str(ROOT / "temporal_bench"))
    try:
        import surface_tiles
    finally:
        sys.path.pop(0)


@unittest.skipUnless(NODE, "Node required for JavaScript tests")
class GalleryMeter(unittest.TestCase):
    def javascript(self, body, data=None):
        result = subprocess.run(
            [NODE, "-e", SCRIPT.read_text(encoding="utf-8") + "\n" + body],
            input=json.dumps(data),
            text=True,
            check=False,
            capture_output=True,
            timeout=15,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        return json.loads(result.stdout)

    def test_link_bounds_and_malformed_inputs(self):
        good = ["0,0,1920,1080", "1912,1072,1920,1080", "947,713,970,749"]
        bad = [
            "1,1,8,12",
            "0,0,8,7",
            "0,0,1921,1080",
            "0,0,1920,1081",
            "900,100,70,70",
            "1,1,12,12,12",
            "4.0,5,13,17",
            "-1,0,12,12",
            "1,,11,11",
            "NaN,0,9,9",
            "0,0,9,9#",
            None,
        ]
        result = self.javascript(
            """const args = JSON.parse(require('fs').readFileSync(0))
            console.log(JSON.stringify(args.map(patchMeter.parse)))""",
            good + bad,
        )
        self.assertEqual(
            result[: len(good)], [list(map(int, s.split(","))) for s in good]
        )
        self.assertEqual(result[len(good) :], [None] * len(bad))

    @unittest.skipIf(np is None, "NumPy required")
    def test_inspection_and_fractional_grid(self):
        rng = np.random.default_rng(9323)
        samples, expected = [], []
        for w, h in [(8, 8), (23, 36), (112, 61), (48, 36)]:
            pixels = rng.integers(0, 256, (h, w, 4), dtype="u1")
            y = pixels[..., :3].astype("f4") @ np.array([0.25, 0.5, 0.25])
            hp = y[1:-1, 1:-1] - 0.25 * (
                y[2:, 1:-1] + y[:-2, 1:-1] + y[1:-1, 2:] + y[1:-1, :-2]
            )
            fine = np.sqrt(np.mean(hp**2))
            for sw, sh in [(1280, 720), (1136, 639), (960, 540)]:
                if sw == 1280:
                    crop = np.repeat(pixels[None, ..., :3], 8, axis=0)
                    reported = surface_tiles.inspection(crop)
                    self.assertAlmostEqual(fine, reported[4], places=5)
                    grid = reported[5]
                elif sw == 960:
                    # At exactly 2x the sine column vanishes.
                    a, b = (n // 2 for n in hp.shape)
                    cells = hp[: 2 * a, : 2 * b].reshape(a, 2, b, 2).mean((0, 2))
                    grid = np.sqrt(np.mean(cells**2))
                else:
                    p = surface_tiles.columns(sw, 1920, w - 2)
                    q = surface_tiles.columns(sh, 1080, h - 2)
                    projected = q.T @ hp @ p
                    projected[0, 0] = 0
                    grid = np.sqrt((projected**2).sum() / hp.size)
                samples.append([pixels.ravel().tolist(), w, h, sw, sh])
                expected.append([grid, fine])
        result = self.javascript(
            """const cases = JSON.parse(require('fs').readFileSync(0))
            console.log(JSON.stringify(cases.map(args => {
                const {grid, fine} = patchMeter.measure(...args)
                return [grid, fine]
            })))""",
            samples,
        )
        np.testing.assert_allclose(result, expected, atol=0.00001, rtol=0)

    def test_scrubbing_replay_and_route_changes(self):
        result = self.javascript(
            """const seq = patchMeter.sequence()
            let reads = 0
            function step(i, id = 'same') {
                return seq.visit(id, i, () => {
                    reads++
                    const a = new Uint8Array(8 * 8 * 4)
                    // A quarter-code change. Counting the 7 -> 0 seam
                    // or omitting the outer edge would change the result.
                    for (let j = 0; j < 8; j++) a[4 * j] = i
                    return [a, 8, 8, 1280, 720]
                })
            }
            const partial = [4, 5, 6, 7, 0, 1, 2, 0, 4].map(i => step(i))
            const full = step(3)
            const replay = step(6)
            const switched = step(4, 'new')
            seq.reset()
            const reset = step(0, 'new')
            let bad = 0
            for (const i of [-1, .5, NaN, 8]) {
                try { step(i) } catch (e) { if (e instanceof RangeError) bad++ }
            }
            console.log(JSON.stringify({partial, full, replay, switched, reset, reads, bad}))"""
        )
        self.assertEqual(result["reads"], 10)
        self.assertEqual(result["bad"], 4)
        self.assertTrue(all(f["summary"] is None for f in result["partial"]))
        self.assertEqual(result["full"]["count"], 8)
        self.assertAlmostEqual(result["full"]["summary"]["change"], 0.25 / 8**0.5)
        self.assertEqual(result["full"]["summary"], result["replay"]["summary"])
        self.assertNotEqual(result["full"]["fine"], result["replay"]["fine"])
        for key in ("switched", "reset"):
            self.assertIsNone(result[key]["summary"])
            self.assertEqual(result[key]["count"], 1)

    @unittest.skipIf(np is None, "NumPy required")
    def test_burst_matches_offline_inspection(self):
        pixels = np.random.default_rng(72).integers(0, 256, (8, 36, 23, 4), dtype="u1")
        expected = surface_tiles.inspection(pixels[..., :3])
        results = self.javascript(
            """const frames = JSON.parse(require('fs').readFileSync(0, 'utf8'))
            const seq = patchMeter.sequence()
            const results = []
            for (const order of ['01234567', '76543210', '37510264', '42063175']) {
                let item
                for (const ch of order)
                    item = seq.visit(order, +ch, () => [frames[+ch], 23, 36, 1280, 720])
                results.push([item.summary.fine, item.summary.grid, item.summary.change])
            }
            console.log(JSON.stringify(results))""",
            pixels.reshape(8, -1).tolist(),
        )
        for result in results:
            np.testing.assert_allclose(result, [expected[i] for i in (0, 1, 3)], atol=0.00001, rtol=0)

    def test_plane_and_periodic_structure(self):
        result = self.javascript(
            """const cases = []
            for (const mode of ['flat', 'gradient', 'grid']) {
                const pixels = []
                for (let y = 0; y < 20; y++) for (let x = 0; x < 20; x++) {
                    const a = mode === 'flat' ? 15 :
                        mode === 'gradient' ? 20 + 2*x + 3*y : 100 + (x % 3 === 1 ? 6 : 0)
                    pixels.push(a, a, a, 255)
                }
                cases.push(patchMeter.measure(pixels, 20, 20, 1280, 720))
            }
            console.log(JSON.stringify(cases))"""
        )
        self.assertEqual(result[:2], [{"grid": 0, "fine": 0}] * 2)
        self.assertGreater(result[2]["fine"], 1)
        self.assertAlmostEqual(result[2]["grid"], result[2]["fine"])


if __name__ == "__main__":
    unittest.main()
