"""Run with python -m unittest discover -s suite/panel on Linux."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

import instrument
import readback

HERE = Path(__file__).resolve().parent


def events(shared=False, error=0, timings=False, identity=None, engine=3, direct=False, blit=None, exchange=None):
    lines = []
    def add(t, op, key, *args):
        fields = [op, len(lines) + 1, t, key, *args, *([0] * (7 - len(args)))]
        lines.append(','.join(map(str, fields)))
    def source(t, key):
        add(t, 'S', key, key + 12, key + 100, t - 4, t - 3, 1, 63)
        add(t, 'R', key, 3, 2, 1280, 720, 1920, 1080)
        if key == 2 and identity is not None:
            add(t, 'I', key, *identity)
    source(30, 1)
    if timings:
        add(49, 'F', 14, 47, 48, 49, 53, 1, 1)
    source(50, 2)
    add(52, 'A', 14, 1)
    source(54, 3)
    add(56, 'A', 15, 0)
    if timings:
        # Asynchronous results can arrive in any order. One prefix is
        # late, one returns a correction and one older request is unpaired.
        add(56, 'F', 15, 51, 52, 53, 55, 1, 1)
        add(57, 'U', 15, 56, 56, 56, 0, 0, 1)
        add(58, 'H', 14, 50, 51, 51, 52, 52, 1300)
        add(59, 'U', 14, 49, 50, 53, 1, 1, 1)
        add(59, 'H', 7, 10, 11, 12, 13, 14, 4000)
    # A later draw may already be recorded when an earlier pair becomes ready.
    if engine == 3:
        add(60, 'W', 2, 51, 52, 53, 55, 57, 59)
    if timings:
        add(61, 'L', 2, 57, 58, 58, 59, 1, 25000000)
    if engine == 3:
        add(61, 'N', 2, 14, 11, 12, 2, 2, 3)
    if exchange is not None:
        add(61, 'E', 2, *exchange)
    if engine is not None:
        add(62, 'Q', 2, 2, 2 if engine == 3 else 1, 1, engine, *((3, 6) if direct else ()))
    if direct:
        add(63, 'V', 2, 62, 62, 62, 63)
    if blit is not None:
        add(63, 'B', 2, *blit)
    add(63, 'G', 2, 1, 1, int(engine == 3), int(engine == 3), *((12, 18) if direct else ()))
    add(64, 'T', 2, 40, 64, 0, 1, *((1056964609, 60) if direct else ()))
    add(65, 'D', 2, 40, 1, *((62, 53) if direct else ()))
    add(67, 'T', 2, 41, 67, 1, 1, 0, 81 if direct else 0)
    add(68, 'D', 2, 41, 1)
    add(100, 'P', 2, 41, 71, 95, 90, 0)
    add(100, 'P', 2, 40, 69, 95, 0 if error else 90 if shared else 72, error)
    source(121, 4)
    return '\n'.join(lines) + '\n'


class PanelCheck(unittest.TestCase):
    def test_cold_exchange_requires_single_private_writer(self):
        original = (HERE.parent.parent / "app/core/ZeroSettings.kt").read_text()
        line = '            if (fg == "neuron") appendLine("neuron_exchange=ready")\n'
        text = instrument.reserve_exchange(original)
        self.assertEqual(text.count(line), 1)
        self.assertEqual(text.replace(line, ''), original)
        self.assertLess(text.index(line), text.index('appendLine("dump_frames=0")'))
        for wrong in (text, original + original, original.replace("compositorKeys", "other")):
            with self.assertRaises(ValueError):
                instrument.reserve_exchange(wrong)

    def test_neuron_real_exchange(self):
        self.assertNotIn('real_copied', readback.inspect(events(), 45, 110)['engines']['neuron'])
        for mode, capable, used in ((0, 0, 0), (1, 0, 0), (2, 1, 0), (1, 1, 0), (1, 1, 1)):
            trace = events(exchange=(mode, capable, used, 1, 1920, 1080), blit=(2, 2, 3, 1, 62, 63))
            got = readback.inspect(trace, 45, 110)['engines']['neuron']
            self.assertEqual((got['real_control'], got['real_requested']), (mode == 2, mode == 1))
            self.assertEqual((got['real_compatible'], got['real_exchanged']), (capable, used))
            self.assertEqual(got['real_copied'], 1 - used)
            self.assertEqual(got['real_exchanged_pixels'], used * 1920 * 1080)
            self.assertEqual(got['linear_sent'], 2)
        for bad in [(3, 1, 0, 0), (1, 0, 1, 0), (2, 1, 1, 0), (0, 1, 1, 0), (1, 1, 1, 2),
                    (1, 2, 0, 0), (1, 1, 2, 0)]:
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                readback.parse(events(exchange=(*bad, 1920, 1080)))
        with self.assertRaises(ValueError):
            readback.parse(events(exchange=(1, 1, 1, 0, 1280, 720)))
        with self.assertRaises(ValueError):
            readback.parse(events(engine=2, exchange=(0, 0, 0, 0, 1920, 1080)))

    def test_neuron_queued_blit_preserves_observation_window(self):
        # Select the source at 50. Its send ends at 63 and both presentation
        # callbacks arrive at 100. Neither timestamp moves the window edge.
        layer = [1, 49, 53, 72, 90, 121]
        for end in (53, 110):
            control = readback.inspect(events(), 45, end, layer, 10)
            for linear in (0, 2):
                trace = events(blit=(linear, linear, 3, 1, 62, 63))
                out = readback.inspect(trace, 45, end, layer, 10)
                self.assertEqual((out['start'], out['end']), (45, end))
                self.assertEqual(out['unique_per_second'], 2 * readback.UT / (end - 45))
                self.assertEqual(out['layer_samples'], control['layer_samples'])
                self.assertEqual(out['frames'], control['frames'])

    def test_neuron_queued_blit(self):
        # The display later sacrifices one phase. It was still blitted.
        for linear in (0, 2):
            t = events(blit=(linear, linear, 3, 1, 62, 63))
            out = readback.inspect(t, 45, 110)
            route = out['engines']['neuron']
            self.assertEqual((route['queued_attempts'], route['queued_success']), (1, 1))
            self.assertEqual((route['linear_sent'], route['ring_sent']), (linear, 2 - linear))
            self.assertEqual(out['ms']['neuron_send_queued']['n'], 1)
        for bad in [(2, 2, 3, 0, 62, 63), (2, 2, 3, 1, 61, 63), (2, 2, 3, 1, 63, 64),
                    (2, 1, 3, 1, 62, 63), (1, 2, 3, 1, 62, 63), (0, 2, 3, 1, 62, 63),
                    (2, 2, 2, 1, 62, 63)]:
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                readback.parse(events(blit=bad))
        with self.assertRaises(ValueError):
            readback.parse(events(engine=2, blit=(0, 0, 2, 1, 62, 63)))

    def test_gpu_direct(self):
        trace = events(engine=2, direct=True)
        out = readback.inspect(trace, 45, 110, [25, 72, 90, 120], 18)
        engine = out['engines']['gpu']
        for field in ('plan_paced', 'unallocated', 'submit_wait', 'pairs', 'both_ids',
                      'distinct_ids', 'generated_exact', 'real_exact'):
            self.assertEqual(engine[field], 1, field)
        self.assertEqual(engine['before_refill'], 3)
        self.assertEqual(engine['requested'], 2)
        self.assertEqual(out['ms']['gpu_submit_through_wait']['n'], 1)
        self.assertEqual(out['ms']['gpu_signal_minus_target']['n'], 1)
        frame = out['frames'][0]
        self.assertEqual(frame['gpu']['pair'], [12, 18])
        gen, real = frame['slots']
        self.assertEqual(gen['interpolation'], .5 + 2 ** -24)
        self.assertEqual((gen['planned'], gen['target'], gen['desired']), (60, 62, 53))
        self.assertEqual((real['planned'], real['target'], real['desired']), (81, 0, 0))
        self.assertNotIn('interpolation', real)
        self.assertEqual(out['phases']['generated_1']['over_half_period_late'], 1)
        self.assertNotIn('targeted', out['phases']['real'])
        for error in (0, 4):
            out = readback.inspect(events(shared=True, engine=2, direct=True, error=error), 45, 110)
            self.assertNotIn('gpu_signal_minus_target', out['ms'])
        for engine in (0, 3, None):
            with self.assertRaises(ValueError):
                readback.inspect(events(engine=engine, direct=True), 45, 110)

    def test_bad_gpu_rows(self):
        trace = events(engine=2, direct=True)
        for before, after in (('2,1,1,2,3,6', '2,1,1,2,3,9'), ('2,1,1,2,3,6', '2,1,1,2,2,6'),
                              ('62,62,62,63', '61,62,62,63'), ('62,62,62,63', '62,63,62,63'),
                              ('1056964609', '1065353216'), ('1056964609', '0'),
                              ('1,1,0,81', '1,1,1,81'), ('62,53', '53,62'), ('62,53', '0,53')):
            self.assertEqual(trace.count(before), 1)
            with self.assertRaises(ValueError, msg=after):
                readback.inspect(trace.replace(before, after), 45, 110)

    def test_guarded_observation(self):
        hook = (HERE.parents[1] / "compositor/jitter_sr_hook.h").read_text()
        observed = instrument.hook(hook)
        self.assertEqual(observed.count("zpanel_event('I',"), 1)
        self.assertEqual(observed.count("jsr_proxy_focus("), hook.count("jsr_proxy_focus("))

        def check(*fields):
            return readback.inspect(events(identity=fields), 45, 110)['counts']
        cold = check(0, 8, 99, 212, 0, 0)
        self.assertEqual(cold['identity_unmatched'], 1)
        self.assertEqual(cold['unmatched_full_cold'], 1)
        gap = check(0, 153, 99, 212, 98, 211)
        self.assertEqual(gap['unmatched_gap'], 1)
        self.assertEqual(gap['unmatched_equal_steps'], 1)
        late = check(1, 153 | 256, 99, 212, 98, 211)
        self.assertEqual(late['after_long_recording_latest'], 1)
        conflict = check(0, 153 | 256 | 512, 99, 212, 98, 211)
        self.assertEqual(conflict['head_binding_conflict_unmatched'], 1)
        self.assertEqual(conflict['after_long_recording_unmatched'], 1)
        self.assertEqual(check(0, 8193, 97, 211, 97, 210)['serial_ahead_unmatched'], 1)
        self.assertEqual(check(2, 1025, 99, 211, 97, 210)['newer_head_timed'], 1)
        self.assertEqual(check(0, 2048, 99, 211, 0, 0)['bad_commit_time_unmatched'], 1)
        self.assertEqual(check(0, 4096, 99, 211, 0, 0)['bad_head_time_unmatched'], 1)
        self.assertNotIn('unmatched_full_cold', gap)
        self.assertEqual(check(7, 1, 99, 212, 98, 211)['identity_focus'], 1)
        self.assertEqual(check(5, 64, 99, 212, 0, 0)['identity_unavailable'], 1)
        self.assertEqual(check(1, 4, 99, 212, 0, 0)['identity_latest'], 1)
        narrow = check(1, 131072, 99, 212, 0, 0)
        self.assertEqual(narrow['extended_ring'], 1)
        self.assertNotIn('extended_head', narrow)
        wide = check(1, 131072 | 65536, 99, 212, 0, 0)
        self.assertEqual(wide['extended_head'], 1)
        self.assertEqual(wide['extended_head_latest'], 1)
        confirmed = 524288 | 1024 | 1
        self.assertEqual(check(2, confirmed | 2, 99, 212, 97, 211)['timed_binding_confirmed'], 1)
        for bad in ((2, confirmed, 99, 213, 97, 211), (2, confirmed, 99, 212, 96, 211),
                    (2, confirmed | 16, 99, 212, 97, 211), (2, confirmed ^ 1024, 99, 212, 97, 211),
                    (3, confirmed, 99, 212, 97, 211), (2, confirmed | 1048576, 99, 212, 97, 211)):
            with self.assertRaises(ValueError):
                check(*bad)
        rebound = 262144 | 1 | 16 | 256 | 512
        self.assertEqual(check(2, rebound | 1024, 99, 212, 97, 211)['delayed_recovery_timed'], 1)
        self.assertEqual(check(3, rebound, 99, 212, 94, 208)['delayed_recovery_buffer'], 1)
        for invalid in (rebound ^ 512, rebound ^ 16, rebound ^ 256, rebound | 4, rebound | 32):
            with self.assertRaises(ValueError):
                check(3, invalid, 99, 212, 97, 211)
        for bad in ((3, rebound, 99, 212, 98, 211), (1, rebound, 99, 212, 97, 211),
                    (3, rebound, 100, 212, 92, 205), (3, rebound, 99, 212, 98, 212)):
            with self.assertRaises(ValueError):
                check(*bad)
        self.assertEqual(check(0, 196608, 99, 212, 0, 0)['extended_head_unmatched'], 1)
        for result, label in ((0, 'unmatched'), (1, 'latest'), (3, 'buffer'), (4, 'repeat')):
            probe = check(result, 49153, 99, 212, 98, 211)
            self.assertEqual(probe['private_draws'], 1)
            self.assertEqual(probe['marked_' + label], 1)
        self.assertEqual(check(0, 32768, 99, 212, 0, 0)['unmarked_unmatched'], 1)
        for bad in ((0, 8, 99, 212, 98, 0), (0, 1, 99, 212, 98, 0),
                    (0, 153, 99, 212, 97, 211), (9, 0, 0, 0, 0, 0),
                    (1, 64, 99, 212, 0, 0), (0, 256, 99, 212, 0, 0),
                    (0, 512, 99, 212, 0, 0), (1, 1025, 99, 212, 98, 211),
                    (0, 8193, 99, 212, 98, 211), (2, 2049, 99, 212, 98, 211),
                    (0, 16385, 99, 212, 98, 211), (1, 32768, 99, 212, 0, 0),
                    (3, 32769, 99, 212, 98, 211), (4, 32769, 99, 212, 98, 211),
                    (2, 49153, 99, 212, 98, 211), (0, 65536, 99, 212, 0, 0),
                    (5, 131072, 99, 212, 0, 0), (0, 262144, 99, 212, 0, 0)):
            with self.assertRaises(ValueError):
                check(*bad)

    def test_current_prefix_and_htp_timing(self):
        t = events(timings=True)
        result = readback.inspect(t, 45, 110)
        counts = result['counts']
        self.assertEqual(counts['current_fold'], 2)
        self.assertEqual(counts['current_async'], 2)
        self.assertEqual(counts['current_expired_before_wait'], 1)
        self.assertEqual(counts['current_fence_miss'], 1)
        self.assertEqual(counts['htp_completed'], 1)
        self.assertEqual(counts['current_wait_hit'], 1)
        self.assertEqual(result['ms']['htp_device']['p50'], 1.3)
        self.assertEqual(result['ms']['current_completion']['n'], 1)
        for key in ('neuron_admission', 'neuron_lease', 'neuron_generate'):
            self.assertEqual(result['ms'][key]['n'], 1)
        denied = readback.inspect(t.replace('59,1,25000000', '59,0,25000000'), 45, 110)
        self.assertEqual(denied['counts']['neuron_denied'], 1)
        self.assertNotIn('neuron_generate', denied['ms'])
        late = t.replace('51,51,52,52,1300', '51,51,52,57,1300').replace('49,50,53,1,1,1', '49,50,53,1,0,1')
        after = readback.inspect(late, 45, 110)['counts']
        self.assertEqual(after['current_response_miss'], 1)
        self.assertEqual(after['current_after_deadline'], 1)
        for bad in (t.replace('47,48,49,53', '46,48,49,53'), t.replace('51,51,52,52', '53,51,52,52'),
                    t.replace('49,50,53,1,1,1', '49,50,53,0,1,1'),
                    t.replace('49,50,53,1,1,1', '49,50,53,1,1,0'),
                    t.replace(',59,7,10,11,12', ',59,14,10,11,12'),
                    t.replace('57,58,58,59', '56,58,58,59'),
                    t.replace('57,58,58,59', '57,58,58,60'),
                    t.replace('57,58,58,59', '57,58,57,59')):
            with self.assertRaises(ValueError):
                readback.inspect(bad, 45, 110)

    def test_motion_detail_selection_is_separate_from_delivery(self):
        text = events().replace(',1,63,0\n', ',1,255,0\n').replace(',3,2,1280,720,', ',5,2,1280,720,')
        stats = readback.inspect(text, 45, 110)['counts']
        self.assertEqual(stats['post_motion_requested'], 2)
        self.assertEqual(stats['post_motion_recorded'], 2)
        self.assertEqual(stats['real_with_post_motion'], 1)
        self.assertNotIn('real_with_post_motion', readback.inspect(
            text.replace(',255,0\n', ',127,0\n'), 45, 110)['counts'])
        for bad in (text.replace(',255,0\n', ',191,0\n'), text.replace(',255,0\n', ',253,0\n'),
                    text.replace(',5,2,1280,720,', ',3,2,1280,720,')):
            with self.assertRaisesRegex(ValueError, 'invalid motion detail observation'):
                readback.inspect(bad, 45, 110)

    def test_reordered_callbacks_queue_cut_and_correction(self):
        r = readback.inspect(events(), 45, 110, [25, 72, 90, 120], 18)
        self.assertEqual(r['counts']['corrected'], 1)
        self.assertEqual(r['counts']['opportunities'], 2)
        self.assertEqual(r['counts']['layer_exact'], 2)
        self.assertEqual(r['counts']['group_cut'], 1)
        self.assertEqual(r['counts']['neuron_returned'], 2)
        self.assertEqual(r['counts']['real_with_correction'], 1)
        self.assertEqual(r['worst_draws_without_unique_endpoint'], 1)
        self.assertEqual(r['frames'][0]['slots'][1]['signal'], 90)
        self.assertFalse(r['frames'][1]['slots'])
        self.assertEqual(r['phases']['generated_1']['layer_exact'], 1)

    def test_generation_lease_preserves_display_period(self):
        trace = events(timings=True)
        # The two signals are 18 ns apart. The 25 ms source interval
        # in L must never become the display interval.
        for period, gaps in ((10, 1), (12, 0), (18, 0)):
            r = readback.inspect(trace, 45, 110, [25, 72, 90, 120], period)
            self.assertEqual(r['signal_gaps_over_1_5_period'], gaps)
        self.assertIsNone(readback.inspect(trace,45,110)['signal_gaps_over_1_5_period'])
        self.assertEqual(r['engines']['neuron']['placed'], 2)
        self.assertEqual(r['engines']['neuron']['group_extras'], 1)
        self.assertEqual(r['engines']['neuron']['trimmed'], 1)
        self.assertNotIn('neuron_copy_to_group', r['ms'])

    def test_route_is_observed_at_composition(self):
        for engine, name in ((2, 'gpu'), (0, 'unbound'), (None, 'missing')):
            r = readback.inspect(events(engine=engine), 45, 110, [25,72,90,120], 18)
            self.assertEqual(list(r['engines']), [name])
            m = r['engines'][name]
            self.assertEqual((m['real_exact'], m['generated_exact']), (1, 1))
            self.assertEqual(m['queued'], 0)
            self.assertEqual(m.get('compositions',0), int(engine is not None))
            self.assertEqual(name + '_copy_to_group' in r['ms'], engine is not None)
            self.assertNotIn('neuron_requested', r['counts'])
        with self.assertRaisesRegex(ValueError, 'output engine'):
            readback.inspect(events(engine=1), 45, 110)
        r = readback.inspect(events(shared=True, engine=2), 45, 110, [25,90,120], 18)
        self.assertNotIn('generated_exact', r['engines']['gpu'])

    def test_shared_or_missing_fence_never_inflates_display(self):
        r = readback.inspect(events(True), 45, 110)
        self.assertEqual(r['counts']['shared_signal'], 2)
        self.assertEqual(r['unique_per_second'], 0)
        for err in range(1, 6):
            r = readback.inspect(events(error=err), 45, 110)
            self.assertEqual(r['counts']['unique_signal'], 1)
            self.assertEqual(r['counts']['accepted'], 2)

    def test_reject_bad_evidence(self):
        for text in (events()[:-1], events().replace('T,13,64', 'T,91,64'),
                     events().replace(',14,1,0,0,0,0,0,0', ',14,1,0,0,0,0,0,7'),
                     events().replace('2,41,71,95,90', '2,40,71,95,90'),
                     events().replace('2,41,71,95,90', '2,41,71,95,102')):
            self.assertNotEqual(text, events())
            with self.assertRaises(ValueError):
                readback.inspect(text, 45, 110)
        with self.assertRaises(ValueError):
            readback.inspect(events(), 45, 110, [70, 90, 115], 18)
        with self.assertRaises(ValueError):
            readback.inspect(events(), 45, 135)

    def test_older_hash_and_multiple_anchor_refused(self):
        with self.assertRaises(ValueError):
            instrument.repatch(Path(__file__), b"")
        with self.assertRaises(ValueError):
            instrument.edit("test test", "test", "replacement")
        with self.assertRaises(ValueError):
            instrument.edit("test", "absent", "replacement")

    @unittest.skipUnless(sys.platform == "linux" and shutil.which("cc"), "Linux sync-file API")
    def test_mailbox_and_fd_ownership(self):
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            # The separately linked probe shares this hook. It must neither
            # require the app config nor open files in any Zero directory.
            (tmp / 'isolated.c').write_text(
                '#define ZPANEL_IMPLEMENTATION\n#include "zero_panel.h"\n'
                'int main(void) { return zp_begin() != 0 || zp_fd != -1; }\n')
            subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', '-std=gnu11',
                            '-I', HERE, tmp / 'isolated.c', '-o', tmp / 'isolated'], check=True)
            subprocess.run([tmp / 'isolated'], cwd=tmp, check=True)
            self.assertEqual(list(tmp.glob("panel-*.csv")), [])
            (tmp / 'zero_app_config.h').write_text('#define ZERO_ROOT "./"\n')
            subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', '-std=gnu11', '-pthread',
                            '-DDD_ZERO_PRIVATE=1', '-I', tmp, HERE / 'test_panel.c', '-o', tmp / 'probe'], check=True)
            subprocess.run([tmp / 'probe'], cwd=tmp, check=True)
            trace, = tmp.glob("panel-*.csv")
            self.assertEqual(trace.stat().st_mode & 0o777, 0o600)
            self.assertIn(',2,0,', trace.read_text())


if __name__ == '__main__':
    unittest.main()
