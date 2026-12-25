"""Verify the phase checks without needing a recording."""
import unittest

if __package__:
    from . import clip_reference_check as check
    from .test_clip_substep import group
else:
    import clip_reference_check as check
    from test_clip_substep import group


class PhaseTotals(unittest.TestCase):
    def setUp(self):
        self.ref, self.rows, _ = group(4, 3)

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
