"""Offline direct ZeroFG observations. No compositor, GPU or device needed."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

import instrument

HERE = Path(__file__).resolve().parent


class DirectGroup(unittest.TestCase):
    @unittest.skipUnless(sys.platform == 'linux' and shutil.which('cc') and shutil.which('nm'),
                         'Linux sync-file API and nm')
    def test_standalone_has_no_gpu_trace_state(self):
        with tempfile.TemporaryDirectory() as folder:
            obj = Path(folder) / 'standalone.o'
            subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-I', HERE,
                            '-x', 'c', '-c', '-', '-o', obj], check=True, text=True, input=r'''
#define ZPANEL_IMPLEMENTATION
#include "zero_panel.h"
uint64_t draw(void) { zpanel_select(0); return zp_begin(); }
''')
            symbols = subprocess.check_output(['nm', '-a', obj], text=True)
        self.assertIn('zpanel_select', symbols)
        for name in ('zp_batch', 'zpanel_gpu', 'zpanel_record'):
            self.assertNotIn(name, symbols)

    @unittest.skipUnless(sys.platform == 'linux' and shutil.which('cc'), 'Linux sync-file API')
    def test_trimmed_phases_and_source_changes(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'probe'
            (exe.parent / 'zero_app_config.h').write_text('#define ZERO_ROOT "./"\n')
            subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                            '-DDD_ZERO_PRIVATE=1', '-I', exe.parent, '-I', HERE,
                            '-x', 'c', '-', '-o', exe], check=True, text=True, input=r'''
#include <assert.h>
#define ZPANEL_IMPLEMENTATION
#include "zero_panel.h"
int main(void) {
    zp_fd = STDOUT_FILENO;
    assert(zp_begin() == 1);
    struct zp_gpu *p = zpanel_gpu();
    p->active = 1;
    zpanel_record(11, 14, 0, 0.25f);
    zpanel_record(11, 14, 1, 0x1.000002p-1f);
    zpanel_record(11, 14, 2, 0.9f);
    zpanel_record(12, 15, 3, 0.9f);
    zpanel_record(12, 15, 0, 1.0f);
    assert(p->a == 11 && p->b == 14 && !p->requested);
    p->planned = 101;
    zpanel_prepare(1, 0, 2);
    p->planned = 102;
    zpanel_prepare(1, 1, 2);
    p->planned = 105;
    zpanel_prepare(1, 2, 2);  /* Real B replaces extra 3. */
    zpanel_prepare(3, 0, 1);  /* Older queued group, different ID. */
    zpanel_select(1);         /* Delayed Neuron return, even with same ID. */
    assert(!p->active && !p->id && !p->a && !p->b && !p->planned);
    zpanel_record(15, 16, 0, 0.5f);
    zpanel_prepare(1, 0, 1);
    assert(zp_begin() == 2);
    p->active = 1;
    zpanel_prepare(2, 0, 1);
    assert(!zpanel_prepare(0, 0, 1).tx);
    assert(zp_lines == 6 && ZPANEL_MAX_EVENTS == 2800000);
}
''')
            rows = subprocess.check_output([exe], text=True).splitlines()
        self.assertEqual(len(rows), 6)
        for row in rows:
            self.assertEqual(row.split(',')[0], 'T')
            self.assertEqual(len(row.split(',')), 11)
        self.assertEqual([list(map(int, row.split(',')[6:])) for row in rows],
                         [[0, 2, 0x3e800000, 101, 0], [1, 2, 0x3f000001, 102, 0],
                          [2, 2, 0, 105, 0], [0, 1, 0, 0, 0], [0, 1, 0, 0, 0], [0, 1, 0, 0, 0]])

    def test_ambiguous_or_missing_anchors_rejected(self):
        for transform in (instrument.gpu_plan, instrument.gpu_record, instrument.gpu_submit):
            for copies in (0, 2):
                with self.assertRaises(ValueError):
                    transform('#include "framegen_zerofg.h"\n' * copies)

    @unittest.skipUnless(os.environ.get('ZERO_PANEL_ARCHIVE'), 'set ZERO_PANEL_ARCHIVE to the pinned tar')
    def test_pinned_patch(self):
        patch = HERE.parents[1] / 'compositor/droiddeck-5e3228a-jitter-sr.patch'
        result = instrument.repatch(Path(os.environ['ZERO_PANEL_ARCHIVE']), patch.read_bytes())
        for marker in (b'zpanel_record(previous.sequence', b'zp->reason = ZP_PACED',
                       b"zpanel_event('V'", b"zpanel_event('Q'", b"zpanel_event('G'",
                       b"zpanel_event('D'", b'zpanel_complete('):
            self.assertEqual(result.count(marker), 1, marker)


if __name__ == '__main__':
    unittest.main()
