import unittest
import dock


def fixture():
    rows = [f'S,{i+1},{9000000000+t},{i+1},0,0,0,0,0,1,0'
            for i, t in enumerate((0, 25000000, 2000000000, 2025000000))]
    result = {'start': 9025000000, 'end': 11025000000}
    begin = '\n'.join(['41.00', *rows[:2], '41.05'])
    end = '\n'.join(['43.00', *rows[2:], '43.05'])
    data = '\n'.join(f'{41+i*.25} 700000 5000000 0 4000000 80 615000000' +
                     ' 42000' * 12 + f' {41+i*.25+.01:.2f}' for i in range(9))
    return [result, '\n'.join(rows), begin, end, data]


class Dock(unittest.TestCase):
    def test_charge_boundary_is_thermal_only(self):
        args = fixture()
        args[-1] = args[-1].replace(' 80 ', ' 81 ', 3)
        for allow in (False, True):
            with self.assertRaisesRegex(ValueError, 'charge changed'):
                dock.attach(*args, allow_thermal_only=allow)
        args[-1] = args[-1].replace('5000000 0', '5000000 -42847', 1)
        result = dock.attach(*args, allow_thermal_only=True)
        self.assertEqual(result['charge_span_pct'], 1)
        self.assertNotIn('battery_pct', result)
        self.assertFalse(any(k.startswith('usb_') for k in result))
        args[-1] = args[-1].replace(' 80 ', ' 79 ', 1)
        with self.assertRaisesRegex(ValueError, 'charge changed'):
            dock.attach(*args, allow_thermal_only=True)

    def test_mixed_supply_keeps_only_qualified_temperatures_and_clocks(self):
        args = fixture()
        args[-1] = args[-1].replace('5000000 0', '5000000 -42847', 1)
        with self.assertRaisesRegex(ValueError, 'zero battery current'):
            dock.attach(*args)
        result = dock.attach(*args, allow_thermal_only=True)
        self.assertEqual(result['nonzero_battery_readings'], 1)
        self.assertEqual((result['samples'], result['gpu_peak_c']), (7, 42))
        self.assertFalse(any(k.startswith('usb_') for k in result))
        args[-1] = args[-1].replace(' 42000 ', ' -1 ', 1)
        with self.assertRaisesRegex(ValueError, 'thermal data'):
            dock.attach(*args, allow_thermal_only=True)

    def test_interior_only(self):
        data = dock.attach(*fixture())
        self.assertEqual((data['samples'], data['observed_s'], data['usb_mean_w']), (7, 1.5, 3.5))
        self.assertAlmostEqual(data['usb_observed_j'], 5.25)

    def test_wrong_clock_source_power_and_duration(self):
        for pos, a, b in ((2, '41.05', '42.00'), (3, '43.', '44.'), (1, 'S,3,', 'R,3,'),
                          (4, '5000000 0', '5000000 123'), (4, '41.01', '41.13')):
            args = fixture()
            self.assertIn(a, args[pos])
            args[pos] = args[pos].replace(a, b)
            with self.subTest(pos=pos, a=a), self.assertRaises(ValueError):
                dock.attach(*args)
        args = fixture()
        args[0]['start'] += 1
        with self.assertRaisesRegex(ValueError, 'source interval'):
            dock.attach(*args)

    def test_same_observation_twice(self):
        args = fixture()
        rows = args[2].splitlines()
        rows[2] = rows[1]
        args[2] = '\n'.join(rows)
        with self.assertRaisesRegex(ValueError, 'fresh source'):
            dock.attach(*args)
