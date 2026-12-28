"""Use the released clock challenge with both arms on fast-drop and the paired clock."""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import subprocess

from available import HERE, PACER, change, checked, protect, shorten, variant
from planner import matrix_source
from device_score import require


def exercise(dd, host, output, guard=False):
    matrix_source(dd, host, output)
    include = host / 'trial/include'
    prior = variant(checked(include / 'zerofg/inline_pacer.h', PACER))
    (output / 'prior.h').write_text(prior)
    candidate = protect if guard else shorten
    (output / 'trial.h').write_text(change(candidate(prior), 'class TrialPacer {', 'class ShorterPacer {'))
    source = (HERE.parent / 'align_matrix.cpp').read_text()
    source = change(source, '#include "trial.h"', '#include "prior.h"\n#include "trial.h"')
    source = change(source, '#include "current.inc"', '#include "drop.inc"')
    source = change(source, 'zerofg::InlinePacer base;', 'zerofg::TrialPacer base;')
    source = change(source, 'zerofg::TrialPacer trial;', 'zerofg::ShorterPacer trial;')
    source = change(source, '            auto grade =', '''            uint64_t old_first=0, old_last=0;
            unsigned old_count=0;
            auto grade =''')
    source = change(source, '              uint64_t shown =', '''              if(!k) {
                old_first=p.outputs[0].present_ns;
                old_last=actual;
                old_count=p.count;
              } else if(n) {
                auto earlier=p.outputs[0].present_ns;
                auto needed=issued+duration+period+2000000;
                if(earlier!=old_first || actual!=old_last || old_count!=p.count)
                  std::fprintf(stderr,"%u,%u,%u,%s,%u,%u,%u,%lld,%lld,%d,%d\\n",
                               offset,mult,hz,pat[pattern],n,old_count,p.count,
                               static_cast<long long>(earlier)-static_cast<long long>(old_first),
                               static_cast<long long>(actual)-static_cast<long long>(old_last),
                               old_first<needed,earlier<needed);
              }
              uint64_t shown =''')
    (output / 'matrix.cpp').write_text(source)
    binary = output / 'matrix'
    subprocess.run(['c++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror', '-I', output, '-I', include,
                    output / 'matrix.cpp', '-o', binary], check=True)
    result = subprocess.run([binary], capture_output=True, text=True, check=True)
    rows = list(csv.DictReader(result.stdout.splitlines()))
    require(len(rows) == 2 * 3696, 'incomplete clock challenge')
    records = list(csv.reader(result.stderr.splitlines()))
    summary = dict(rows=3696, periods=192, changed=len(records),
                   plans=hashlib.sha256(result.stdout.encode()).hexdigest(),
                   events=hashlib.sha256(result.stderr.encode()).hexdigest())
    for name in ['all', *sorted({r[3] for r in records})]:
        sample = [tuple(map(int, r[5:])) for r in records if name == 'all' or r[3] == name]
        summary[name] = dict(groups=len(sample),
                             fewer=sum(v < u for u, v, *_ in sample),
                             extra=sum(v > u for u, v, *_ in sample),
                             early_first=sum(f < 0 for _, _, f, *_ in sample),
                             later_first=sum(f > 0 for _, _, f, *_ in sample),
                             early_real=sum(b < 0 for _, _, _, b, *_ in sample),
                             later_real=sum(b > 0 for _, _, _, b, *_ in sample),
                             loses_lead=sum(b and not a for *_, a, b in sample),
                             gains_lead=sum(a and not b for *_, a, b in sample))
    (output / 'changes.csv').write_text(result.stderr)
    (output / 'plans.csv').write_text(result.stdout)
    return summary


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('dd', 'host', 'output'):
        parser.add_argument(key, type=lambda x: Path(x).resolve())
    parser.add_argument('--guard', action='store_true')
    print(json.dumps(exercise(**vars(parser.parse_args())), indent=2))
