import unittest

from order_integrated import score
from test_order_linear import group


def trace(receipt='0 1 25200', change=None):
    lines = ['MEASURED']
    for i in range(40):
        row = group(i, 0)
        if change:
            change(row)
        lines.append('O78 ' + ' '.join(map(str, row)))
    lines += [f'V82 {i} {receipt}' for i in reversed(range(40))]
    return '\n'.join(lines + ['FINISHED'])


class IntegratedTest(unittest.TestCase):
    def test_modes(self):
        for mode, receipt in [('off', '0 0 0'), ('fixed', '0 0 16667'), ('adaptive', '0 1 25000')]:
            r = score(trace(receipt), mode, duration=1)
            self.assertEqual(r['receipts'], 0 if mode == 'off' else 40)
            self.assertEqual(r['extended'], 0)
            for other in {'off', 'fixed', 'adaptive'} - {mode}:
                with self.assertRaises(ValueError):
                    score(trace(receipt), other, duration=1)

    def test_matching_and_gaps(self):
        def shift(row):
            if row[0] == 8:
                for index in (1, 2, 3, 4, 5, 19, 20, 21, 22):
                    row[index] += 10000
        r = score(trace('7 1 25200', shift), 'adaptive', 7, 1)
        self.assertEqual(r['extended'], 40)
        self.assertEqual(r['avg_extra'], 200)
        self.assertEqual(r['entry_to_submit'], [31]*3)
        self.assertEqual(r['over60'], 0)
        self.assertEqual((r['ingress_gaps'], r['submit_gaps'], r['both_gaps']), (1, 1, 1))

    def test_invalid(self):
        line = 'V82 9 0 1 25200'
        for replacement in ('', line+'\n'+line, 'V82 9 0 1 26251', 'V82 9 0 0 25200',
                            'V82 9 0 -1 16667', 'V82 9 1 1 25200', 'V82 9 0 1'):
            with self.subTest(replacement=replacement), self.assertRaises(ValueError):
                score(trace().replace(line, replacement), 'adaptive', duration=1)
        for text in (trace() + '\nAUTO-SKIP', trace() + '\nFAILED', trace() + '\n' + trace(),
                     trace().replace('FINISHED', ''), trace().replace('MEASURED', ''),
                     trace(change=lambda row: row.__setitem__(17, int(row[0] > 0)))):
            with self.assertRaises(ValueError):
                score(text, 'adaptive', duration=1)


if __name__ == '__main__':
    unittest.main()
