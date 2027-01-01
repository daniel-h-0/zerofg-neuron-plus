import copy
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

HERE = Path(__file__).resolve().parent
if np is not None:
    with patch.object(sys, "path", [str(HERE), *sys.path]):
        import kestrel_replies as packets


@unittest.skipIf(np is None, "requires NumPy")
class KestrelReplies(unittest.TestCase):
    def setUp(self):
        self.score = {
            "phase": "0" * 25,
            "metrics": [[1.0] * n for n in [12, 11, 8, 12, 12, 12]],
        }
        self.result = {}
        for j, name in enumerate(packets.MISSES):
            first = packets.pattern(name).find("0")
            frames = [f"{i + (128 * j if i >= first else 0):064x}" for i in range(32)]
            self.result[name] = dict(copy.deepcopy(self.score), frames=frames)

    def test_moving_windows(self):
        self.assertEqual(packets.pattern("start"), "1" * 20 + "0" + "1" * 11)
        self.assertEqual(packets.pattern("last"), "1" * 31 + "0")
        self.assertEqual(packets.pattern("split"), "1" * 20 + "001110011111")
        self.assertEqual(packets.pattern("half"), "1" * 20 + "01" * 6)
        self.assertEqual(packets.pattern("block"), "1" * 20 + "0" * 6 + "1" * 6)
        self.assertEqual(packets.pattern("offline"), "0" * 32)
        self.assertEqual(packets.pattern("ready"), "1" * 32)
        with self.assertRaises(ValueError):
            packets.pattern("missing")

    def test_missed_drain_affects_only_last_output_and_last_pair(self):
        for arr in self.result["last"]["metrics"][:-1]:
            arr[-1] = 2.5
        packets.verify(self.result, self.score)
        for arr in self.result["last"]["metrics"][:-1]:
            arr[-2] = 2.5
            with self.assertRaisesRegex(ValueError, "score before"):
                packets.verify(self.result, self.score)
            arr[-2] = 1.0

    def test_reject_bad_coverage(self):
        for change in [
            lambda d: d.pop("last"),
            lambda d: d["last"]["frames"].pop(),
            lambda d: d["ready"]["frames"].__setitem__(7, "c" * 64),
            lambda d: d["start"]["frames"].__setitem__(20, d["ready"]["frames"][20]),
            lambda d: d["block"].update(phase="0" * 24 + "3"),
            lambda d: d["split"]["metrics"][3].pop(),
            lambda d: d["offline"]["metrics"][5].__setitem__(6, 100.0),
            lambda d: d["half"]["metrics"][4].__setitem__(6, float("nan")),
            lambda d: d["ready"]["metrics"][1].__setitem__(1, 3.0),
            lambda d: d["offline"]["frames"].__setitem__(11, "not a hash"),
        ]:
            data = copy.deepcopy(self.result)
            change(data)
            with self.assertRaises(ValueError):
                packets.verify(data, self.score)


if __name__ == "__main__":
    unittest.main()
