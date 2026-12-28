"""Replay the recorded schedule after excluding holds for unavailable inserts."""
import argparse
from collections import Counter
import json
from pathlib import Path
import statistics
import subprocess
import tempfile

from margins import HERE, observe, runs, plan
from alignment import variant
from planner import checked, PACER, change

NS = 10**6
STEP = 10**9 // 120
LIMIT = STEP + 2000000


def shorten(prior):
    # Keep the originally budgeted B timestamp as the input to future
    # scheduling. Track the displayed timestamp separately so an earlier
    # target cannot create a new insertion at the next unrelated group.
    prior = change(prior, '  bool previous_late_ = false;', '''  uint64_t advance_ns_ = 0;
  bool previous_late_ = false;''')
    prior = change(prior, '    have_previous_ = false;', '''    have_previous_ = false;
    advance_ns_ = 0;''')
    prior = change(prior, '    previous_issue_ns_ = issue_ns;', '''    advance_ns_ = 0;
    previous_issue_ns_ = issue_ns;''')
    prior = change(prior, 'planned_ns == previous_display_ns_ && actual_ns > previous_display_ns_',
                   'planned_ns == previous_display_ns_ - advance_ns_ && actual_ns > planned_ns')
    prior = change(prior, '      previous_display_ns_ = actual_ns;', '''      previous_display_ns_ = actual_ns + advance_ns_;''')
    return change(prior, '    Remember(issue_ns, b_vsync);', '''    // The normal clock can reserve a refresh for an image the adapter
    // cannot provide. Return exactly that refresh on an aligned 2-tick
    // pair with a spare lead over the estimated completion and latch.
    const auto last_target = previous_display_ns_ - advance_ns_;
    auto& insert = plan.outputs[0];
    const bool early = !previous_late_ && plan.held && plan.count == 2 && free_images == 2 &&
                       wanted > 1 && interval + period_ns_ / 4 >= 2 * period_ns_ &&
                       interval <= 2 * period_ns_ + period_ns_ / 4 &&
                       insert.present_ns == last_target + 2 * period_ns_ &&
                       b_vsync == last_target + 3 * period_ns_ &&
                       insert.present_ns >= ready_ns + 2 * period_ns_ + period_ns_ / 2;
    if (early) {
      insert.present_ns -= period_ns_;
      plan.outputs[1].present_ns -= period_ns_;
      plan.held = false;
    }
    // Actual interpolation times use actual (possibly advanced) targets.
    if (advance_ns_ || early) {
      const auto ticks = plan.outputs[plan.count - 1].present_ns - last_target;
      for (unsigned i = 0; i + 1 < plan.count; ++i)
        plan.outputs[i].phase = float(double(plan.outputs[i].present_ns - last_target) / double(ticks));
    }
    // Do not reinterpret a saved tick as free capacity in a later pair.
    Remember(issue_ns, b_vsync);
    if (early) advance_ns_ = period_ns_;''')


def protect(prior):
    # Guard for two additional missed producer ticks. At 120 Hz, budget
    # 1.25 periods for the single insert group and 1.25 periods for the
    # compositor after completion. Retain the existing readiness guard.
    return change(shorten(prior),
                  '                       insert.present_ns >= ready_ns',
                  '                       insert.present_ns >= issue_ns + 5 * period_ns_ + period_ns_ / 2 &&\n'
                  '                       insert.present_ns >= ready_ns')


def sequences(folder, mode):
    for audit, backend, arm, index, records in runs(folder, mode):
        for p in range(4, 8):
            rows = []
            for n in range(24):
                entry = records[p, n]
                clock = observe(entry, records.get((p, n - 1)))
                rows.append(dict(driver=backend, arm=arm, run=index, p=p, n=n, span=clock['span'], **entry))
            yield rows


def input_text(groups):
    lines = []
    for rows in groups:
        # Absolute grid origin is arbitrary. Successive B targets are separated
        # by the measured tick counts. The seed is the nearest compatible
        # priming call to the nominal start of the source train.
        prior = 1200 * STEP
        for r in rows:
            last = prior + r['span'] * STEP
            issue = last - round(r['last_ms'] * NS)
            mult = 3 if r['p'] == 7 else 4
            if not r['n']:
                origin = issue - round((r['interval'] + r['start_ms']) * NS)
                ceiling = prior - 6000000 - LIMIT
                seed = min(ceiling, max(origin, ceiling - STEP + 1))
                plan.require(abs(seed - origin) < 500000, 'different priming time')
                lines.append(f'{mult} {seed} 0 0')
            delay = round((r['ready_ms'] - r['start_ms']) * NS)
            plan.require(r['plan'] > 0, 'need nonempty groups')
            lines.append(f"{mult} {issue} {delay} {r['plan']}")
            prior = last
    return '\n'.join(lines) + '\n'


def replay(folder, include, scratch, mode='continued', guard=False):
    guard = guard or mode in ('guarded', 'aligned')
    original = replay(folder, include, scratch, mode) if guard and mode == 'shorter' else None
    prior = variant(checked(include / 'zerofg/inline_pacer.h', PACER))
    (scratch / 'prior.h').write_text(prior)
    candidate = protect if guard else shorten
    (scratch / 'shorter.h').write_text(change(candidate(prior), 'class TrialPacer {', 'class ShorterPacer {'))
    binary = scratch / 'replay'
    subprocess.run(['c++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror', '-I', include,
                    '-I', scratch, HERE / 'available.cpp', '-o', binary], check=True)
    groups = list(sequences(folder, mode))
    output = subprocess.check_output([binary], input=input_text(groups), text=True)
    samples = [r for rows in groups for r in rows]
    result = []
    for row, old, new in zip(samples, output.splitlines()[::2], output.splitlines()[1::2], strict=True):
        def parse(data, version):
            words = data.split()
            v, slots, held, first, last, span = map(int, words[:6])
            phases = list(map(float, words[6:]))
            plan.require(v == version and len(phases) == slots + 1 and phases[-1] == 1., 'reordered plan')
            return dict(slots=slots, held=held, first=first, last=last, span=span, phases=phases[:-1])
        base = parse(old, 0)
        trial = parse(new, 1)
        expected = dict(slots=row['slots'], held=row['held'], first=round(row['first_ms'] * NS),
                        last=round(row['last_ms'] * NS), span=row['span'], phases=list(row['phases'][:row['slots']]))
        matched = trial if mode != 'continued' and row['arm'] == 'arc' else base
        if original is not None:
            recorded, control, measured = original[len(result)]
            plan.require(row == recorded and base == control, 'replay history changed')
            if row['arm'] == 'arc':
                matched = measured
        plan.require(matched == expected, f"clock drift {row['driver']} {row['run']} {row['p']} {row['n']} {matched} {expected}")
        result.append((row, base, trial))
    return result


def report(data):
    fields = {}
    for driver in ('system', 'turnip'):
        fields[driver] = {}
        for arm in ('current', 'arc'):
            rows = [(r, a, b) for r, a, b in data if r['driver'] == driver and r['arm'] == arm]
            plan.require(len(rows) == 192, 'incomplete train')
            def summary(k):
                train = [item[k] for item in rows]
                fast = [item[k] for item in rows if item[0]['p'] == 4 and 6 <= item[0]['n'] < 14]
                margins = [item[k]['first']-round((item[0]['ready_ms']-item[0]['start_ms'])*NS) for item in rows]
                return dict(inserts=sum(t['slots'] for t in train), held=sum(t['held'] for t in train),
                            gaps=sum(t['span'] - t['slots'] - 1 for t in train),
                            late=sum(t < 0 for t in margins), below_lead=sum(t < LIMIT for t in margins),
                            fast_first_ms=round(statistics.median(t['first'] for t in fast)/NS, 4),
                            fast_last_ms=round(statistics.median(t['last'] for t in fast)/NS, 4))
            changes = Counter()
            for row, base, trial in rows:
                if base == trial:
                    continue
                changes['groups'] += 1
                for k in ('first', 'last', 'slots', 'span'):
                    if base[k] != trial[k]:
                        changes[k + ('_lower' if base[k] > trial[k] else '_higher')] += 1
                if base['phases'] != trial['phases']:
                    changes['phases'] += 1
            earlier = [(r, a, b) for r, a, b in rows if b['first'] < a['first']]
            windows = {}
            for r, a, b in earlier:
                plan.require(r['p'] == 4 and 6 <= r['n'] < 14 and a['first']-b['first'] == STEP
                             and a['last']-b['last'] == STEP and b['slots'] == a['slots'] == 1,
                             'unexpected advance')
                windows.setdefault(str(r['run']), []).append(r['n'])
            detail = {}
            if earlier:
                def low(values):
                    return round(min(values) / NS, 4)
                detail = dict(positions=windows, min_first_ms=low(b['first'] for _, _, b in earlier),
                              min_slack_ms=low(b['first']-round((r['ready_ms']-r['start_ms'])*NS)
                                               for r, _, b in earlier))
            fields[driver][arm] = dict(current=summary(1), trial=summary(2), changes=changes, advanced=detail)
    return fields


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    parser.add_argument('include', type=Path)
    parser.add_argument('--trial', choices=['continued', 'shorter', 'guarded', 'aligned'], default='continued')
    parser.add_argument('--guard', action='store_true')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        print(json.dumps(report(replay(args.folder, args.include, Path(tmp), args.trial, args.guard)), indent=2))
