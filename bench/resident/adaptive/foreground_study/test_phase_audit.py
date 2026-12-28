import csv
import io
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

import phase_audit as audit
from run import COLUMNS


def sample(phase, loss=False, **updates):
    # One red channel changes between correct and a miss of exactly 64 levels.
    old, new = (0, 1) if loss else (1, 0)
    row = dict(clip="motion", height=720, gap=3, start=9, phase=phase,
               before_flags=1, after_flags=1, arm="candidate", zone=-1,
               pixels=1280 * 720, changed=1,
               e0=old * 64, e1=new * 64, q0=old * 4096, q1=new * 4096,
               severe0=old, severe1=new, fixed=old, added=new,
               best_tile=-old / 48, worst_tile=new / 48,
               x=32 if loss else -1, y=32 if loss else -1)
    return {**row, **updates}


def load(rows):
    with TemporaryDirectory() as folder:
        path = Path(folder) / "test.csv"
        with path.open("w") as stream:
            writer = csv.DictWriter(stream, fieldnames=COLUMNS.split(","))
            writer.writeheader()
            writer.writerows(rows)
        return audit.load([path], "candidate")


class PhaseAudit(unittest.TestCase):
    def test_count_only_full_frames_and_selected_arm(self):
        data = load([sample(1), sample(1, zone=0), sample(2, arm="disabled"), sample(2, loss=True)])
        output = io.StringIO()
        self.assertFalse(audit.report(data, output, "phase"))
        first, second = csv.DictReader(io.StringIO(output.getvalue()))
        self.assertEqual((first["targets"], first["net"], first["phase_ok"]), ("1", "-1", "1"))
        self.assertEqual((second["net"], second["phase_ok"], second["frame"]), ("1", "0", "11"))

    def test_no_rounding_and_optional_target_gate(self):
        tied = load([sample(1, gap=2), sample(1, gap=2, start=11, loss=True)])
        self.assertTrue(audit.report(tied, io.StringIO(), "phase"))
        self.assertFalse(audit.report(tied, io.StringIO(), "target"))
        # One RGB level is invisible at six decimal places on a full frame.
        tiny = load([sample(1, gap=2, loss=True, e1=1, q1=1, severe1=0, added=0)])
        self.assertFalse(audit.report(tiny, io.StringIO(), "phase"))
        # Lower absolute error, but one more severe pixel.
        severe = load([sample(1, gap=2, loss=True, e0=90, q0=2700, best_tile=-1)])
        self.assertFalse(audit.report(severe, io.StringIO(), "phase"))

    def test_invalid(self):
        cases = [
            [sample(1, arm="disabled")], [sample(1)], [sample(1), sample(1), sample(2)],
            [sample(1, gap=1)], [sample(0, gap=2)], [sample(2, gap=2)],
        ]
        for mutation in [dict(pixels=100), dict(fixed=0), dict(changed=0),
                         dict(q0=400000), dict(x=0), dict(worst_tile="NaN")]:
            cases.append([sample(1, gap=2, **mutation)])
        for rows in cases:
            with self.subTest(rows=rows), self.assertRaises(ValueError):
                load(rows)

    def test_frozen_reference(self):
        control = load([sample(1, gap=2)])
        audit.verify_reference(control, control)
        for change in [dict(start=12), dict(before_flags=0), dict(loss=True)]:
            with self.subTest(change=change), self.assertRaises(ValueError):
                audit.verify_reference(load([sample(1, gap=2, **change)]), control)


if __name__ == "__main__":
    unittest.main()
