import unittest

from pair_telemetry import bounds, measure, work_interval
from test_pair_delivery import log


def points():
    return "\n".join(f"{t} {ua} 9000000 0 4200000 80 615000000 " +
                     "40000 41000 43000 44000 " + "48000 " * 7 + str(gpu)
                     for t, ua, gpu in ((.6, 900000, 71000), (1, 100000, 48100),
                                         (1.2, 100000, 48000), (1.6, 300000, 50000),
                                         (2, 300000, 49000), (2.09, 900000, 72000)))


class Telemetry(unittest.TestCase):
    def test_done_intervals(self):
        graphics = ("meta,open_ms=100,warm=1,steady=2,paced=1\n"
                    "sample,3\nframe,measured,ready_ms,cadence_ms\n"
                    "0,0,500,0\n1,1,11,16\n2,1,12,17\nPASS\n")
        self.assertEqual(work_interval(graphics), (.605, .633))
        for bad in ("PASS", "paced=1", "2,1,12", "1,1,11,16"):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                work_interval(graphics.replace(bad, "0"))
        self.assertEqual(work_interval(log()), (.826, .933))

    def test_epoch_ambiguity(self):
        lo, hi = bounds(500, 510.2, 2, 10)
        self.assertAlmostEqual(lo, 502.21)
        self.assertAlmostEqual(hi, 510)
        with self.assertRaises(ValueError):
            bounds(500, 509, 2, 10)
        with self.assertRaises(ValueError):
            bounds(500, 520, 2, 10)

    def test_integrate_whole_dock(self):
        result = measure(points(), 1, 2.1)
        self.assertEqual(result["samples"], 4)
        self.assertEqual(result["observed_s"], 1.)
        self.assertEqual(result["usb_mean_w"], 1.98)
        self.assertEqual(result["usb_observed_j"], 1.98)
        self.assertEqual(result["gpu_peak_c"], 50)
        self.assertEqual(result["gpu_delta_c"], .9)
        self.assertEqual(result["nsp_peak_c"], 44)

    def test_refuse_incomplete_or_charging(self):
        for before, after in (("1.2 ", "1.0 "), ("1.2 ", "1.02 "), ("4200000", "?"),
                              (" 0 ", " -500 "), (" 80 ", " 79 "), (" 48000 ", " "),
                              ("1.6 ", "nan "), ("100000 ", "0 ")):
            with self.subTest(before=before), self.assertRaises(ValueError):
                measure(points().replace(before, after, 1), 1, 2.1)
        with self.assertRaises(ValueError):
            measure(points(), 1, 3.9)


if __name__ == "__main__":
    unittest.main()
