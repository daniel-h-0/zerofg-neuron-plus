"""Exercise the boundary between the two native trial packages."""

import copy
import unittest
from unittest.mock import patch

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
        e = side("wake")
        gate.check_pair(d, e, wake=True)
        f, g = side("brake"), side("reef")
        with self.assertRaises(ValueError):
            gate.check_pair(e, f, brake=True)
        f["native"]["shaders"]["phase"] = "wake"
        gate.check_pair(e, f, brake=True)
        gate.check_pair(f, g, reef=True)
        h = side("cove")
        gate.check_pair(g, h, cove=True)
        i = side("finch")
        for stage in ("any", "show_any"):
            with self.assertRaises(ValueError):
                gate.check_pair(h, i, finch=True)
            i["native"]["shaders"][stage] = "finch"
        gate.check_pair(h, i, finch=True)
        j = side("direction")
        with self.assertRaises(ValueError):
            gate.check_pair(i, j, direction=True)
        j["native"]["shaders"] = {**i["native"]["shaders"], "quad": "direction"}
        gate.check_pair(i, j, direction=True)
        k = side("wren")
        with self.assertRaises(ValueError):
            gate.check_pair(j, k, wren=True)
        k["native"]["shaders"] = {
            **j["native"]["shaders"],
            "phase": "wren",
            "any": "wren",
            "show_any": "wren",
        }
        gate.check_pair(j, k, wren=True)
        m = side("smooth")
        m["native"]["shaders"] = {
            **k["native"]["shaders"],
            "any": "smooth",
            "show_any": "smooth",
        }
        gate.check_pair(k, m, smooth=True)
        n = side("lark")
        n["native"]["shaders"] = {
            **m["native"]["shaders"],
            "phase": "lark",
            "any": "lark",
            "show_any": "lark",
        }
        gate.check_pair(m, n, lark=True)
        base, candidate = side("lark"), side("kestrel")
        for item, variant in [
            (base, gate.check.native.lark),
            (candidate, gate.check.native.kestrel),
        ]:
            spec = variant.profile()
            item["native"].update(
                layout=spec["source"]["jsr_acc.h"], shaders=spec["shaders"]
            )
        gate.check_pair(base, candidate, kestrel=True)
        with self.assertRaises(ValueError):
            gate.check_pair(base, candidate, lark=True, kestrel=True)
        for item in (base, candidate):
            old = item["native"]["layout"]
            item["native"]["layout"] = "bad"
            with self.assertRaises(ValueError):
                gate.check_pair(base, candidate, kestrel=True)
            item["native"]["layout"] = old
        candidate["native"]["shaders"].pop("tally")
        with self.assertRaises(ValueError):
            gate.check_pair(base, candidate, kestrel=True)
        with self.assertRaises(ValueError):
            gate.check_pair(m, n, smooth=True, lark=True)
        with self.assertRaises(ValueError):
            gate.check_pair(k, n, lark=True)
        n["native"]["shaders"]["phase"] = m["native"]["shaders"]["phase"]
        with self.assertRaises(ValueError):
            gate.check_pair(m, n, lark=True)
        with self.assertRaises(ValueError):
            gate.check_pair(k, m, wren=True)
        with self.assertRaises(ValueError):
            gate.check_pair(j, k, wren=True, direction=True)
        with self.assertRaises(ValueError):
            gate.check_pair(i, j, finch=True, direction=True)
        with self.assertRaises(ValueError):
            gate.check_pair(h, i, cove=True, finch=True)
        with self.assertRaises(ValueError):
            gate.check_pair(g, i, finch=True)
        with self.assertRaises(ValueError):
            gate.check_pair(f, h, cove=True)
        with self.assertRaises(ValueError):
            gate.check_pair(g, h, reef=True, cove=True)
        with self.assertRaises(ValueError):
            gate.check_pair(e, f, brake=True, reef=True)
        with self.assertRaises(ValueError):
            gate.check_pair(e, g, reef=True)

        for pair in ((a, e), (b, e), (c, e), (e, d)):
            with self.assertRaises(ValueError):
                gate.check_pair(*pair, wake=True)
        with self.assertRaises(ValueError):
            gate.check_pair(d, e, surf=True, wake=True)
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

        self.assert_scores(
            {"trial": "surf", "replay": gate.check.native.surf.profile()["executable"]},
            {
                "trial": "wake",
                "replay": gate.check.native.wake.profile()["executable"],
                "shaders": gate.check.native.wake.profile()["shaders"],
            },
        )

    def test_brake_and_reef(self):
        def trial(name):
            p = getattr(gate.check.native, name).profile()
            return {"trial": name, "replay": p["executable"], "shaders": p["shaders"]}

        wake, brake, reef = map(trial, ("wake", "brake", "reef"))
        for left, right in (
            (wake, brake),
            (brake, reef),
            (reef, trial("cove")),
            (trial("cove"), trial("finch")),
            (trial("finch"), trial("direction")),
            (trial("direction"), trial("wren")),
            (trial("wren"), trial("smooth")),
            (trial("smooth"), trial("lark")),
            (trial("lark"), trial("kestrel")),
        ):
            self.assert_scores(left, right)
            bad = copy.deepcopy(left)
            bad["shaders"]["quad"] = "0" * 64
            with self.assertRaises(ValueError):
                gate.check_scores(bad, right)

    def test_kestrel_supplement_hashes(self):
        def trial(name):
            profile = getattr(gate.check.native, name).profile()
            return {
                "trial": name,
                "replay": profile["executable"],
                "shaders": profile["shaders"],
            }

        left, right = trial("lark"), trial("kestrel")
        digest = gate.check.digest
        for label in ("camera", "resize", "stream", "vulkan"):
            name = "kestrel_" + label + ".json"

            def changed(path, name=name):
                return "f" * 64 if path.name == name else digest(path)

            with (
                self.subTest(label),
                patch.object(gate.check, "digest", changed),
                self.assertRaisesRegex(ValueError, "kestrel_" + label),
            ):
                gate.check_scores(left, right)

    def test_reject_stale_wake_evidence(self):
        left = {
            "trial": "surf",
            "replay": gate.check.native.surf.profile()["executable"],
        }
        pin = gate.check.native.wake.profile()
        right = {
            "trial": "wake",
            "replay": pin["executable"],
            "shaders": pin["shaders"],
        }
        read = gate.check.read

        def stale(path):
            record = read(path)
            if path.name == "wake.json":
                record["sizes"][0]["size"] = [1280, 720]
            return record

        with patch.object(gate.check, "read", stale), self.assertRaises(ValueError):
            gate.check_scores(left, right)

        def unpinned(path):
            record = read(path)
            if path.name == "EXPORT.json":
                del record["files"][
                    "zerosr/measurements/evidence/temporal/recurrent-30/surf.json"
                ]
            return record

        with (
            patch.object(gate.check, "read", unpinned),
            self.assertRaisesRegex(ValueError, "Surf evidence"),
        ):
            gate.check_scores(left, right)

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
