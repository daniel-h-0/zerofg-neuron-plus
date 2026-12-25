"""Check paired midpoint totals and scope without the F1 recording."""
from hashlib import sha256
import unittest

if __package__:
    from . import clip_substep as study
else:
    import clip_substep as study


def group(factor, phase=1):
    common = dict(start="1176", sample_stride="1", factor=str(factor), phase=str(phase), mode="69",
                  rgba="a"*64, category="regular", quiet="0", same="0", stride="1")
    numbers = dict(abs_hold=3, abs_next=2, abs_blend=7, absolute=2,
                   severe_hold=0, severe_next=0, severe_blend=0, severe=0)
    rows = [dict(**common, **{k: str(v) for k, v in numbers.items()},
                 a=str(a), b=str(a+factor), target=str(a+phase), near="", pause="unknown",
                 output=sha256(str(a).encode()).hexdigest()) for a in range(1176, 1224, factor)]
    hashes = "".join(r["output"] for r in rows)
    count = len(rows)
    ref = dict(**common, center_s="10", frames=str(count), near="0", pause="0", lower=str(count),
               lower_all="0", outputs=sha256(hashes.encode("ascii")).hexdigest(),
               **{k: str(v*count) for k, v in numbers.items()})
    return ref, rows, [dict(r, mode="70") for r in rows]


class Substep(unittest.TestCase):
    def test_wins_losses_and_ties(self):
        ref, left, right = group(2)
        for i, score in enumerate((1, 3, 2)):
            right[i].update(absolute=str(score), output=str(i)*64)
        result = study.compare(ref, left, right[::-1])
        self.assertEqual((result["changed"], result["better"], result["worse"]), (3, 1, 1))
        self.assertEqual(int(result["absolute_69"]), result["absolute_70"])
        self.assertNotEqual(result["outputs_69"], result["outputs_70"])

    def test_same_scores_do_not_excuse_changed_multiframe_output(self):
        ref, left, right = group(4)
        self.assertEqual(study.compare(ref, left, right)["changed"], 0)
        right[0]["output"] = "a"*64
        with self.assertRaisesRegex(ValueError, "single midpoint"):
            study.compare(ref, left, right)

    def test_requires_same_targets_controls_and_complete_pairs(self):
        ref, left, right = group(2)
        for edit in (dict(a="0"), dict(b="8"), dict(target="7"), dict(mode="69"),
                     dict(abs_blend="8"), dict(output="invalid"), dict(severe="1"),
                     dict(absolute="3"), dict(absolute="-1", output="c"*64)):
            with self.subTest(edit=edit), self.assertRaises(ValueError):
                study.compare(ref, left, [dict(right[0], **edit), *right[1:]])
        with self.assertRaises(ValueError):
            study.compare(ref, left, right[1:])
