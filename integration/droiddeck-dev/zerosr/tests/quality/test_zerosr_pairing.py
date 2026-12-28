"""Compare only like-for-like ZeroSR samples and preserve rejection records."""

import contextlib
import copy
import importlib.util
import io
import json
import unittest
from collections import Counter
from pathlib import Path

PATH = Path(__file__).resolve().parents[2] / "spatial/paired.py"
spec = importlib.util.spec_from_file_location("paired", PATH)
paired = importlib.util.module_from_spec(spec)
spec.loader.exec_module(paired)
HASH = "1" * 64


def sample(group, mode):
    a, b = [8, 3, 0.75, 0.9, 1.5], [10, 4, 0.625, 0.8, 2.0]
    labels = ("gpu", "full", "npu", "npu13")
    return {
        "group": group,
        "scene": "pan",
        "seed": "77",
        "size": "1175x661",
        "mode": mode,
        "scored": 10,
        "results": dict(zip(labels, (a, b, b, a), strict=True)),
        "hashes": dict.fromkeys(
            ("truth.rgba", "id.bin", "flow.bin", "in.rgba", "labels.txt"), HASH
        ),
        "audit": dict.fromkeys(labels, [HASH] * 3),
    }


class Pairing(unittest.TestCase):
    def setUp(self):
        self.data = {
            "fields": paired.DEVICE_FIELDS,
            "cases": [sample("main", m) for m in paired.LABEL],
        }

    def groups(self):
        return list(paired.cases(self.data, False))

    def test_visibility_planes_are_a_pair_in_every_mode(self):
        for case in self.data["cases"]:
            case["hashes"].update({"instance.u32": HASH, "coverage.r8": HASH})
        self.assertEqual(len(self.groups()), 1)
        first = self.data["cases"][0]["hashes"]
        first["coverage.r8"] = "3" * 64
        with self.assertRaises(ValueError):
            self.groups()
        del first["coverage.r8"]
        with self.assertRaises(ValueError):
            self.groups()
        del first["instance.u32"]
        with self.assertRaises(ValueError):
            self.groups()

    def test_release_comparison_matches_every_saved_render(self):
        folder = PATH.parents[1] / "measurements/evidence/temporal"
        host = json.loads((folder / "continuous-26.json").read_text())
        device = json.loads((folder / "lab13-device.json").read_text())
        paired.hashes(host["binaries"].values())
        paired.hashes(device["files"].values())
        self.assertEqual(host["output"], "1920x1080")
        self.assertEqual(len(host["cases"]), 76)
        linked = paired.match_device(host, device)
        self.assertEqual(
            Counter(key[0] for key, *_ in linked),
            {"main": 12, "near": 10, "stress": 48},
        )
        for key, _, trial, baseline in linked:
            self.assertTrue({"gpu", "full", "npu_reference"} <= trial.keys(), key)
            self.assertTrue({"full", "npu13"} <= baseline.keys(), key)
        groups = list(paired.cases(host, True))
        for control in paired.CONTROLS:
            for mode in paired.LABEL:
                rows = list(
                    paired.pairs(
                        groups, "gpu", control, mode, host=True, select=["core"]
                    )
                )
                self.assertEqual(len(rows), 24)

    def test_full_and_common_resolve_have_different_gains(self):
        folder = PATH.parents[1] / "measurements/evidence/temporal"
        data = json.loads((folder / "continuous-26.json").read_text())
        groups = list(paired.cases(data, True))

        def stats(route, control, mode):
            return paired.summary(
                paired.pairs(groups, route, control, mode, host=True, select=["core"])
            )

        for route in ("gpu", "npu"):
            for mode in ("raw", "rgss"):
                full = stats(route, "full", mode)
                common = stats(route, "isolated_full", mode)
                self.assertEqual((full["n"], common["n"]), (24, 24))
                self.assertEqual(full["wins"][1], 24)
                self.assertGreaterEqual(min(common["wins"]), 22)
                for index in (0, 1):
                    self.assertLess(full["mean"][index], common["mean"][index])
                    self.assertLess(common["mean"][index], 0)
            self.assertEqual(stats(route, "single", "rgss")["wins"][1], 24)
            aa = stats(route, "single", "mixed")
            self.assertGreater(aa["mean"][0], 0)
            self.assertGreater(aa["mean"][1], 0)
            self.assertLessEqual(aa["wins"][1], 5)

    def test_device_pilot_and_same_weight_agreement(self):
        folder = PATH.parents[1] / "measurements/evidence/temporal"

        def read(stem):
            return json.loads((folder / f"{stem}.json").read_text())

        pilot, agreement = read("pilot-26"), read("pilot-agreement")
        baseline = read("lab13-device")
        paired.hashes(agreement["files"].values())
        self.assertLessEqual(baseline["files"].items(), pilot["files"].items())
        self.assertLessEqual(pilot["files"].items(), agreement["files"].items())
        self.assertEqual(len(pilot["cases"]), 16)
        self.assertEqual(len(agreement["cases"]), 16)
        self.assertEqual(len(list(paired.cases(pilot, False))), 8)
        old = {
            (r["seed"], r["size"], r["mode"]): r for r in baseline["cases"]
        }
        frames = {"60": [], "120": []}
        for case in pilot["cases"]:
            key = (case["seed"], case["size"], case["mode"])
            ref = old[key]
            self.assertEqual(case["hashes"], ref["hashes"])
            self.assertEqual(case["scored"], ref["scored"])
            for field in ("results", "audit"):
                for route, value in ref[field].items():
                    self.assertEqual(case[field][route], value)
            match = agreement["cases"]["{}/{}-{}".format(*key)]
            for route in ("gpu", "npu"):
                check = match[route]
                self.assertEqual(check["hardware"], case["results"][route][:3])
                self.assertEqual(check["hardware_output"], case["audit"][route][0])
                paired.hashes([check["reference_output"]])
                errors = paired.common_delta(check["reference"], check["hardware"])
                self.assertLess(max(map(abs, errors)), 0.15)
                self.assertLessEqual(check["pixel_delta"][3], 17)
            for rate, timed in case.get("timing", {}).get("npu", {}).items():
                frames[rate].append((timed["matched"], timed["verified"]))
        self.assertEqual(frames["60"], [(120, 120)] * 8)
        self.assertCountEqual(
            frames["120"], [(480, 480), (479, 480), (477, 480), (480, 480)]
        )

    def test_matched_chips_and_sampling(self):
        groups = self.groups()
        change = paired.summary(paired.pairs(groups, "gpu", "lab", "raw"))
        self.assertEqual(change["n"], 1)
        self.assertEqual(change["wins"], [1, 1])
        for actual, expected in zip(
            change["mean"], [-20, -25, 12.5, 0.1, -0.5], strict=True
        ):
            self.assertAlmostEqual(actual, expected)
        change = paired.summary(paired.pairs(groups, "npu", "lab", "rgss"))
        self.assertEqual(change["wins"], [0, 0])
        self.assertAlmostEqual(change["mean"][0], 25)
        modes = {r["mode"]: r for r in self.data["cases"]}
        modes["rgss"]["results"]["gpu"][0] = 4
        modes["aa"]["results"]["gpu"][0] = 16
        groups = self.groups()
        for mode in paired.DIRECT:
            stats = paired.summary(paired.pairs(groups, "gpu", "single", mode))
            self.assertEqual(stats["mean"][0], -50)
        with self.assertRaises(ValueError):
            list(paired.pairs(groups, "gpu", "single", "raw"))

    def test_reject_corrupt_unmatched_or_duplicate_samples(self):
        r = self.data["cases"][1]
        for field, value in [
            ("mode", "raw"),
            ("size", "1090x720"),
            ("scored", 12),
            ("hashes", {**r["hashes"], "flow.bin": "2" * 64}),
            ("hashes", {**r["hashes"], "truth.rgba": "broken"}),
            ("audit", {**r["audit"], "npu": [HASH]}),
            ("rejected", {"gpu": [[18, 1, 2]]}),
            ("results", {**r["results"], "full": [1, float("nan"), 0.8, 0.8, 0.5]}),
        ]:
            with self.subTest(field=field):
                old = r.get(field)
                r[field] = value
                with self.assertRaises(ValueError):
                    self.groups()
                if old is None:
                    del r[field]
                else:
                    r[field] = old

    def test_archive_uses_its_own_metric_and_only_paired_votes(self):
        for name in ("pan", "walk"):
            for mode in ("raw", "rgss"):
                r = sample("archive", mode)
                r["scene"] = name
                if name == "walk" and mode == "rgss":
                    r["results"].pop("full")
                    r["rejected"] = {"full": [[15, 0, 2]]}
                self.data["cases"].append(r)
        groups = self.groups()
        with self.assertRaises(ValueError):
            paired.summary(paired.pairs(groups, "gpu", "lab", "rgss"))
        for route, control, n in [
            ("gpu", "lab", 1),
            ("npu", "lab", 2),
            ("gpu", "single", 2),
        ]:
            stats = paired.summary(
                paired.pairs(groups, route, control, "rgss", select=["archive"])
            )
            self.assertEqual(stats["n"], n)

    def test_host_model_must_be_identified_and_phase_checked(self):
        record = {
            "group": "challenge",
            "scene": "walk",
            "seed": 47,
            "size": "1001x561",
            "frames": 48,
            "reference": dict.fromkeys(("truth.rgba", "id.bin", "flow.bin"), HASH),
            "tests": {},
        }
        for name, values in (("raw", (0, 0)), ("rgss", (41, 35))):
            record["tests"][name] = {
                "source": HASH,
                "labels": HASH,
                "locked": values[0],
                "checked": values[1],
                "results": {
                    "npu_reference": [9, 8, 0.7, 1, HASH],
                    "full": [8, 8, 0.75, 2, HASH],
                },
            }
        run = {"cases": [record], "fields": paired.HOST_FIELDS}
        rows = list(paired.cases(run, True))
        self.assertEqual(paired.names("npu", "lab", True), ("npu_reference", "full"))
        self.assertEqual(
            paired.summary(paired.pairs(rows, "npu", "lab", "raw", host=True))["mean"][
                0
            ],
            12.5,
        )
        with self.assertRaises(ValueError):
            paired.names("gpu", "npu13", True)
        with self.assertRaises(ValueError):
            list(paired.cases(run, False))
        record["tests"]["rgss"]["checked"] = 34
        with self.assertRaises(ValueError):
            list(paired.cases(run, True))

    def test_match_measurements_to_estimates_by_content_and_scored_frames(self):
        self.data.update(first=14, output="1920x1080")
        row = {
            "group": "challenge",
            "scene": "pan",
            "size": "1175x661",
            "seed": 77,
            "frames": 24,
            "tests": {},
            "reference": dict.fromkeys(("truth.rgba", "id.bin", "flow.bin"), HASH),
        }
        for name in paired.LABEL:
            moving = name in paired.DIRECT
            row["tests"][name] = {
                "source": HASH,
                "labels": HASH,
                "locked": 17 if moving else 0,
                "checked": 11 if moving else 0,
                "results": {
                    "npu_reference": [8, 3, 0.75, 1, HASH],
                    "isolated_full": [10, 4, 0.625, 2, HASH],
                },
            }
        source = {
            "cases": [row],
            "fields": paired.HOST_FIELDS,
            "first": 14,
            "output": "1920x1080",
        }
        self.assertEqual(len(paired.match_device(source, self.data)), 4)
        with contextlib.redirect_stdout(io.StringIO()) as report:
            paired.device_report(source, self.data, ["main"], ["npu"], True)
        self.assertEqual(report.getvalue().count("npu_reference / npu13"), 4)
        with self.assertRaises(ValueError):
            paired.device_report(source, self.data, ["invalid"], ["npu"], False)

        for field in sample("main", "raw")["hashes"]:
            stale = copy.deepcopy(self.data)
            for entry in stale["cases"]:
                entry["hashes"][field] = "2" * 64
            with self.subTest(field=field), self.assertRaises(ValueError):
                paired.match_device(source, stale)
        for change in ({"first": 13}, {"output": "1280x720"}):
            with self.assertRaises(ValueError):
                paired.match_device(source, dict(self.data, **change))
        for duplicate in (dict(row, seed=78), dict(row, group="alternate")):
            with self.assertRaises(ValueError):
                paired.match_device(dict(source, cases=[row, duplicate]), self.data)
        for entry in self.data["cases"]:
            entry["scored"] += 1
        with self.assertRaises(ValueError):
            paired.match_device(source, self.data)

        arms = list(paired.cases(source, True))
        self.assertEqual(
            paired.summary(
                paired.pairs(arms, "npu", "isolated_full", "raw", host=True)
            )["wins"],
            [1, 1],
        )
        with self.assertRaises(ValueError):
            paired.names("gpu", "isolated_full", False)


if __name__ == "__main__":
    unittest.main()
