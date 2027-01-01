"""Keep the second driver bound to the same pictures and producer information."""

import copy
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

HERE = Path(__file__).resolve().parent
if np is not None:
    with patch.object(sys, "path", [str(HERE), *sys.path]):
        import kestrel_vulkan as run


@unittest.skipIf(np is None, "requires NumPy")
class VulkanControl(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = run.audit.read(run.audit.RECORD)
        cls.reference = run.audit.verify(cls.raw)
        cls.trial = run.audit.read(run.RECORD)

    def test_sampling_footprint(self):
        # An explicit resolution without area=True rejects the averaged rows.
        for i in (4, 13, 31, 51):
            row = self.trial["pan"][run.PAN.index(i)]
            with (
                self.subTest(index=i),
                patch.object(
                    run.replay, "reference", return_value=(None, None, None, None)
                ),
                patch.object(
                    run.replay.pan, "paint", return_value=row["inputs"]
                ) as paint,
            ):
                run.draw(row, None, {}, None)
                run.replay.detail(None, None, i, row, {})
                self.assertEqual(paint.call_count, 2)
                for call in paint.call_args_list:
                    self.assertEqual(call.args[3], row["case"][1])
                    self.assertEqual(call.kwargs["area"], row["case"][1])
                    self.assertEqual(
                        call.kwargs["input_size"], row.get("size", [1280, 720])
                    )

    def test_all(self):
        run.verify(self.trial, self.raw, self.reference)
        self.assertEqual(len(self.trial["pan"]), 28)
        self.assertEqual(len(self.trial["arrivals"]), 64)
        self.assertEqual(len(self.trial["early"]), 12)
        self.assertEqual(len(set(run.DETAIL)), 12)

    def test_detail_with_two_drivers_and_two_routes(self):
        # Catch a reversal or an increase in uncorrelated detail even if
        # the aggregate error over all pans improves. Only claim the
        # three requests on the measured input and direction.
        for index, height, dx in ((4, 720, 1.25), (22, 720, -1.25), (51, 702, -1.25)):
            pos = run.PAN.index(index)
            for driver, rows in (
                ("software", run.pans(self.reference)),
                ("nvidia", self.trial["pan"]),
            ):
                row = rows[pos]
                self.assertEqual(row.get("size", [1280, 720])[1], height)
                self.assertEqual(row["case"], [4, False])
                self.assertEqual(row["step"], [dx, -0.4 * dx])
                for engine in ("gpu", "worker"):
                    with self.subTest(case=index, driver=driver, engine=engine):

                        def read(model, row=row, engine=engine):
                            return run.audit.sweep.metrics(row, model + "_" + engine)

                        current = read("kestrel")
                        self.assertLess(current[4], 1)
                        for name in ("lark", "balanced"):
                            reference = read(name)
                            self.assertTrue(np.all(current[:4] < reference[:4]))
                            self.assertGreater(current[4], reference[4])
                        self.assertLess(current[5], read("lark")[5])
                        # Separate the learned detail from history. The
                        # network alone is not a universal stability win.
                        without = read("no-network")
                        self.assertGreater(current[4], without[4])
                        self.assertLess(current[0], without[0])
                        self.assertLess(current[3], without[3])

    def test_pan_identity_and_ablation(self):
        index = 51
        j = run.PAN.index(index)
        ref = run.pans(self.reference)[j]
        for change in ("identity", "energy", "arm", "packet", "vote"):
            row = copy.deepcopy(self.trial["pan"][j])
            result = row["results"]
            if change == "identity":
                row["step"][0] *= -1
            elif change == "energy":
                result["balanced_gpu"]["metrics"][5][0] += 1
            elif change == "arm":
                del result["no-network_worker"]
            elif change == "packet":
                row["inputs"]["replies"] = "b" * 64
            else:
                arm = result["no-retention_gpu"]
                phase = arm["phase"]
                arm["phase"] = str((1 + int(phase[0])) % 4) + phase[1:]
            with self.subTest(change=change), self.assertRaises(ValueError):
                run.check_pan(row, ref, index)

    def test_first_arrival_on_unseen_trajectories(self):
        # Enforce paired success. A classifier that always picks a
        # three-frame loss has a perfect skip-only rate and fails here.
        for driver, record in (("software", self.raw), ("nvidia", self.trial)):
            paths = [record["arrivals"][i] for i in run.audit.motion.CHALLENGE]
            self.assertEqual(len(paths), 48)
            for engine in ("gpu", "worker"):

                def compare(name, paths=paths, engine=engine):
                    series = []
                    for group in paths:
                        both = []
                        for event in run.EVENTS:
                            row = group[event]
                            obs = row["results"][name + "_" + engine]
                            t = 32 - len(obs["ms"])
                            wrong = obs["wrong"]
                            both.append(
                                (
                                    t not in wrong,
                                    not any(j >= t for j in wrong),
                                    len(wrong),
                                    31 in wrong,
                                )
                            )
                        series.append(both)
                    return (
                        [sum(a[i][0] for a in series) for i in range(2)],
                        [sum(all(b[i] for b in a) for a in series) for i in range(2)],
                        [sum(b[i] for a in series for b in a) for i in (2, 3)],
                    )

                left = compare("lark")
                right = compare("kestrel")
                with self.subTest(driver=driver, engine=engine):
                    for a, b in zip(left[:2], right[:2], strict=True):
                        for old, new in zip(a, b, strict=True):
                            self.assertGreater(new, old)
                    for old, new in zip(left[2], right[2], strict=True):
                        self.assertLess(new, old)

    def test_paired_clock(self):
        ref = self.raw["arrivals"][0]
        for change in ("label", "signature", "causal", "empty", "unknown"):
            rows = copy.deepcopy(self.trial["arrivals"][0])
            b = rows["triple-speed"]
            if change == "label":
                b["offset"] = rows["triple"]["offset"]
            elif change == "signature":
                b["signatures"][0] = "c" * 64
            elif change == "causal":
                for key in run.audit.BOTH:
                    arm = b["results"][key]
                    phase = arm["phase"]
                    arm["phase"] = str((1 + int(phase[0])) % 4) + phase[1:]
                    arm["wrong"] = run.audit.arrivals.skip.wrong(
                        arm["phase"], b["offset"]
                    )
            elif change == "empty":
                rows.pop("triple")
            else:
                b["results"]["lark_gpu"]["debug"] = 0
            with self.subTest(change=change), self.assertRaises(ValueError):
                run.check_pairs(rows, ref, 0, False)

    def test_runtime_matches_the_selected_driver(self):
        driver = self.trial["driver"]
        observed = [str(driver[k]) for k in ("id", "driver", "version", "device")]
        run.driver_check(driver, observed)
        for i in range(4):
            value = observed.copy()
            value[i] = "13" if not i else "different"
            with self.assertRaises(ValueError):
                run.driver_check(driver, value)
        for bad in [observed[:-1], observed + observed]:
            with self.assertRaises(ValueError):
                run.driver_check(driver, bad)

    def test_driver_and_executable(self):
        for change in ("device", "label", "binary", "truncated"):
            trial = copy.deepcopy(self.trial)
            if change == "device":
                trial["driver"]["id"] = True
            elif change == "label":
                trial["driver"]["device"] += "\n"
            elif change == "binary":
                trial["programs"]["balanced"] = "d" * 64
            else:
                trial["early"].pop()
            with self.subTest(change=change), self.assertRaises(ValueError):
                run.verify(trial, self.raw, self.reference)


if __name__ == "__main__":
    unittest.main()
