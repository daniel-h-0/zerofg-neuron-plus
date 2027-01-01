"""Check the shared first-arrival observation and the shorter phase scan."""

import re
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
        import kestrel_clock as clock


@unittest.skipIf(np is None, "requires NumPy")
class KestrelClock(unittest.TestCase):
    def setUp(self):
        self.original = clock.core.lark.sources(clock.core.lark.profile())
        self.files = self.original.copy()
        clock.compose(self.files)

    def test_packet(self):
        tally = self.files[clock.layout.TALLY]
        phase = self.files[clock.core.PHASE]
        self.assertIn(clock.FLAGS, tally)
        self.assertIn(clock.FLAGS, phase)
        # No motion from the future or from a changed ledger. The clock
        # can only read a command once the tally pass has actually run.
        self.assertIn("pc.st.x<.5 || pc.st.y>=.5", tally)
        self.assertIn("pc.st.x < .5 ? vec4(0.)", phase)
        self.assertEqual(phase.count("int pulse ="), 1)
        self.assertLess(phase.index("if (pc.st.x > .5)"), phase.index("int pulse ="))
        self.assertLess(phase.index("int pulse ="), phase.index("// Learn pace on"))
        self.assertIn("texelFetch(u_ago,ivec2(1,9),0).x", phase)
        self.assertIn("texelFetch(u_now,ivec2(0,9),0)", phase)
        bits = re.findall(r"(\w+)=(\d+)", clock.FLAGS)
        flags = [int(v) for _, v in bits]
        self.assertEqual(flags, [1 << i for i in range(11)])
        self.assertEqual(sum(flags), 2047)
        codes = np.arange(-2, 1 + sum(flags))
        self.assertTrue(np.array_equal(codes, codes.astype(np.float16)))

    def test_scope(self):
        changed = {k for k in self.files if self.files[k] != self.original.get(k)}
        self.assertEqual(
            changed, {clock.core.PHASE, clock.layout.TALLY, clock.core.v.PASS}
        )
        self.assertEqual(
            self.files[clock.layout.TALLY].count("registration(seed,taps)"), 1
        )
        self.assertNotIn("registration(", self.files[clock.core.PHASE])
        with self.assertRaises(ValueError):
            clock.compose(self.files)
        with self.assertRaises(ValueError):
            clock.phase(self.original[clock.core.PHASE].replace("Learn pace", "Forget"))

    def test_fallback(self):
        tally = self.files[clock.layout.TALLY]
        phase = self.files[clock.core.PHASE]
        # An ordinary patch flag would be interpreted differently on
        # a following frame. The rescue must also pass the independent
        # two-loss check in the phase shader before revising the vote.
        self.assertEqual(tally.count("rescue = PATCH | SUPPORT | LAP"), 1)
        self.assertIn("if (!broad && lap<fast", tally)
        self.assertIn("return flags>1 ? flags : rescue;", tally)
        self.assertIn("allow = t==0 || (t==2 && doubleError>", phase)
        self.assertLess(phase.index("(pulse&PATCH)"), phase.index("(pulse&SUPPORT)"))
        self.assertLess(
            phase.index("(pulse&SUPPORT)"), phase.index("if (strong && t!=option")
        )

    def test_stop_after_pairs(self):
        phase = self.files[clock.core.PHASE]
        self.assertIn("changed<20.; base+=2", phase)
        self.assertIn("for (int i = 0; i < 40; ++i)", phase)
        for line in phase.splitlines():
            if "changed" not in line or line.strip().startswith(
                ("float changed", "changed +=")
            ):
                continue
            self.assertRegex(line, r"changed *(?:== *0|(?:>=|<) *(?:8|12|20))\.")
            self.assertEqual(len(re.findall(r"\bchanged\b", line)), 1)
        # Exhaust every possible count after stopping on an even prefix.
        for n in range(20, 41, 2):
            for a in range(20, min(n, 21) + 1):
                for b in range(a, a + 41 - n):
                    self.assertEqual(
                        [a >= t for t in (1, 8, 12, 20)],
                        [b >= t for t in (1, 8, 12, 20)],
                    )


if __name__ == "__main__":
    unittest.main()
