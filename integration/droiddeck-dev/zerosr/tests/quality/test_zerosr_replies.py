"""The response mask is in source order, including the drained source."""

import hashlib
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

BENCH = Path(__file__).resolve().parents[2] / "temporal_bench"
sys.path.insert(0, str(BENCH))
try:
    import replies as bench
finally:
    sys.path.pop(0)


class ResponseCoverage(unittest.TestCase):
    def test_masks_vary_phase_and_match_scored_count(self):
        for n in (36, 48):
            dropped = set()
            for i in range(24):
                hits = {k: bench.mask(k, i, n) for k in bench.CASES}
                self.assertEqual(hits["all"], "1" * n)
                self.assertEqual(hits["none"], "0" * n)
                self.assertEqual(hits["once"].count("0"), 1)
                dropped.add(hits["once"].index("0"))
                for k, bits in hits.items():
                    self.assertEqual(len(bits), n)
                    self.assertFalse(set(bits) - set("01"))
                    self.assertEqual(bits, bench.mask(k, i, n))
                for k in ("half", "burst", "irregular"):
                    self.assertEqual(hits[k][14:].count("1"), (n - 14) // 2)
                self.assertNotIn("00", hits["half"])
                self.assertIn("0000", hits["burst"][14:])
                self.assertEqual(
                    hits["eight"][14:].count("0"), hits["scattered"][14:].count("0")
                )
            self.assertGreaterEqual(min(dropped), 14)
            self.assertEqual(len(dropped), min(n - 14, 24))
        for bad in (("single", 0, 36), ("none", -1, 36), ("once", 0, 14)):
            with self.assertRaises(ValueError):
                bench.mask(*bad)

    def test_trace_requires_both_counters_and_phase(self):
        n = 36
        labels = [f"{j + 12} {j % 4} 0.125 0.375" for j in range(n)]
        trace = [
            f"{j + 12} {j % 4} 0 {max(0, j - 6)} 420" + (" 1 3 99" if j >= 7 else "")
            for j in range(n)
        ]
        log = (
            "Matched 18 of 36 knot replies. Timings exclude inference.\n"
            "Grid dispatches or matched responses: 18"
        )
        flags = "10" * 18
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory) / "shown"
            out.write_bytes(bytes(n * 4))

            def check(rows=trace, stderr=log, bits=flags):
                return bench.validate(
                    "\n".join(rows), stderr, labels, out, bits, 1, True
                )

            self.assertEqual(check(), 29)
            for mutation in (
                {"rows": trace[:-1]},
                {"rows": [trace[1], *trace[1:]]},
                {"rows": trace[:-1] + [trace[-1].replace("1 3 99", "0 3 99")]},
                {"stderr": log.splitlines()[0]},
                {"stderr": log.splitlines()[1]},
                {"bits": flags[:-1]},
                {"bits": flags[:-1] + "2"},
                {"bits": "1" * n},
            ):
                with self.assertRaises(ValueError):
                    check(**mutation)
            out.write_bytes(bytes(4 * (n + 1)))
            with self.assertRaises(ValueError):
                check()

    def test_require_complete_frames(self):
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory) / "shown"
            out.write_bytes(b"abcdWXYZ")
            self.assertEqual(
                list(bench.pictures(out, 2, 4)),
                [hashlib.sha256(s).digest() for s in (b"abcd", b"WXYZ")],
            )
            for n in (1, 3):
                with self.assertRaises(ValueError):
                    list(bench.pictures(out, n, 4))

    def test_stale_packet_must_have_no_effect_on_single_frame(self):
        args = SimpleNamespace(jitter=False)

        def render(_, name, temp):
            hits = bench.mask(name, 0, 36)
            frames = list(hits)
            if name == "half":
                frames[-1] = "1"
            return {"hits": hits}, frames

        with mock.patch.object(bench, "replay", side_effect=render):
            with self.assertRaisesRegex(ValueError, "spatial result"):
                bench.sweep(args, None)
            args.jitter = True
            self.assertEqual(set(bench.sweep(args, None)), set(bench.CASES))


if __name__ == "__main__":
    unittest.main()
