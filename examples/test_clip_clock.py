"""Clocked endpoints, warm-up and trace association."""
import unittest

if __package__:
    from . import clip_clock as clock
else:
    import clip_clock as clock


class Clock(unittest.TestCase):
    def test_layout(self):
        for label, count in [("2", 11), ("4", 15), ("mixed", 8)]:
            factor, ends, hidden = clock.schedule(label)
            self.assertEqual(len(hidden), count)
            self.assertFalse(set(ends) & set(hidden))
            self.assertEqual(hidden, sorted(set(hidden)))
            self.assertEqual(len(hidden), (len(ends)-1)*(factor-1))
        self.assertEqual(clock.schedule("mixed")[2], [1, 4, 7, 10, 13, 16, 19, 21])
        with self.assertRaises(ValueError):
            clock.schedule("1")

    def test_trace(self):
        text = ("pair,elapsed_ns,projected,cut,accelerated\n"
                "0,20,1,0,0\n1,40,1,0,0\n2,20,1,0,1\n")
        self.assertEqual(clock.decisions(text, [20, 40, 20])[-1]["accelerated"], 1)
        for bad in [text.replace("40", "39"), text.replace("0,20,1", "0,20,0"),
                    text.replace("1,40,1,0,0", "1,40,1,1,0"),
                    text.replace("0,20,1,0,0", "0,20,1,0,1"),
                    text.split("2,20")[0], text + "3,20,1,0,0\n"]:
            with self.assertRaises(ValueError):
                clock.decisions(bad, [20, 40, 20])


if __name__ == "__main__":
    unittest.main()
