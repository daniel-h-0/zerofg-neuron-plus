"""Exercise the boundary between the two native trial packages."""

import copy
import unittest

import tide_preflight as gate


class TidePair(unittest.TestCase):
    def test_refuse_unrelated_differences(self):
        common = {
            "droiddeck": "source",
            "zerofg": "fg",
            "ndk": "compiler",
            "layout": "11",
            "pairCheck": "check",
        }

        def side(name):
            return {
                "native": dict(
                    **common,
                    trial=name,
                    shaders={
                        "phase": name,
                        "quad": name,
                        "any": "same",
                        "show_any": "same",
                    },
                ),
                "comparison": {
                    "shared/workers/owner720": "same",
                    **{"coast/staging/" + k: name for k in gate.check.MODULES},
                },
            }

        a, b = side("coast-recovery"), side("tide")
        gate.check_pair(a, b)
        with self.assertRaises(ValueError):
            gate.check_pair(b, a)
        for change in ("layout", "pairCheck", "any", "shared", "missing", "probe"):
            changed = copy.deepcopy(b)
            files = changed["comparison"]
            if change == "any":
                changed["native"]["shaders"]["any"] = "new"
            elif change == "shared":
                files["shared/workers/owner720"] = "new"
            elif change == "missing":
                del files["shared/workers/owner720"]
            elif change == "probe":
                files["coast/staging/gpu/libzerogpucheck.so"] = "coast-recovery"
            else:
                changed["native"][change] = "different"
            with self.subTest(change=change), self.assertRaises(ValueError):
                gate.check_pair(a, changed)
