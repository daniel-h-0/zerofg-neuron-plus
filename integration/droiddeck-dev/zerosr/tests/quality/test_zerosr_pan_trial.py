"""Keep the nine-sheet moving comparisons tied to their inputs and replays."""

import copy
import hashlib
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
        import pan_fit as fit
    finally:
        sys.path.pop(0)


def stamp(tag):
    return hashlib.sha256(str(tag).encode()).hexdigest()


def sample(case, ref):
    # Fixture with valid metrics, shapes and phases. Only the Full control
    # uses the original tracker, whose decisions can differ from R8.
    row = {k: ref[k] for k in ("case", "truth", "source", "inputs")}
    row.update(
        results={},
        checks={},
        trial_replies=stamp(("reply", case)),
        clips={k: stamp((case, "strip", k)) for k in fit.TRIALS}
        if case[0] in fit.view.PATCHES
        else {},
    )
    for k in fit.ROUTES:
        base = ref["results"]["full" if k == "full" else "gpu"]
        result = {"phase": base["phase"], "picture": stamp((case, k))}
        if k in fit.VERIFY:
            row["checks"][k] = result
        row["results"][k] = dict(result, metrics=ref["results"]["gpu"]["metrics"])
    return row


@unittest.skipIf(np is None, "NumPy required")
class TrialMotion(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = fit.view.EVIDENCE
        cls.refs = fit.lookup(cls.folder)
        cls.data = {
            "validation": fit.pan.VALIDATION,
            "parent": fit.pan.digest(cls.folder / "natural-motion-27.json"),
            "files": {k: stamp(("binary", k)) for k in fit.BINARIES},
            "weights": {k: stamp(("header", k)) for k in fit.WEIGHTS},
            "rows": [sample(case, cls.refs[case]) for case in fit.scores.schedule()],
        }

    def test_require_all_72_distinct_trials_and_fixed_controls(self):
        rows = fit.audit(self.data, self.folder)
        self.assertEqual(len(rows), 72)
        src = self.data["rows"]
        for broken in (
            {"rows": src[:-1]},
            {"rows": src[::-1]},
            {"validation": stamp(0)},
            {"weights": dict.fromkeys(fit.WEIGHTS, stamp(1))},
            {"files": dict.fromkeys(fit.BINARIES, stamp(2))},
            {"rows": [dict(src[0], trial_replies=src[1]["trial_replies"]), *src[1:]]},
        ):
            with self.assertRaises(ValueError):
                fit.audit({**self.data, **broken}, self.folder)
        ref = {**self.data, "meta": {"pilot": False}}
        with patch.object(fit.bank, "validate"):
            self.assertEqual(rows, fit.audit(self.data, self.folder, reference=ref))
            for changed in [
                {"meta": {"pilot": True}},
                {"weights": dict(ref["weights"], gpu=stamp(3))},
                {"files": dict(ref["files"], trial_worker=stamp(4))},
            ]:
                with self.assertRaises(ValueError):
                    fit.audit(self.data, self.folder, reference={**ref, **changed})

    def test_replay_independence(self):
        case = (1, 4, False, True)
        ref = self.refs[case]
        source = sample(case, ref)
        for bad in [
            {"case": [1, 4, 0, True]},
            {"source": stamp(1)},
            {"trial_replies": ref["inputs"]["replies"]},
            {"checks": {}},
            {"clips": {}},
        ]:
            with self.assertRaises(ValueError):
                fit.verify({**source, **bad}, case, ref)
        for k in fit.VERIFY:
            changed = copy.deepcopy(source)
            changed["checks"][k]["picture"] = stamp(9)
            with self.assertRaisesRegex(ValueError, "replays disagree"):
                fit.verify(changed, case, ref)
        for k in fit.TRIALS:
            changed = copy.deepcopy(source)
            for section in ("checks", "results"):
                changed[section][k]["phase"] = source["results"]["full"]["phase"]
            with self.assertRaisesRegex(ValueError, "changed phase"):
                fit.verify(changed, case, ref)
            changed = copy.deepcopy(source)
            for section in ("checks", "results"):
                changed[section][k]["picture"] = source["results"][
                    k.removeprefix("trial_")
                ]["picture"]
            with self.assertRaisesRegex(ValueError, "unchanged"):
                fit.verify(changed, case, ref)

    def test_strips_are_lossless_and_indivisible(self):
        rng = np.random.default_rng(4809)
        shape = (fit.view.COUNT, fit.view.HEIGHT, fit.view.WIDTH)
        ref = rng.integers(256, size=shape[1:], dtype="u1")
        layers = rng.integers(256, size=(8, *shape), dtype="u1")
        code = fit.view.encode(layers, ref)
        np.testing.assert_array_equal(fit.view.decode(code, ref, 8), layers)
        with self.assertRaises(ValueError):
            fit.view.decode(code, ref)
        with self.assertRaises(ValueError):
            fit.view.encode(layers[:7], ref)
        case = (1, 4, False, True)
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            movies = fit.Trials(folder, copy.deepcopy(self.data), self.folder)
            row = movies.rows[case]
            clips = {
                k: np.repeat(layers[6 + j : 7 + j], len(fit.view.PATCHES[1]), axis=0)
                for j, k in enumerate(fit.TRIALS)
            }
            row["clips"] = {k: fit.digest(v) for k, v in clips.items()}
            archive = (folder / fit.name(case)).with_suffix(".npz")
            np.savez(archive, **clips)
            meta = dict(row, files=movies.files)
            np.testing.assert_array_equal(movies.read(case, meta, 0), layers[6:])
            for change in [{"files": {}}, {"source": stamp(5)}, {"inputs": {}}]:
                with self.assertRaisesRegex(ValueError, "mismatched R8 replay"):
                    movies.read(case, {**meta, **change}, 1)
            altered = copy.deepcopy(meta)
            altered["results"]["gpu"]["picture"] = stamp(6)
            with self.assertRaisesRegex(ValueError, "mismatched R8 frame"):
                movies.read(case, altered, 0)
            clips["trial_npu"][0, 0, 0, 0] ^= 1
            np.savez(archive, **clips)
            with self.assertRaisesRegex(ValueError, "altered"):
                movies.read(case, meta, 2)


if __name__ == "__main__":
    unittest.main()
