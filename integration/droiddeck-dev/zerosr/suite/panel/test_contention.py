"""The previous generation call may still own the DSP at the next fold."""
import unittest

import readback


def call(a, b, allowed=1):
    return {'L': [a, a, a, b, allowed, 25000000]}


class Contention(unittest.TestCase):
    def setUp(self):
        self.source = {1: call(90, 130), 2: call(130, 150), 3: call(152, 200),
                       4: {'F': (100, 105, 106, 185, 1, 0),
                           'U': (107, 112, 185, 1, 0, 0),
                           'H': (114, 119, 160, 179, 186, 1)}}
        self.window = [{'id': 4, 'corrected': 0}]

    def result(self):
        return readback.contention(self.source, self.window)

    def test_neighbouring_calls(self):
        result = self.result()
        self.assertEqual(result['wait_ns'], 41)
        self.assertEqual(result['occupied_ns'], 11 + 20 + 8)
        counts = result['counts']
        self.assertEqual(counts['late_with_overlap'], 1)
        self.assertEqual(counts['generating_at_sample'], 1)
        self.assertEqual(counts['applied_while_contended'], 0)

    def test_endpoint_contacts_and_disabled_call(self):
        self.source.update({1: call(80, 100), 2: call(119, 159, allowed=0), 3: call(160, 220)})
        result = self.result()
        self.assertEqual(result['occupied_ns'], 0)
        self.assertNotIn('generating_at_sample', result['counts'])
        self.assertEqual(result['counts']['late_with_overlap'], 0)

    def test_no_lease(self):
        self.source[4].pop('H')
        self.assertEqual(self.result()['counts']['missing_call'], 1)
        self.source[4]['U'] = (107, 185, 185, 0, 0, 0)
        result = self.result()
        self.assertEqual(result['counts']['prefix_timeout'], 1)
        self.assertNotIn('late', result['counts'])
        self.assertIsNone(result['occupied_ms'])
        self.source[4].pop('U')
        self.assertEqual(self.result()['counts']['missing_decision'], 1)
        self.source[4]['F'] = (100, 105, 106, 185, 0, 0)
        self.assertEqual(self.result()['counts']['prefix_failed'], 1)

    def test_reject_double_booking(self):
        self.source[2] = call(129, 151)
        with self.assertRaisesRegex(ValueError, 'overlapping generation'):
            self.result()

    def test_join_events(self):
        import test_panel
        result = readback.inspect(test_panel.events(timings=True), 50, 54)
        self.assertEqual(result['contention']['counts']['htp_calls'], 1)
        self.assertEqual(result['contention']['wait_ns'], 0)
        self.assertNotIn('contention', readback.inspect(test_panel.events(), 50, 54))
