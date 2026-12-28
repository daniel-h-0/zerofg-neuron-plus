"""Tabulate one signed game build. Use a receipt with source and display evidence."""

import argparse
import json
from pathlib import Path


def row(window):
    r = window['requested']
    j = window['joint']
    rate = window['unique_per_second']
    n = j['opportunities']
    source = n / window['seconds']
    mult = r['mult']
    refresh = window.get('refresh', {})
    runs = refresh.get('runs_100us', {}).get(str(mult), {})
    # GPU grids do not go through the NPU sample hook. Use a separate
    # column heading so a missing origin never silently changes the clock.
    ages = (j.get('first_label_to_signal_ms') if r.get('grid') == 'any'
            else window['ms'].get('sample_to_signal_real'))
    groups = f"{runs.get('consecutive', 0):,}" if 'runs_100us' in refresh else '—'
    key = 'corrected_post' if r['post'] else 'corrected'
    useful = f"{runs.get(key, 0):,}" if 'runs_100us' in refresh else '—'
    request = f"{r['source']} ×{mult}"
    stages = [r['schedule']]
    if r['pattern'] == 'off':
        stages.append('center')
    if r['continuous'] and r.get('grid') == 'npu':
        stages.append('knots')
    if r['post']:
        stages.append('motion')
    if r['tagged']:
        stages.append('tags')
    if 'native_blit' in r:
        if r.get('generation') != 'neuron' or r['native_blit'] not in (0, 1):
            raise ValueError('invalid Neuron+ blit request')
        stages.append('linear' if r['native_blit'] else 'ring')
    if 'native_exchange' in r:
        if r.get('generation') != 'neuron' or r['native_exchange'] not in ('ready', '1'):
            raise ValueError('invalid Neuron+ exchange request')
        stages.append('exchange' if r['native_exchange'] == '1' else 'ready')
    if not r['queue_us']:
        stages.append('free')
    # The game limiter and the layer's receipt wait can be changed
    # independently. A missing game setting predates limiter readback.
    cap = r.get('runtime_limit')
    if cap is not None and cap != r['source']:
        stages.append(f"game cap {cap or 'off'}")
    fields = [window['name'], request, ' + '.join(stages), f'{source:.2f}',
              f"{j['corrected']:,}/{n:,}", groups, useful, f'{rate:.2f}',
              f"{ages['p50']:.1f}" if ages else '—']
    return '| ' + ' | '.join(fields) + ' |'


def table(windows, names):
    by_name = {w['name']: w for w in windows}
    if len(by_name) != len(windows) or len(names) != len(set(names)):
        raise ValueError('duplicate label')
    gpu = {w['requested'].get('grid') == 'any' for w in windows}
    if len(gpu) != 1:
        raise ValueError('table needs one clock origin')
    age = 'Label ms' if gpu.pop() else 'Real ms'
    yield f'| Window | Request | Options | New/s | Corrected real | Runs | Useful | Signals/s | {age} |'
    yield '| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |'
    for name in names or by_name:
        yield row(by_name[name])


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('receipt', type=Path)
    p.add_argument('windows', nargs='*')
    args = p.parse_args()
    print('\n'.join(table(json.loads(args.receipt.read_bytes())['windows'], args.windows)))
