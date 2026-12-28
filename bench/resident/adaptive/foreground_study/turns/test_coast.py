"""Exercise chronological calls and protected hidden targets without rendering."""
from io import BytesIO
import struct
from types import SimpleNamespace
import unittest

import coast


class TestCoast(unittest.TestCase):
    def test_common_chronology(self):
        records = list(coast.pairs())
        self.assertEqual(len(records), 26)
        self.assertEqual(sum(r["gap"]-1 for r in records), 46)
        for gap, count in ((2, 12), (3, 8), (4, 6)):
            clip = [r for r in records if r["gap"] == gap]
            self.assertEqual(len(clip), count)
            for slot, row in enumerate(clip):
                self.assertEqual(row["left"], slot*gap)
                self.assertEqual(row["right"], (slot+1)*gap)
                self.assertEqual(row["fps"]*gap, 120)
                self.assertEqual(row["slot"], slot)
            self.assertEqual(clip[-1]["right"], 24)

    def test_solver_sees_only_real_endpoints(self):
        images = [bytes([i, i+2, i+3, 255]) for i in range(25)]
        for clock in (0, 1):
            solver = SimpleNamespace(stdin=BytesIO(), stdout=BytesIO())
            scorer = SimpleNamespace(stdin=BytesIO(), stdout=BytesIO())
            request, hidden = BytesIO(), BytesIO()
            for pair in coast.pairs():
                slot, gap, rate = (pair[k] for k in ("slot", "gap", "fps"))
                a, b = [images[pair[k]] for k in ("left", "right")]
                request.write(struct.pack("<3I", slot, gap, round(1e9/rate)*clock))
                if not slot:
                    request.write(a)
                request.write(b)
                state = dict.fromkeys(coast.STATE, "0")
                state.update(flags="8", crc_a=coast.crc(a), crc_b=coast.crc(b))
                solver.stdout.write((",".join(state.values()) + "\n").encode())
                hidden.write(bytes([gap]))
                for k in range(1, gap):
                    estimate = a if k*2 <= gap else b
                    solver.stdout.write(estimate)
                    hidden.write(estimate + images[pair["left"]+k])
                    scorer.stdout.write(b"0,0,0,0,0,0\n")
            for p in (solver, scorer):
                p.stdout.seek(0)
            rows = list(coast.score(solver, scorer, images, "clear", 720, clock))
            self.assertEqual(len(rows), 46)
            self.assertEqual(solver.stdin.getvalue(), request.getvalue())
            self.assertEqual(scorer.stdin.getvalue(), hidden.getvalue())

    def test_bad_header(self):
        with self.assertRaises(ValueError):
            coast.ask(SimpleNamespace(stdout=BytesIO(b"1,2\n")), coast.STATE)


if __name__ == "__main__":
    unittest.main()
