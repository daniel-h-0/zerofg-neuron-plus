"""Both native candidates must match their scored builds and the same worker package."""

import copy
import unittest

import merlin_preflight as gate


class MerlinPackage(unittest.TestCase):
    def setUp(self):
        self.meta = gate.results.manifest()

        def side(name):
            pin = getattr(gate.check.native, name).profile()
            return {
                "native": {
                    "trial": name,
                    "replay": pin["executable"],
                    "layout": pin["source"]["jsr_acc.h"],
                    "droiddeck": "a",
                    "zerofg": "b",
                    "ndk": "c",
                    "pairCheck": "d",
                    "shaders": pin["shaders"],
                },
                "comparison": {
                    "shared/workers/owner1080": "yes",
                    **{"coast/staging/" + key: name for key in gate.check.MODULES},
                },
            }

        self.left = side("kestrel")
        self.right = side("merlin")

    def test_only_the_two_modules_differ(self):
        gate.compare(self.left, self.right, self.meta)
        for key in self.right["comparison"]:
            changed = copy.deepcopy(self.right)
            changed["comparison"][key] = (
                "no" if key.startswith("shared/") else self.left["comparison"][key]
            )
            with self.assertRaises(ValueError):
                gate.compare(self.left, changed, self.meta)

    def test_measured_programs_and_sources(self):
        for key in self.right["native"]:
            trial = copy.deepcopy(self.right)
            trial["native"][key] = "changed"
            with self.assertRaises(ValueError):
                gate.compare(self.left, trial, self.meta)
        self.meta["programs"]["merlin"] = self.meta["programs"]["kestrel"]
        with self.assertRaises(ValueError):
            gate.compare(self.left, self.right, self.meta)
