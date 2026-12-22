"""slip.py ROOT CHAIN... [-- STREAM...] : does the accumulator notice when the label slips?

A game that hitches changes by how many frames a picture lags its label. Each stream runs
once as it is and three times with the labels 1, 2 and 3 frames too new from frame 18 on.
Prints how many frames each ROOT/bin/CHAIN then showed under a wrong phase (jsr_acc_phase.frag).
Without STREAMs, all of them. The scores of score.py do not show this: their labels never slip.
The first column matters as much: motion taken for a slip costs the whole picture its history."""
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

AT = 18


def run(chain, stream, slip):
    with tempfile.TemporaryDirectory() as d:
        r = subprocess.run([str(chain.resolve()), str(stream / 'in.rgba'), str(stream / 'labels.txt'), 'o.rgba', 'grid=off'] +
                           ([f'slip={AT}:{slip}'] if slip else []), cwd=d, capture_output=True, text=True,
                           env=dict({'VK_ICD_FILENAMES': '/usr/share/vulkan/icd.d/nvidia_icd.json'}, **os.environ))
    if r.returncode:
        raise SystemExit(f'{chain.name} on {stream.name}: {r.stderr[-400:]}')
    lines = [l.split() for l in r.stdout.splitlines()]
    frames = [l for l in lines if l and l[0].isdigit()]
    phase = [int(l[6]) for l in frames if len(l) >= 8]      # the frames before the lock have no vote
    return phase, AT - (len(frames) - len(phase))


def main():
    k = sys.argv.index('--') if '--' in sys.argv else len(sys.argv)
    root, chains = Path(sys.argv[1]).resolve(), sys.argv[2:k]
    streams = sorted(p.parent for d in ('seq', 'live', 'real/seq') for p in (root / d).glob('*/labels.txt')
                     if p.parent.name != 'forest_cut' and not p.parent.name.endswith('_off'))      # nothing to find without jitter
    streams = [root / s for s in sys.argv[k + 1:]] or streams
    jobs = [(c, s, k) for c in chains for s in streams for k in range(4)]
    with ThreadPoolExecutor(8) as pool:
        done = dict(zip(jobs, pool.map(lambda j: run(root / 'bin' / j[0], j[1], j[2]), jobs)))
    total = {}
    print('wrong frames: label right, 1, 2, 3 too new')
    for s in streams:
        for c in chains:
            row = []
            for k in range(4):
                phase, start = done[c, s, k]
                row.append(sum(p != (4 - k) % 4 for p in (phase[max(start, 0):] if k else phase)))
                total[c, k] = total.get((c, k), 0) + row[-1]
            print(f'{s.name:14s} {c:14s}', *(f'{n:4d}' for n in row))
    for c in chains:
        print(f'{"TOTAL":14s} {c:14s}', *(f'{total[c, k]:4d}' for k in range(4)))


if __name__ == '__main__':
    main()
