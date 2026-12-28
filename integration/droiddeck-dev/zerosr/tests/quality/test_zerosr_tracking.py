"""Verify the tracker against picture identity and all four prior control sets."""

import copy
import itertools
import json
import statistics
import sys
import unittest
from pathlib import Path

try:
    import numpy as np
except ImportError:
    np = None

ROOT = Path(__file__).resolve().parents[2]
FILES = ROOT / "measurements/evidence/temporal"
if np is not None:
    sys.path.insert(0, str(ROOT / "temporal_bench"))
    try:
        import tracking_pairs as pairs
        import tracking_replay as replay
    finally:
        sys.path.pop(0)


def total(group, fields):
    return [
        [sum(pair[side][k] for pair in group.values()) for k in fields]
        for side in range(2)
    ]


@unittest.skipIf(np is None, "NumPy required")
class TrackerTests(unittest.TestCase):
    def test_picture_slip_is_distinct_from_label_slip(self):
        repeat, consecutive, vote = replay.timeline(35, 12, "repeat")
        kept, skipped, other = replay.timeline(35, 12, "slip1")
        self.assertEqual(kept, consecutive)
        self.assertEqual(repeat[11:14], [11, 11, 12])
        self.assertEqual(skipped[11:14], [11, 13, 14])
        self.assertEqual(vote, "0" * 5 + "3" * 23)
        self.assertEqual(other, vote)
        self.assertEqual(
            replay.timeline(35, 12, "queue")[2],
            "0" * 5 + "3" * 5 + "2" * 5 + "3" * 3 + "0" * 10,
        )
        self.assertEqual(replay.timeline(35, 12, "skip2")[2], "0" * 5 + "2" * 21)
        for event, at in (("repeat", 7), ("queue", 26), ("bad", 10)):
            with self.assertRaises(ValueError):
                replay.timeline(35, at, event)

    def test_vote_is_net_correction_from_lock_onward(self):
        _, labels, _ = replay.timeline(35, 12, "slip2")
        rows = [
            f"{i} {i % 4} 0 0 0" + (" 3 2 0" if n >= 7 else "")
            for n, i in enumerate(labels)
        ]
        self.assertEqual(replay.decisions("\n".join(rows), labels, 12), "1" * 28)
        for pos, replacement in (
            (6, "6 2 0 0 0 1 0 0"),
            (11, "11 3 0 0 0"),
            (12, "12 0 0 0 0 3 2 0"),
        ):
            with self.assertRaises(ValueError):
                replay.decisions(
                    "\n".join(rows[:pos] + [replacement] + rows[pos + 1 :]), labels, 12
                )

    def test_clean_and_post_fault_intervals_are_different(self):
        target = replay.timeline(35, 12, "skip")[2]
        wrong = "2" + target[1:5] + "0" + target[6:-1] + "0"
        group = {"clean": ["0" * 28, "1" + "0" * 27], "skip": [wrong, target]}
        result = pairs.counts([(group, 35, 12, group)])
        before, after = result["skip"]
        self.assertEqual(
            (before["votes"], before["wrong"], before["wrong_after_six"]), (22, 2, 1)
        )
        self.assertEqual(
            (before["prior_votes"], before["prior_wrong"], before["wrong_end"]),
            (5, 1, 1),
        )
        self.assertEqual((after["votes"], after["wrong"]), (22, 0))
        self.assertEqual(result["clean"][1]["wrong"], 1)
        group["skip"][0] = wrong[1:]
        with self.assertRaises(ValueError):
            pairs.counts([(group, 35, 12, group)])

    def test_declared_gap_preserves_the_phase(self):
        labels, truth = pairs.tracking_starts.order(18, 0, 4)
        self.assertEqual(labels, [0, 1, 2, 3, 5, 6, 7, 9, 10, 11, 13, 14, 15, 17])
        self.assertEqual(truth, "0" * 7)
        labels, truth = pairs.tracking_starts.order(18, 1, 7)
        self.assertEqual(
            labels, [1, 2, 3, 4, 5, 6, 8, 9, 10, 11, 12, 13, 15, 16, 17, 18]
        )
        self.assertEqual(truth, "3" * 9)
        with self.assertRaises(ValueError):
            pairs.tracking_starts.order(42, 0, 0)

    def test_camera_calls_are_reproducible_and_opaque(self):
        ids = list(map(replay.key, replay.cases()))
        self.assertEqual(len(set(ids)), 54)
        for style, motion in itertools.product(replay.STYLES, replay.MOVES):
            args = style, (77, 41), motion, 134
            a, b = itertools.islice(replay.frames(*args), 2)
            self.assertEqual(a.shape, (41, 77, 4))
            self.assertEqual(a.dtype, np.uint8)
            self.assertTrue(np.all(a[..., 3] == 255))
            np.testing.assert_array_equal(a, next(replay.frames(*args)))
            self.assertFalse(np.array_equal(a, b))


@unittest.skipIf(np is None, "NumPy required")
class TrackingEvidence(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data = json.loads((FILES / "tracking-27.json").read_bytes())
        cls.result, cls.cases = pairs.audit(cls.data, FILES)
        cls.prior = pairs.parent(FILES, "extinction-27.json", cls.data["parent"])

    def test_infer_both_orders_and_keep_the_labelled_control(self):
        self.assertEqual(len(self.cases), 24)
        self.assertEqual(sum(v["rgss"]["locked"] for v in self.cases.values()), 1016)
        self.assertEqual(
            self.result["natural"], {"full": 74, "gpu": 0, "npu_reference": 0}
        )
        for route in pairs.ROUTES:
            prior = [q[route][1] for q in self.prior["automatic"].values()]
            self.assertEqual(sum(len(s) - s.count("0") for s in prior), 22)
        expected = {
            ("640x360", "gpu"): [
                (0.997, -2.282),
                (-9.659, -5.877),
                (-5.896, 0.948),
                (-10.530, -3.067),
            ],
            ("640x360", "npu_reference"): [
                (1.302, -3.398),
                (-9.592, -6.380),
                (-5.801, 0.399),
                (-10.739, -2.514),
            ],
            ("852x480", "gpu"): [
                (-2.837, -0.081),
                (-9.770, -6.338),
                (-5.823, 0.183),
                (5.224, 14.390),
            ],
            ("852x480", "npu_reference"): [
                (-2.456, 0.861),
                (-9.657, -6.200),
                (-5.690, 0.330),
                (4.887, 13.379),
            ],
        }
        for (size, arm), values in expected.items():
            for comparison, want in zip(
                ("centered", "automatic", "labelled Full", "add jitter"),
                values,
                strict=True,
            ):
                trials = list(
                    pairs.ratios(
                        self.data["automatic"], self.cases, size, arm, comparison
                    )
                )
                self.assertEqual(len(trials), 12)
                self.assertEqual(
                    tuple(
                        round(statistics.mean(c), 3) for c in zip(*trials, strict=True)
                    ),
                    want,
                )
                if comparison in {"automatic", "labelled Full"}:
                    self.assertTrue(all(t[0] < 0 for t in trials))

    def test_starts_compare_the_same_labels_on_all_three_builds(self):
        fields = ("streams", "votes", "wrong", "wrong_after_six", "wrong_end")
        for key, expected in {
            "offset": [
                (72, 3048, 292, 149, 0),
                (72, 3048, 218, 66, 3),
                (72, 3048, 174, 21, 0),
            ],
            "gap": [
                (72, 2528, 167, 158, 2),
                (72, 2528, 94, 92, 1),
                (72, 2528, 40, 38, 0),
            ],
            "both": [
                (72, 2570, 334, 158, 2),
                (72, 2570, 274, 95, 3),
                (72, 2570, 243, 44, 0),
            ],
        }.items():
            actual = self.result["starts"][key]
            self.assertEqual([tuple(r[f] for f in fields) for r in actual], expected)
        for how in ("missing", "short", "bad_label", "duplicate", "extra"):
            copy_data = copy.deepcopy(self.data["starts"])
            row = next(iter(copy_data["votes"].values()))
            vote = next(iter(row))
            if how == "missing":
                del row[vote]
            elif how == "short":
                row[vote][2] = row[vote][2][1:]
            elif how == "bad_label":
                row[vote][1] = "7" + row[vote][1][1:]
            elif how == "duplicate":
                copy_data["chains"][2] = copy_data["chains"][1]
            else:
                row[vote].append(row[vote][1])
            with self.subTest(how=how), self.assertRaises(ValueError):
                pairs.tracking_starts.audit(
                    copy_data, self.cases, self.data["starts"]["chains"]
                )

    def test_independent_fault_times(self):
        fields = (
            "streams",
            "votes",
            "wrong",
            "wrong_after_six",
            "wrong_end",
            "any_wrong",
            "prior_votes",
            "prior_wrong",
        )
        for schedule, expected in {
            "stress": [
                [240, 7448, 407, 251, 13, 87, 2640, 60],
                [240, 7448, 226, 76, 0, 84, 2640, 0],
            ],
            "early": [
                [240, 9368, 581, 368, 12, 112, 720, 0],
                [240, 9368, 358, 144, 2, 106, 720, 0],
            ],
            "late": [
                [240, 5608, 400, 221, 19, 97, 4480, 100],
                [240, 5608, 271, 96, 2, 90, 4480, 0],
            ],
        }.items():
            self.assertEqual(total(self.result["faults"][schedule], fields), expected)
        camera = self.result["camera"]
        self.assertEqual(
            total({"clean": camera["clean"]}, fields[:3] + ("wrong_end",)),
            [[54, 1998, 370, 15], [54, 1998, 21, 2]],
        )
        self.assertEqual(
            total(
                {k: v for k, v in camera.items() if k != "clean"},
                fields[:5] + ("prior_wrong",),
            ),
            [[270, 7253, 3637, 2744, 140, 180], [270, 7253, 3392, 2510, 121, 0]],
        )

    def test_sparse_and_broad_recovery(self):
        self.assertEqual(self.result["small"], [(0, 1332), (627, 1944)])
        fields = pairs.phase_trace.FIELDS
        previous, _ = pairs.phase_trace.audit_data(self.prior, FILES)
        for row, expected in [
            (
                pairs.phase_trace.totals(previous),
                (2582, 93207, 2264, 537, 664, 236, 18, 767, 19614, 0),
            ),
            (
                self.result["broad"],
                (2582, 93207, 2281, 537, 666, 241, 18, 767, 19614, 0),
            ),
        ]:
            self.assertEqual(tuple(row[key] for key in fields), expected)

    def test_changed_controls_and_unpaired_votes_are_rejected(self):
        for field in (
            "replays",
            "charts",
            "parent",
            "sparse",
            "faults",
            "camera",
            "starts",
        ):
            data = dict(self.data)
            data[field] = {} if isinstance(data[field], dict) else "f" * 64
            with self.assertRaises(ValueError):
                pairs.audit(data, FILES)
        for pos in (1, 2):
            samples = copy.deepcopy(self.data["automatic"])
            trial = next(iter(samples.values()))
            if pos == 1:
                trial["gpu"][1] = "1" * len(trial["gpu"][1])
            else:
                trial["gpu"][0] = trial["full"][0]
                trial["gpu"][2][0] += 1
            with self.assertRaises(ValueError):
                pairs.check_natural(samples, self.prior["automatic"], self.cases)


if __name__ == "__main__":
    unittest.main()
