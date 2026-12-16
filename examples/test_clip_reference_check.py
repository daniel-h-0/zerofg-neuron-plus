"""Verify the phase checks without needing a recording."""
from hashlib import sha256
import unittest

if __package__:
    from . import clip_reference_check as check
else:
    import clip_reference_check as check


class PhaseTotals(unittest.TestCase):
    def setUp(self):
        shared = dict(start="1176", sample_stride="1", factor="4", phase="3", mode="69",
                      rgba="a"*64, category="regular", quiet="0", same="0", stride="1")
        numbers = dict(abs_hold="3", abs_next="2", abs_blend="7", absolute="2",
                       severe_hold="0", severe_next="0", severe_blend="0", severe="0")
        self.rows = [dict(**shared, **numbers, a=str(a), b=str(a+4), target=str(a+3),
                          near="", pause="unknown", output=sha256(str(a).encode()).hexdigest())
                     for a in range(1176, 1224, 4)]
        hashes = "".join(r["output"] for r in self.rows)
        self.ref = dict(**shared, frames="12", near="0", pause="0", lower="12", lower_all="0",
                        outputs=sha256(hashes.encode()).hexdigest(),
                        **{k: str(12*int(v)) for k, v in numbers.items()})

    def test_order_and_strict_wins(self):
        check.check_phase(self.ref, self.rows[::-1])
        with self.assertRaisesRegex(ValueError, "lower_all"):
            check.check_phase(dict(self.ref, lower_all="12"), self.rows)

    def test_incomplete_or_repeated(self):
        for bad in (self.rows[1:], self.rows[1:]+self.rows[1:2]):
            with self.assertRaisesRegex(ValueError, "pair"):
                check.check_phase(self.ref, bad)

    def test_target_inputs_and_generated_hashes(self):
        for change in (dict(target="1178"), dict(b="1181"), dict(rgba="b"*64),
                       dict(absolute="7"), dict(output=self.rows[1]["output"])):
            with self.assertRaises(ValueError):
                check.check_phase(self.ref, [dict(self.rows[0], **change), *self.rows[1:]])
