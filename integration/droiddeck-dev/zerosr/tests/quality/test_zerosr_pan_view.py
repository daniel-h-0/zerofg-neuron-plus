"""Lossless, offline viewer of the original, zero and matched rendering paths."""

import copy
import hashlib
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

ROOT = Path(__file__).resolve().parents[2]
if np is not None:
    sys.path.insert(0, str(ROOT / "temporal_bench"))
    try:
        import pan_view as view
    finally:
        sys.path.pop(0)


@unittest.skipIf(np is None, "NumPy required")
class PanViewer(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.refs, cls.controls = view.indexed(view.EVIDENCE)

    def test_coordinates_include_real_neighbors_and_warmup(self):
        motion = view.pan
        self.assertEqual((view.HEIGHT, view.WIDTH, view.COUNT), (62, 74, 21))
        y, x = np.ogrid[:1080, :1920]
        base = ((x * 2 + y * 7) % 251).astype("u1")
        for number in view.PATCHES:
            expected = view.extract(base, number, 0)
            self.assertEqual(expected.shape, (3, 62, 74))
            for step in (11, 12, 19, 20, 31):
                d = motion.travel(number, step)
                img = np.roll(base, d, axis=1)
                np.testing.assert_array_equal(view.extract(img, number, step), expected)
                original = motion.patches(img, d)
                for j, index in enumerate(view.PATCHES[number]):
                    patch = original[divmod(index, motion.COLS)]
                    np.testing.assert_array_equal(expected[j], patch[11:-11, 11:-11])

    def test_lossless_codec_preserves_wraparound_and_repeats(self):
        rng = np.random.default_rng(813)
        reference = rng.integers(0, 256, (view.HEIGHT, view.WIDTH), dtype="u1")
        frames = rng.integers(0, 256, (6, view.COUNT, *reference.shape), dtype="u1")
        frames[:, 0] = 255
        frames[:, 1] = 0
        frames[3] = frames[2]
        frames[0, 4:] = frames[0, 3]
        code = view.encode(frames, reference)
        np.testing.assert_array_equal(view.decode(code, reference), frames)

    def test_auto_and_shared_phase_must_match_their_own_traces(self):
        case = (1, 4, False, True)
        expected = self.refs[case]
        self.assertNotEqual(
            expected["results"]["full"]["phase"], expected["results"]["gpu"]["phase"]
        )
        record = {k: expected[k] for k in ("source", "truth", "inputs", "case")}
        record.update(
            patches=list(view.PATCHES[1]),
            files={k: str(i) * 64 for i, k in enumerate(view.BINARIES)},
        )
        record["results"] = {
            name: copy.deepcopy(
                expected["results"]["full" if name == "full" else "gpu"]
            )
            for name in view.ORDER
        }
        record["checks"] = {k: record["results"][k] for k in view.CHECKS}
        view.verify(record, expected)
        with self.assertRaisesRegex(ValueError, "missing independent"):
            view.verify(dict(record, checks={}), expected)
        for role in view.CHECKS:
            changed = copy.deepcopy(record["checks"])
            changed[role]["picture"] = "a" * 64
            with self.assertRaisesRegex(ValueError, "replays disagree"):
                view.verify(dict(record, checks=changed), expected)
        with self.assertRaisesRegex(ValueError, "reused"):
            view.verify(
                dict(record, files=dict.fromkeys(view.BINARIES, "b" * 64)), expected
            )
        for route in ("special", "matched", "zero", "npu", "gpu"):
            changed = copy.deepcopy(record)
            changed["results"][route]["phase"] = expected["results"]["full"]["phase"]
            with self.assertRaisesRegex(ValueError, "tracking"):
                view.verify(changed, expected)
        for key, value in (
            ("source", "a" * 64),
            ("patches", list(reversed(record["patches"]))),
            ("inputs", {}),
        ):
            with self.assertRaises(ValueError):
                view.verify(dict(record, **{key: value}), expected)

    def test_strip_identity_and_sibling_links(self):
        case = (1, 3, True, False)
        expected = self.refs[case]
        record = {k: expected[k] for k in ("source", "truth", "inputs", "case")}
        record.update(
            patches=list(view.PATCHES[1]),
            files={k: str(i) * 64 for i, k in enumerate(view.BINARIES)},
        )
        record["results"] = {name: expected["results"]["gpu"] for name in view.ORDER}
        record["checks"] = {k: record["results"][k] for k in view.CHECKS}
        strips = {
            name: np.full((3, view.COUNT, 62, 74), i, "u1")
            for i, name in enumerate(view.ORDER)
        }
        strips["reference"] = np.zeros((3, 62, 74), "u1")
        record["digests"] = {
            name: hashlib.sha256(data).hexdigest() for name, data in strips.items()
        }
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            path = folder / "1-3-1-0.npz"

            def emit():
                np.savez_compressed(path, metadata=json.dumps(record), **strips)

            emit()
            stack, ref, meta = view.read(folder, case, 1, expected)
            np.testing.assert_array_equal(stack[:, 0, 1, 1], np.arange(6))
            self.assertEqual(ref.shape, (62, 74))
            self.assertEqual(meta["files"], record["files"])
            strips["npu"][0, 0, 0, 0] ^= 1
            emit()
            with self.assertRaisesRegex(ValueError, "altered"):
                view.read(folder, case, 1, expected)
            with patch.object(view, "pack", return_value={"ref": "embedded"}) as pack:
                compact = view.build(folder, self.refs, compact=True)
                self.assertEqual(pack.call_count, len(view.COMPACT))
                self.assertNotIn("panel.html", compact)
                self.assertNotIn('href="ratios.html"', compact)
                self.assertIn("const hasTrials=false", compact)
                self.assertNotIn("@@CLIPS@@", compact)
                self.assertNotIn("fetch(", compact)
                full = view.build(folder, self.refs, gallery=True)
                self.assertIn('href="panel.html"', full)
                self.assertIn('href="original.html"', full)
                self.assertIn('href="ratios.html"', full)
                self.assertIn('href="clips.html"', full)
                self.assertIn("DecompressionStream", full)
                extended = view.build(folder, self.refs, trials=object())
                self.assertIn("const hasTrials=true", extended)
                self.assertNotIn("@@TRIALS@@", extended)
                with (
                    patch.object(view, "pack", return_value={"ref": "</script>"}),
                    self.assertRaises(ValueError),
                ):
                    view.build(folder, self.refs)


if __name__ == "__main__":
    unittest.main()
