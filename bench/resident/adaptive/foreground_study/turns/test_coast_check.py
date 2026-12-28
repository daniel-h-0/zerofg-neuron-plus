"""Keep the default-only clocked controls separate from the ordinary two-cache probe."""
from io import BytesIO
from pathlib import Path
import tempfile
import unittest

import coast_check
import coast_kit


class ClockedTest(unittest.TestCase):
    def test_endpoint_stream(self):
        out = BytesIO()
        coast_kit.stream(out, [bytes([k]) for k in range(25)])
        self.assertEqual(out.getvalue(), b"AGF1\x03" +
                         bytes([60, 2, 12]) + bytes(range(0, 25, 2)) +
                         bytes([40, 3, 8]) + bytes(range(0, 25, 3)) +
                         bytes([30, 4, 6]) + bytes(range(0, 25, 4)))

    def test_default_logs(self):
        with tempfile.TemporaryDirectory() as folder:
            logs, records = [], {}
            for h in ("720", "1080"):
                case = dict(prior=["abcd0123"], candidate=["abcd0123"], prior_cut=0,
                            candidate_cut=0, gap=2, fps=60, start=0, continued=False)
                records[h] = {"pair_0_2": case}
                for arm in ("prior", "candidate"):
                    f = Path(folder)/f"{arm}-{h}.log"
                    key = f"{arm} {h} pair_0_2"
                    f.write_text(f"frame {key} 0 1 abcd0123\n"
                                 f"decision {key} 0\n"
                                 f"time {key} 0 1 100 90 0 21 0\n"
                                 f"detail {key} 0 1 101 1 2 3 4 5 6\n"
                                 f"complete {arm} {h} 0\n")
                    logs.append(f)
            result = coast_check.check(records, logs, 1)
            self.assertEqual(len(result), 4)
            self.assertTrue(all(r["cache"] == "default" for r in result))
            original = f.read_text()
            for tag in ("frame", "decision", "time", "detail", "complete"):
                line = next(v for v in original.splitlines(True) if v.startswith(tag + " "))
                for damaged in (original.replace(line, ""), original+line):
                    f.write_text(damaged)
                    with self.assertRaises(ValueError):
                        coast_check.check(records, logs, 1)
            for damaged in (original + "pair_complete prior 720 0\n",
                            original.replace("abcd0123", "abcd0124"),
                            original.replace("101 1 2 3 4 5 6", "99 1 2 3 4 5 6"),
                            original.replace("101 1 2 3 4 5 6", "101 1 2 3 4 5 7")):
                f.write_text(damaged)
                with self.assertRaises(ValueError):
                    coast_check.check(records, logs, 1)


if __name__ == "__main__":
    unittest.main()
