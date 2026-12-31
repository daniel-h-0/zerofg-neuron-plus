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
        c = side("swell")
        gate.check_pair(b, c, swell=True)
        d = side("surf")
        gate.check_pair(c, d, surf=True)
        for pair in ((b, c), (d, c), (b, d)):
            with self.assertRaises(ValueError):
                gate.check_pair(*pair, surf=True)
        with self.assertRaises(ValueError):
            gate.check_pair(c, d, swell=True, surf=True)
        for pair in ((a, c), (c, b), (a, b)):
            with self.assertRaises(ValueError):
                gate.check_pair(*pair, swell=True)
        with self.assertRaises(ValueError):
            gate.check_pair(b, c)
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

    def test_linked_replays_must_match_scored_programs(self):
        left = {
            "trial": "tide",
            "replay": gate.check.native.tide.profile()["executable"],
        }
        right = {
            "trial": "swell",
            "replay": gate.check.native.swell.profile()["executable"],
            "shaders": gate.check.native.swell.profile()["shaders"],
        }
        self.assert_scores(left, right)
        self.assert_scores(
            right,
            {
                "trial": "surf",
                "replay": gate.check.native.surf.profile()["executable"],
                "shaders": gate.check.native.surf.profile()["shaders"],
            },
        )

    def assert_scores(self, left, right):
        gate.check_scores(left, right)
        for arm in (left, right):
            original = arm["replay"]
            arm["replay"] = "0" * 64
            with self.assertRaises(ValueError):
                gate.check_scores(left, right)
            arm["replay"] = original
        for stage in right["shaders"]:
            altered = {**right, "shaders": {**right["shaders"], stage: "0" * 64}}
            with self.assertRaises(ValueError):
                gate.check_scores(left, altered)
