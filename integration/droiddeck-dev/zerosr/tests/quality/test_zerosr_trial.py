"""ZeroSR recorded ratio comparisons must come from the same render bank."""

import copy
import json
import math
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

BENCH = Path(__file__).resolve().parents[2] / "temporal_bench"
if np is not None:
    sys.path.insert(0, str(BENCH))
    try:
        import network_bank as networks
        import trial_bank as b
        import trial_view as view
    finally:
        sys.path.pop(0)


def fixture(pilot):
    rows = []
    for case in b.cases(pilot):
        c, j, _, event = case

        def dig(field, case=case):
            return b.sha([field, case])

        streams = {k: dig(k) for k in ("in.rgba", "labels.txt")}
        packets = {k: dig(k + "packet") for k in ("npu", "trial_npu")}
        ref = {k: b.sha([k, c]) for k in b.REFERENCES}
        data = {
            k: [
                dig(k),
                "0" * (b.h.COUNT - 7) if event == "clean" else "",
                [6.0, 3.0, 0.45, 5.0],
                1284071,
            ]
            for k in b.ROUTES
        }
        data["trial_gpu"][2] = [3.0, 6.0, 0.475, 4.0]
        rows.append(
            {
                "case": list(case),
                "crop": {"frame": b.FRAME, "rgb": dig("image"), "box": [2, 4, *b.CROP]},
                "inputs": streams,
                "packets": packets,
                "reference": ref,
                "results": data,
                "repeat": {k: r[0] for k, r in data.items()},
                "crosscheck": data["full"][0] if j == 0 else None,
            }
        )
    return {
        "meta": b.header(pilot),
        "weights": {k: b.sha(k) for k in b.ROUTES[1:]},
        "files": {k: b.sha(k) for k in b.BINS},
        "rows": rows,
    }


def violations(d):
    a = d["rows"][0]
    return [
        lambda: a["crop"].update(box=[-1, 4, *b.CROP]),
        lambda: a["crop"].update(rgb="zzz"),
        lambda: a["crop"]["box"].__setitem__(0, 13),
        lambda: a["crop"].update(frame=b.FRAME + 1),
        lambda: d["rows"].pop(),
        lambda: d["rows"].reverse(),
        lambda: d["weights"].pop("gpu"),
        lambda: d["meta"].update(frames=35),
        lambda: d["files"].update(current=d["files"]["trial"]),
        lambda: a["results"]["trial_npu"].__setitem__(1, "1230"),
        lambda: a["results"]["gpu"].__setitem__(3, 129),
        lambda: a["results"]["npu"][2].__setitem__(1, float("nan")),
        lambda: a["reference"].update({"id.bin": "a" * 64}),
        lambda: a.update(crosscheck=None),
        lambda: a["repeat"].pop("trial_gpu"),
        lambda: a["inputs"].update(d["rows"][1]["inputs"]),
        lambda: a["packets"].update(npu=a["packets"]["trial_npu"]),
        lambda: a["results"]["full"].__setitem__(0, "f" * 64),
        lambda: d["rows"][1]["results"]["trial_gpu"].__setitem__(
            1, "1" * (b.h.COUNT - 7)
        ),
    ]


@unittest.skipIf(np is None, "NumPy required")
class RenderSizes(unittest.TestCase):
    def test_ratios_and_paired_measures(self):
        for pilot, count in ((True, 8), (False, 160)):
            index, data = b.table(fixture(pilot))
            self.assertEqual(index.shape, (count, 4))
            changes = b.difference(data["trial_gpu"], data["gpu"])
            np.testing.assert_allclose(
                changes, np.tile([-50.0, 100.0, 2.5, -20.0], (count, 1))
            )
            self.assertEqual(len(set(map(tuple, index))), count)
            self.assertEqual(np.sum(index[:, 2]), count // 2)
            self.assertEqual(np.sum(index[:, 3]), count // 2)

    def test_no_mixed_inputs_wrong_phases_or_broken_provenance(self):
        src = fixture(True)
        b.validate(src)
        for i in range(len(violations(src))):
            with self.subTest(change=i), self.assertRaises(ValueError):
                d = copy.deepcopy(src)
                violations(d)[i]()
                b.validate(d)

    def test_network_bank_requires_full_identity_and_matched_tiles(self):
        doc = fixture(True)
        n = math.prod(d // b.surfaces.TILE - 2 for d in b.h.OUT)
        val = {k: [0] for k in b.surfaces.GROUPS}
        val["quiet"] = [n, *([0.0] * (len(b.surfaces.FIELDS) - 1)), 0]
        rows = []
        for ref in doc["rows"]:
            ref["surfaces"] = {k: copy.deepcopy(val) for k in b.ROUTES}
            matched = {"zero": ref["results"]["gpu"], "matched": ref["results"]["npu"]}
            rows.append(
                {
                    **{k: ref[k] for k in ("case", "inputs", "reference")},
                    "results": matched,
                    "repeat": {k: v[0] for k, v in matched.items()},
                    "crosscheck": matched["matched"][0]
                    if ref["case"][1] == 0
                    else None,
                    "r8": ref["results"]["gpu"],
                    "disabled": [b.sha("off")] * 2,
                    "neutral": networks.blank(ref["case"][1]),
                    "surfaces": {k: copy.deepcopy(val) for k in matched},
                    "rgb": b.sha(ref["case"]),
                }
            )
        tools = {k: b.sha(k) for k in networks.TOOLS}
        data = json.loads(json.dumps({"meta": networks.meta(doc, tools), "rows": rows}))
        self.assertIs(networks.validate(doc, data), data)
        for fun in [
            lambda x: x["inputs"].update({"in.rgba": b.sha(3)}),
            lambda x: x["repeat"].update(zero=b.sha(4)),
            lambda x: x.update(neutral=b.sha(3)),
            lambda x: x["disabled"].__setitem__(0, b.sha("other")),
            lambda x: x.pop("neutral"),
            lambda x: x["results"]["matched"].__setitem__(1, "1" * 29),
            lambda x: x.update(r8=x["results"]["matched"]),
            lambda x: x.update(crosscheck=None),
            lambda x: x["results"]["zero"][2].__setitem__(1, -1),
            lambda x: x["surfaces"]["zero"]["quiet"].__setitem__(7, 0.01),
        ]:
            corrupt = copy.deepcopy(data)
            fun(corrupt["rows"][0])
            with self.assertRaises(ValueError):
                networks.validate(doc, corrupt)
        data["rows"].pop()
        with self.assertRaises(ValueError):
            networks.validate(doc, data)
        with self.assertRaisesRegex(ValueError, "control programs changed"):
            networks.meta(doc, {**tools, "score": b.sha("other")})

    def test_network_control_uses_display_settings(self):
        class Done(Exception):
            pass

        for phase in ("centered", "clean"):
            for control in ("matched", "full_zero", "any_zero", None):
                with (
                    patch.object(b.h.hitches, "reorder"),
                    patch.object(b.h.qualify, "run", side_effect=Done) as start,
                ):
                    args = [
                        Path("replay"),
                        None,
                        Path("src"),
                        Path("dest"),
                        (896, 504),
                        phase,
                        0,
                    ]
                    with self.assertRaises(Done):
                        b.h.replay(*args, False, False, control=control)
                    cmd = start.call_args.args[0]
                    self.assertIn(
                        "sharp=0" if phase == "centered" else "sharp=0.20", cmd
                    )
                    self.assertIn(
                        "grid=full"
                        if control in ("matched", "full_zero")
                        else "grid=any",
                        cmd,
                    )
                    self.assertEqual(
                        "grid_strength=0" in cmd, control in ("full_zero", "any_zero")
                    )
                    if control:
                        with self.assertRaises(ValueError):
                            b.h.replay(*args, True, False, control=control)
                        with self.assertRaises(ValueError):
                            b.h.replay(*args, False, True, control=control)

    def test_zero_prediction_keeps_quiet_filter_and_exact_knot_codes(self):
        class Done(Exception):
            pass

        for event, arg in [("centered", "knots="), ("clean", "acc_knots=")]:
            with (
                tempfile.TemporaryDirectory() as tmp,
                patch.object(b.h.hitches, "reorder"),
                patch.object(b.h.qualify, "run", side_effect=Done) as start,
            ):
                folder = Path(tmp)
                with self.assertRaises(Done):
                    b.h.replay(
                        Path("host"),
                        None,
                        folder,
                        folder,
                        (13, 7),
                        event,
                        0,
                        False,
                        False,
                        control="neutral",
                    )
                cmd = start.call_args.args[0]
                self.assertIn("grid_strength=1", cmd)
                self.assertNotIn("grid_strength=0", cmd)
                self.assertIn(arg + str(folder / "matched"), cmd)
                self.assertEqual(
                    (folder / "matched").read_bytes(),
                    b"\x80" * (4 * 13 * 7 * b.h.COUNT),
                )

    def test_surface_groups_are_fixed_across_sizes_and_routes(self):
        doc = fixture(True)
        t = b.surfaces.TILE
        n = (b.h.OUT[0] // t - 2) * (b.h.OUT[1] // t - 2)
        val = {k: [0] for k in b.surfaces.GROUPS}
        val["quiet"] = [n, *([0.0] * (len(b.surfaces.FIELDS) - 1)), 0]
        for record in doc["rows"]:
            record["surfaces"] = {k: copy.deepcopy(val) for k in b.ROUTES}
        b.validate(doc)
        self.assertEqual(view.metrics(val), [0.0, 0.0, 0.0, 0, None, None])
        for row in doc["rows"][1]["surfaces"].values():
            row["quiet"][2] = 1.0
        with self.assertRaisesRegex(ValueError, "changed tile"):
            b.validate(doc)
        doc["rows"][1].pop("surfaces")
        with self.assertRaisesRegex(ValueError, "incomplete surface"):
            b.validate(doc)

    def test_mismatched_weight_tables(self):
        # Reject a renamed binary even if its file hash looks plausible.
        with tempfile.TemporaryDirectory() as d:
            exe, header = Path(d) / "candidate", Path(d) / "weights.h"
            for arrays in (
                {"kZsrWeights": 11640},
                {"kKnotW0": 4800, "kKnotW1": 27648, "kKnotW2": 13824, "kKnotHead": 384},
            ):
                raw, text = bytearray(b"program"), []
                for i, (name, count) in enumerate(arrays.items(), 1):
                    v = np.arange(i * 65536, i * 65536 + count, dtype="<f4")
                    raw += v.tobytes()
                    values = ",".join(f"{x:.8e}f" for x in v)
                    text.append(f"static const float {name}[{count}] = {{{values}}};")
                exe.write_bytes(raw)
                header.write_text("\n".join(text))
                b.match_tables(exe, header, integer=len(arrays) > 1)
                raw[-1] ^= 1
                exe.write_bytes(raw)
                with self.assertRaisesRegex(ValueError, "does not contain"):
                    b.match_tables(exe, header, integer=len(arrays) > 1)
                with self.assertRaisesRegex(ValueError, "unique"):
                    b.match_tables(exe, header, integer=len(arrays) == 1)

    def test_reference_picks_the_same_crop(self):
        w, t = b.h.OUT
        target = np.full((t, w, 3), 32, dtype="u1")
        self.assertEqual(
            b.rectangle(target), [(w - b.CROP[0]) // 2, (t - b.CROP[1]) // 2, *b.CROP]
        )
        target[t // 2 - 24 : t // 2 + 24, w // 2 + 48 : w // 2 + 118 : 4] = 56
        self.assertGreater(b.rectangle(target)[0], (w - b.CROP[0]) // 2)
        with self.assertRaises(ValueError):
            b.rectangle(target[::2])

    def test_lossless_rgb_and_no_false_siblings(self):
        rng = np.random.default_rng(220415)
        record = fixture(True)
        shape = len(b.PICTURES), *b.CROP[::-1], 3
        truth = rng.integers(0, 256, shape[1:], dtype="u1")
        truth[:, 0::5] = 0
        truth[:, 1::5] = 255
        common = {k: record[k] for k in ("meta", "files", "weights")}
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            expected = {}
            for row in record["rows"]:
                tag = b.key(row["case"])
                samples = rng.integers(0, 256, shape, dtype="u1")
                samples[0] = truth
                expected[tag] = samples
                row["crop"] = b.store_crop(
                    folder / (tag + ".rgb"), samples.tobytes(), row["crop"]["box"]
                )
                b.write(folder / (tag + ".json"), {"run": common, "row": row})
            ledger = folder / "scores.json"
            b.write(ledger, record)
            self.assertEqual(record, b.collect(folder, True))
            for scale in (4, 9):
                page, v = view.build(ledger, folder, gallery=scale == 9, units=scale)
                self.assertLessEqual(len(page), view.BUDGET[int(scale == 9)])
                self.assertNotIn(b"<img", page)
                self.assertNotIn(b"@@RENDER_SIZES", page)
                self.assertNotIn(b"fetch(", page)
                data = json.loads(
                    page.split(b'id="records">')[1].split(b"</script>")[0]
                )
                self.assertEqual(v["ledger"], b.sha(record))
                self.assertEqual(data["shape"], [scale * 16, scale * 10])
                for key, s in expected.items():
                    got = view.unpack(
                        data["cameras"]["0"]["rgb"],
                        data["cases"][key]["rgb"],
                        data["shape"],
                    )
                    np.testing.assert_array_equal(view.centre(s, data["shape"]), got)
            wrong = copy.deepcopy(record)
            wrong["rows"][0]["results"]["trial_gpu"][2][0] += 1
            b.write(ledger, wrong)
            with self.assertRaisesRegex(ValueError, "wrong records"):
                view.build(ledger, folder)
            k = b.key(record["rows"][0]["case"])
            path = folder / (k + ".rgb")
            raw = bytearray(path.read_bytes())
            raw[-1] ^= 0x01
            path.write_bytes(raw)
            with self.assertRaisesRegex(ValueError, "changed RGB"):
                b.collect(folder, True)
            raw[0] ^= 0x02
            row = record["rows"][0]
            row["crop"] = b.store_crop(path, raw, row["crop"]["box"])
            b.write(folder / (k + ".json"), {"run": common, "row": row})
            with self.assertRaisesRegex(ValueError, "different truth"):
                b.collect(folder, True)

    def test_bad_crop_and_unsafe_embed(self):
        x = np.zeros((6, *b.CROP[::-1], 3), dtype="u1")
        for size in ((0, 50), (47, 50), (194, 52)):
            with self.assertRaises(ValueError):
                view.centre(x, size)
        self.assertNotIn(
            b"</script>", view.embed({"name": "</script>"}, "@@RENDER_SIZES@@")
        )
        with self.assertRaises(ValueError):
            view.embed({}, "")

    def test_smooth_regions_do_not_reward_missing_texture(self):
        s = b.surfaces
        base = np.full((8, 60, 60, 4), 128, dtype="u1")
        base[..., 3] = 255

        def vec(truth, pred, key="quiet", size=(40, 40)):
            m = s.Target(truth)
            fields = m.score(pred, size)
            s.validate({"x": fields}, m.output, ["x"])
            count, *values = fields[key]
            self.assertEqual(count, 9)
            return dict(zip(s.FIELDS, values, strict=True))

        flat = vec(base, base)
        self.assertTrue(all(x == 0 for x in flat.values()))
        striped = base.copy()
        striped[:, :, ::3, :3] += 18
        same = vec(striped, striped, "texture")
        self.assertAlmostEqual(same["ref2"], same["dot"])
        self.assertGreater(same["ref_grid2"], 10)
        for k in [
            "unexplained2",
            "missing2",
            "excess2",
            "grid_err2",
            "change2",
            "color2",
        ]:
            self.assertEqual(same[k], 0, k)
        lost = vec(striped, base, "texture")
        self.assertGreater(lost["missing2"], 10)
        self.assertEqual(lost["unexplained2"], 0)
        self.assertEqual(lost["excess2"], 0)
        fake = vec(base, striped)
        self.assertGreater(fake["excess2"], 10)
        self.assertGreater(fake["q99"], 1)
        self.assertEqual(fake["persistent"], 9)
        self.assertEqual(fake["missing2"], 0)
        self.assertEqual(fake["unexplained2"], fake["fine2"])
        # Shifting real lines can preserve amplitude but change the signed error.
        phase = vec(striped, np.roll(striped, 1, axis=2), "texture")
        self.assertAlmostEqual(phase["excess2"], 0, places=5)
        self.assertGreater(phase["grid_err2"], 1)
        # A temporal flash is distinct from a persistent grid.
        flicker = striped.copy()
        flicker[5:] = base[5:]
        flash = vec(base, flicker)
        self.assertEqual(flash["persistent"], 0)
        self.assertGreater(flash["change2"], 0)
        proper = vec(base, striped, size=(60, 30))
        self.assertAlmostEqual(proper["excess2"], 0, places=5)
        red = base.copy()
        red[:, :, :, 0] = striped[:, :, :, 0]
        red[:, :, ::3, 2] -= 18
        tint = vec(base, red)
        self.assertGreater(tint["color2"], 10)
        self.assertEqual(tint["fine2"], 0)

    def test_disallow_different_reference_tiles(self):
        s = b.surfaces
        base = np.full((8, 60, 60, 4), 127, dtype="u1")
        with self.assertRaises(ValueError):
            s.Target(base[1:])
        m = s.Target(base)
        scores = m.score(base, (40, 40))
        data = {k: copy.deepcopy(scores) for k in b.ROUTES}
        s.validate(data, m.output, b.ROUTES)
        data["full"]["quiet"][2] = 0.18
        with self.assertRaisesRegex(ValueError, "different clean"):
            s.validate(data, m.output, b.ROUTES)
        data["full"]["quiet"][2] = 0.0
        data["full"]["quiet"][-1] = 44
        with self.assertRaises(ValueError):
            s.validate(data, m.output, b.ROUTES)


if __name__ == "__main__":
    unittest.main()
