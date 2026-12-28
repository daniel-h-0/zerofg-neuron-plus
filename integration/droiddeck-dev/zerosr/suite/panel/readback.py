"""Join drawn source IDs, actual phase requests and Android present fences."""
import argparse
from bisect import bisect_right
from collections import Counter, defaultdict
import json
import math
from pathlib import Path
import struct
import sys

UT = 1_000_000_000


def require(ok, why):
    if not ok:
        raise ValueError(why)


def millis(durations):
    items = sorted(durations)
    if not items:
        return None
    def p(f):
        return round(items[max(0, math.ceil(f * len(items)) - 1)] / 1e6, 4)
    return dict(n=len(items), p50=p(.5), p95=p(.95), p99=p(.99), worst=p(1))


def longest(bits):
    value = run = 0
    for flag in bits:
        run = run + 1 if flag else 0
        value = max(value, run)
    return value


def check_clock(op, fields, time):
    a, b, c, d, e, f = fields
    if op == 'H':
        require(0 < a <= b <= c <= d <= e <= time, 'invalid HTP times')
    elif op == 'F':
        require(0 < a <= b <= c <= time and d > a and e <= 1 and f <= 1, 'invalid fold times')
    else:
        require(0 < a <= b <= c <= time and e <= d <= 1 and f <= 1, 'invalid wait times')


def measure_clocks(s, stats, durations):
    """Count each ticket once. A successful wait can still miss an upload or a draw."""
    if 'F' in s:
        begin, submit, submitted, deadline, ready, async_wait = s['F']
        require(begin == s['S'][3], 'wrong fold source')
        stats['current_fold'] += 1
        stats['current_fold_failed'] += not ready
        stats['current_async'] += async_wait
        durations['fold_record'].append(submit - begin)
        durations['fold_submit'].append(submitted - submit)
        durations['fold_budget'].append(deadline - begin)
        if 'U' not in s:
            stats['current_wait_missing'] += 1
        else:
            start, fence, stop, prefix, hit, worker = s['U']
            require(start >= submitted and worker == async_wait and ready, 'wrong wait source')
            durations['fold_start_delay'].append(start - submitted)
            durations['fold_wait'].append(fence - start)
            durations['fold_decision'].append(stop - begin)
            if prefix:
                durations['fold_to_ready'].append(fence - begin)
                durations['current_response'].append(stop - fence)
                stats['current_response_miss'] += not hit
                stats['current_wait_hit'] += hit
            else:
                stats['current_fence_miss'] += 1
                stats['current_expired_before_wait'] += start >= deadline
    if 'H' in s:
        start, request, claim, reply, copied, us = s['H']
        stats['htp_completed'] += 1
        durations['htp_prepare'].append(request - start)
        durations['htp_lease'].append(claim - request)
        durations['htp_call'].append(reply - claim)
        durations['htp_copy'].append(copied - reply)
        durations['htp_device'].append(us * 1000)
        if 'F' in s:
            require('U' in s and s['U'][3] and start >= s['U'][1], 'unmatched HTP response')
            durations['current_dispatch'].append(start - s['U'][1])
            durations['current_completion'].append(copied - s['F'][0])
            stats['current_after_deadline'] += copied > s['F'][3]


GPU_PLAN = ('legacy', 'kept', 'unobserved', 'empty', 'refill', 'no_view',
            'paced', 'incomplete', 'unmapped')


def check_gpu(s):
    """Decode optional direct GPU rows without inferring phases from the group size."""
    requested, placed, _, engine, cap, why = s.get('Q', (0,) * 6)
    m, _, queued, _, a, b = s.get('G', (0,) * 6)
    direct = engine == 2 and why != 0
    require(direct or not (cap or why or a or b or 'V' in s), 'unbound GPU observation')
    if direct:
        require(why < len(GPU_PLAN) and cap <= 3 and not queued, 'invalid direct GPU plan')
        if why == 1:
            require(0 < requested == cap, 'invalid kept plan')
        elif why == 6:
            require(requested < cap, 'invalid reduced plan')
        elif why != 2:
            require(not requested, 'unexpected generated request')
        require(requested or not (a or b), 'pair without an interpolation')
        if 'V' in s:
            submit, sent, wait, done, x, y = s['V']
            require(s['Q_ns'] <= submit <= sent <= wait <= done <= s['V_ns'] and
                    not (x or y) and ('G' not in s or s['V_ns'] <= s['G_ns']), 'invalid GPU times')
    previous = 0
    for entry in s['transactions']:
        bits, planned = entry['timing']
        _, _, target, desired, x, y = entry.get('D', (0,) * 6)
        require(not (x or y) and (0 < desired < target or not (target or desired)), 'invalid display target')
        require(direct or not (bits or planned or target), 'unbound GPU timing')
        if not direct:
            continue
        if entry['real']:
            require(not bits, 'real endpoint has interpolation')
        else:
            # Positive finite float32 patterns preserve numeric order.
            require(previous < bits < 0x3f800000, 'invalid GPU interpolation order')
            previous = bits


def parse(text):
    """Keys are observation IDs, transaction IDs, or asynchronous correction IDs."""
    require(text.endswith("\n"), "partial panel record")
    source, txs, corrections = {}, {}, {}
    clocks = defaultdict(dict)
    previous = 0
    for line_no, row in enumerate(text.splitlines(), 1):
        cols = row.split(',')
        require(len(cols) == 11 and cols[0] in set("SRAWLNQGTDPFUHIVBE"), "unknown event")
        require(all(s.isascii() and s.isdecimal() and len(s) <= 20 for s in cols[1:]), "non-numeric field")
        op = cols[0]
        seq, t, key, *fields, dropped = map(int, cols[1:])
        require(seq == line_no and t >= previous and t and key and not dropped, "clock, sequence or delivery gap")
        previous = t
        if op in 'FUH':
            check_clock(op, fields, t)
            require(op not in clocks[key], 'duplicate timing event')
            clocks[key][op] = fields
            continue
        if op == 'A':
            require(key not in corrections and fields[0] in (0, 1), "ambiguous asynchronous result")
            corrections[key] = fields[0]
            continue
        if op == 'S':
            require(key not in source and fields[2] <= t and fields[3] <= t,
                    "ambiguous or future source")
            source[key] = {'time': t, 'transactions': []}
        require(key in source, "missing source")
        src = source[key]
        if op == 'I':
            result, mask, head, serial, prev, anchor = fields
            require(src['S'][5] & 8 and result <= 8 and mask <= 1048575,
                    'invalid identity observation')
            if mask & 524288:
                require(result == 2 and mask & 1 and mask & 1024 and
                        not mask & (16 | 32 | 128 | 32768 | 262144) and
                        serial - anchor == 1 and head - prev == 2,
                        'inconsistent timed confirmation')
            if mask & 262144:
                required = 1 | 16 | 256 | 512
                require(result in (2, 3) and mask & required == required and
                        not mask & (2 | 4 | 32 | 128 | 32768) and
                        0 < serial - anchor == head - prev - 1 < 7,
                        'inconsistent delayed recovery')
            require((not mask & 65536 or mask & 131072) and
                    (not mask & 131072 or result != 5), 'inconsistent extended image tag')
            private, marked = mask & 32768, mask & 16384
            require((not marked or private) and
                    (not private or (result != 2 and (marked or result not in (1, 3, 4)))),
                    'inconsistent private attachment')
            require((not mask & 8192 or (anchor and head >= prev and serial - anchor > head - prev))
                    and not (mask & 15360 and result in (5, 6))
                    and not (mask & 1024 and result == 1)
                    and not (mask & 6144 and 1 <= result <= 4),
                    'inconsistent publication timing')
            require(bool(mask & 1) == bool(anchor) and (anchor or not (prev or mask & (178 | 256 | 512)))
                    and (not mask & 64 or result == 5)
                    and (not mask & 128 or (head > prev and head - prev == serial - anchor)),
                    'inconsistent identity anchor')
        if op == 'E':
            mode, capable, used, slot, w, h = fields
            require('W' in src and 'N' in src and 'Q' not in src and 'G' not in src,
                    'unbound real exchange')
            require(mode <= 2 and capable <= 1 and used <= 1 and slot < 2 and w and h and
                    (not capable or (w, h) in ((1280, 720), (1920, 1080))) and
                    (not used or (mode == capable == 1 and 'R' in src and src['R'][4:] == [w, h])),
                    'invalid real exchange')
        if op not in 'TDP':
            require(op not in src, "duplicate source event")
            src[op] = fields
            if op in 'QGVB':
                src[op + '_ns'] = t
            continue
        tx = fields[0]
        if op == 'T':
            _, start, k, m, bits, planned = fields
            require('G' in src and m == src['G'][0] and 0 <= k <= m <= 3
                    and src['time'] <= start <= t and tx and tx not in txs, "invalid output phase")
            require(k == len(src['transactions']), "missing or duplicated phase")
            txs[tx] = {'id': key, 'tx': tx, 'start': start, 'phase': k, 'real': k == m,
                       'timing': (bits, planned)}
            src['transactions'].append(txs[tx])
            continue
        require(tx in txs and key == txs[tx]['id'] and op not in txs[tx], "wrong or duplicated response")
        entry = txs[tx]
        if op == 'D':
            require(fields[1] in (0, 1), "unknown submit result")
        else:
            _, latch, callback, signal, err, _ = fields
            require(err <= 5 and bool(signal) == (err == 0) and callback >= entry['start']
                    and callback <= t and signal <= t and latch <= t, "malformed fence response")
        entry[op] = fields
    require(source and all('R' in s for s in source.values()), "incomplete observation")
    # A buffered answer can precede its draw. The first or last
    # pending jobs can have no observation in the recording.
    for s in source.values():
        check_gpu(s)
        if 'E' in s and 'Q' in s:
            require(s['Q'][3] == 3, 'real exchange on wrong route')
        if 'B' in s:
            offered, linear, total, ok, begin, end = s['B']
            require('Q' in s and 'N' in s and s['Q'][3] == 3, 'unbound queued blit')
            req, placed, real, *_ = s['Q']
            require(req == s['N'][4] <= 3 and placed <= req and real == 1 and
                    total == placed + real and ok <= 1 and offered in (0, req) and
                    linear == (placed if offered else 0), 'invalid queued blit')
            require(s['Q_ns'] <= begin <= end <= s['B_ns'] and
                    ('G' not in s or (ok and s['B_ns'] <= s['G_ns'])), 'invalid queued blit timing')
        sid = s['S'][0]
        if sid and s['S'][5] & 1 and sid in clocks:
            timed = clocks.pop(sid)
            require('U' not in timed or 'F' in timed, 'missing fold')
            s.update(timed)
    return source, txs, corrections


def contention(source, frames):
    """Compare recorded Neuron calls with same-source observations and HTP waits.

    Use the complete trace, including generation on either side of the window.
    Only a recorded interval can establish contention. Missing calls, an
    unanswered prefix or absent HTP timestamps cannot establish idle time.
    """
    jobs = sorted((s['L'][2], s['L'][3]) for s in source.values()
                  if 'L' in s and s['L'][4])
    for i, (lo, hi) in enumerate(jobs):
        require(0 < lo <= hi and (not i or jobs[i-1][1] <= lo), 'overlapping generation')
    starts = [lo for lo, _ in jobs]
    stops = [hi for _, hi in jobs]

    def running(when):
        i = bisect_right(starts, when) - 1
        return i >= 0 and when < stops[i]

    counts = Counter()
    waits, occupied, remaining = [], [], []
    for frame in frames:
        row = source[frame['id']]
        if 'F' not in row:
            continue
        begin, _, _, deadline, ready, _ = row['F']
        counts['folds'] += 1
        if running(begin):
            counts['generating_at_sample'] += 1
            counts['applied_while_contended'] += frame['corrected'] == 1
        if not ready:
            counts['prefix_failed'] += 1
            continue
        if 'U' not in row:
            counts['missing_decision'] += 1
            continue
        if not row['U'][3]:
            counts['prefix_timeout'] += 1
            continue
        if 'H' not in row:
            counts['missing_call'] += 1
            continue
        _, request, claim, _, copied, _ = row['H']
        waits.append(claim - request)
        # Lock request is inclusive, acquisition exclusive. Sum only the
        # parts of recorded generation calls inside that interval.
        n = 0
        i = bisect_right(stops, request)
        while i < len(jobs) and starts[i] < claim:
            n += min(stops[i], claim) - max(starts[i], request)
            i += 1
        require(0 <= n <= claim - request, 'invalid lease coverage')
        occupied.append(n)
        remaining.append(claim - request - n)
        counts['htp_calls'] += 1
        counts['generation_overlap'] += n > 0
        counts['late'] += copied > deadline
        counts['late_with_overlap'] += copied > deadline and n > 0
    return dict(counts=dict(counts), wait_ns=sum(waits), occupied_ns=sum(occupied),
                occupied_ms=millis(occupied), other_ms=millis(remaining))


def gpu_group(s, counts, durations):
    requested, placed, _, _, cap, reason = s['Q']
    counts['plans'] += 1
    counts['plan_' + GPU_PLAN[reason]] += 1
    counts['before_refill'] += cap
    counts['requested'] += requested
    counts['unallocated'] += requested - placed
    evidence = dict(plan=GPU_PLAN[reason], cap=cap, requested=requested, placed=placed)
    if 'G' in s:
        _, _, _, _, a, b = s['G']
        evidence['pair'] = [a, b]
        if requested:
            counts['pairs'] += 1
            counts['both_ids'] += bool(a and b)
            counts['distinct_ids'] += bool(a and b and a != b)
    if 'V' in s:
        submit, sent, wait, done, _, _ = s['V']
        counts['submit_wait'] += 1
        evidence['host_ns'] = [submit, sent, wait, done]
        durations['gpu_submit'].append(sent - submit)
        durations['gpu_wait'].append(done - wait)
        durations['gpu_submit_through_wait'].append(done - submit)
    return evidence


def gpu_slot(entry, slot, phase, durations, period):
    bits, planned = entry['timing']
    target, desired = entry.get('D', [0] * 6)[2:4]
    slot.update(planned=planned, target=target, desired=desired)
    if bits:
        slot['interpolation'] = struct.unpack('<f', bits.to_bytes(4, 'little'))[0]
        phase['interpolated'] += 1
    if planned:
        phase['planned'] += 1
    if not target:
        return
    phase['targeted'] += 1
    if slot['status'] == 'unique_signal':
        diff = slot['signal'] - target
        durations['gpu_signal_minus_target'].append(diff)
        phase['targeted_unique'] += 1
        if period:
            phase['over_half_period_late'] += 2 * diff > period
            phase['over_half_period_early'] += 2 * diff < -period


def inspect(text, start, end, stamps=None, period=None):
    """Select by SR observation time. Use a tail after end to collect callbacks."""
    source, txs, corrections = parse(text)
    require(0 < start < end, 'invalid observation window')
    require(min(s['time'] for s in source.values()) <= start and
            max(s['time'] for s in source.values()) >= end, "trace does not bracket the window")
    window = {k: s for k, s in source.items() if start <= s['time'] < end}
    require(window, "no recorded source in window")
    # A timestamp shared by separate outputs is a transaction completion,
    # not proof of distinct visible frames. Include neighbours outside the cut.
    signals = Counter(e['P'][3] for e in txs.values() if 'P' in e and e['P'][3])
    ring = set(stamps or [])
    if stamps is not None:
        require(0 < period and ring and min(ring) <= start < end <= max(ring), 'insufficient layer coverage')
    stats = Counter()
    phases = defaultdict(Counter)
    engines = defaultdict(Counter)
    durations = defaultdict(list)
    miss, lost, visible = [], [], []
    modes = Counter()
    frames = []
    for key, s in window.items():
        sid, frame, producer, when, phase, flags = s['S']
        route, hit, iw, ih, ow, oh = s['R']
        require(hit in (0, 1, 2) and 0 <= route <= 5 and min(iw, ih, ow, oh) > 0, 'invalid SR observation')
        require(0 <= flags <= 255 and (not flags & 128 or
                (flags & 64 and flags & 2 and route in (4, 5))), 'invalid motion detail observation')
        modes[f'{route}/{iw}x{ih}/{ow}x{oh}'] += 1
        stats['draws'] += 1
        stats['new'] += bool(flags & 1)
        stats['locked'] += bool(flags & 2)
        stats['guarded'] += bool(flags & 8)
        if 'I' in s:
            result, mask, *_ = s['I']
            status = ('unmatched', 'latest', 'timed', 'buffer', 'repeat', 'unavailable',
                      'ineligible', 'focus', 'surface')[result]
            stats['identity_' + status] += 1
            if mask & 131072:
                stats['extended_ring'] += 1
                if mask & 65536:
                    stats['extended_head'] += 1
                    stats['extended_head_' + status] += 1
            if mask & 32768:
                stats['private_draws'] += 1
                stats[('marked_' if mask & 16384 else 'unmarked_') + status] += 1
            if mask & 256:
                stats['after_long_recording_' + status] += 1
            if mask & 262144:
                stats['delayed_recovery_' + status] += 1
            if mask & 524288:
                stats['timed_binding_confirmed'] += 1
            if mask & 512:
                stats['head_binding_conflict_' + status] += 1
            if mask & 1024:
                stats['newer_head_' + status] += 1
            if mask & 2048:
                stats['bad_commit_time_' + status] += 1
            if mask & 4096:
                stats['bad_head_time_' + status] += 1
            if mask & 8192:
                stats['serial_ahead_' + status] += 1
            if not result:
                if (mask & 13) == 8:
                    stats['unmatched_full_cold'] += 1
                if mask & 32:
                    stats['unmatched_overwritten'] += 1
                if mask & 16:
                    stats['unmatched_gap'] += 1
                if mask & 128:
                    stats['unmatched_equal_steps'] += 1
        if flags & 64:
            stats['post_motion_requested'] += 1
            stats['post_motion_recorded'] += bool(flags & 128)
        stats['producer_link'] += bool(producer)
        measure_clocks(s, stats, durations)
        if hit == 2:
            require(sid, 'untagged asynchronous correction')
            hit = corrections.get(sid)
        # This counts a recorded correction. Its presentation needs distinct
        # proof below. A repeated draw is never a fresh correction opportunity.
        if flags & 1 and route:
            stats['opportunities'] += 1
            stats['corrected'] += hit == 1
            stats['unknown_correction'] += hit is None
            miss.append(hit != 1)
        if 'W' in s:
            q, w, r, sr, inp, done = s['W']
            require(0 < q <= w <= r <= sr <= done, 'invalid worker times')
            if inp:
                require(sr <= inp <= done, 'invalid input time')
                durations['worker_wait_after_sr'].append(inp - sr)
            else:
                stats['input_fence_failed'] += 1
            durations['worker_queue'].append(w - q)
            durations['worker_wait'].append(r - w)
            durations['worker_sr_call'].append(sr - r)
        if 'L' in s:
            a, b, c, d, allowed, source_period = s['L']
            require('W' in s and 0 < s['W'][4] <= a <= b <= c <= d <= s['W'][5] and
                    allowed <= 1 and source_period > 0, 'invalid generation lease')
            stats['neuron_denied'] += not allowed
            durations['neuron_admission'].append(b - a)
            durations['neuron_lease'].append(c - b)
            if allowed:
                durations['neuron_generate'].append(d - c)
        if 'N' in s:
            _, a, b, requested, generated, elapsed = s['N']
            require(generated <= requested <= 3, 'invalid Neuron phase count')
            stats['jobs'] += 1
            stats['neuron_requested'] += requested
            stats['neuron_returned'] += generated
            if elapsed:
                durations['neuron_call'].append(elapsed)
        # Q and G are separately observable. A queued group can lose a
        # slot before it is shown. A missing Q never implies GPU or NPU.
        name = 'missing'
        gpu = {}
        if 'Q' in s:
            requested, placed, real, engine, *_ = s['Q']
            require(placed <= requested <= 3 and real <= 1, 'invalid composition count')
            require(engine in (0, 2, 3), 'invalid output engine')
            name = {0: 'unbound', 2: 'gpu', 3: 'neuron'}[engine]
            engines[name]['compositions'] += 1
            engines[name]['placed'] += placed
            engines[name]['with_real'] += real
            stats['composition_extras'] += requested
            stats['placed_extras'] += placed
            stats['composition_real'] += bool(real)
            if s['Q'][5]:
                gpu['gpu'] = gpu_group(s, engines[name], durations)
        if 'E' in s:
            mode, capable, used, _, w, h = s['E']
            receipt = engines['neuron']
            receipt['real_compatible'] += capable
            receipt['real_requested'] += mode == 1
            receipt['real_control'] += mode == 2
            receipt['real_exchanged'] += used
            receipt['real_copied'] += 1 - used
            receipt['real_exchanged_pixels'] += used * w * h
        if 'B' in s:
            offered, linear, total, ok, send_begin, send_end = s['B']
            receipt = engines['neuron']
            receipt['queued_attempts'] += 1
            receipt['queued_success'] += ok
            receipt['linear_offered'] += offered
            if ok:
                receipt['linear_sent'] += linear
                receipt['ring_sent'] += total - 1 - linear
            durations['neuron_send_queued'].append(send_end - send_begin)
        if 'G' in s:
            m, real, queued, cut, *_ = s['G']
            require(m <= 3 and max(real, queued, cut) <= 1, 'invalid group')
            if 'Q' in s:
                require(s['G_ns'] >= s['Q_ns'] and m <= placed, 'inconsistent group')
                if not queued:
                    durations[name + '_copy_to_group'].append(s['G_ns'] - s['Q_ns'])
            engines[name]['groups'] += 1
            engines[name]['queued'] += queued
            engines[name]['trimmed'] += cut
            engines[name]['group_extras'] += m
            stats['groups'] += 1
            stats['group_cut'] += cut
            stats['queued'] += queued
            stats['planned_slots'] += m + real
        seen_real = False
        slots = []
        for entry in s['transactions']:
            k = entry['phase']
            real = entry['real']
            dest = 'real' if real else f'generated_{k+1}'
            def add(key):
                stats[key] += 1
                phases[dest][key] += 1
            add('attempt')
            code, actual = 'submission_unknown', 0
            if 'D' in entry:
                code = 'rejected'
                if entry['D'][1]:
                    add('accepted')
                    code = 'no_callback'
                    if 'P' in entry:
                        _, latch, cb, signal, err, _ = entry['P']
                        add('callback')
                        if latch >= entry['start']:
                            durations['latch'].append(latch - entry['start'])
                        code = ('pending', 'absent', 'ioctl', 'error', 'unknown_time')[err-1] if err else 'early_signal'
                        if not err and signal >= max(entry['start'], latch):
                            add('signalled')
                            actual = signal
                            code = 'shared_signal'
                            if signals[signal] == 1:
                                code = 'unique_signal'
                                seen_real |= real
                                if real and hit == 1:
                                    stats['real_with_correction'] += 1
                                if real and flags & 128:
                                    stats['real_with_post_motion'] += 1
                                visible.append(signal)
                                durations['submit_to_signal'].append(signal - entry['start'])
                                durations['observe_to_signal'].append(signal - s['time'])
                                if producer:
                                    durations['ledger_to_signal_' + dest].append(signal - producer)
                                if when:
                                    durations['sample_to_signal_' + dest].append(signal - when)
                                if signal in ring:
                                    add('layer_exact')
                                    engines[name]['real_exact' if real else 'generated_exact'] += 1
            add(code)
            slot = dict(tx=entry['tx'], phase=dest, status=code, signal=actual)
            if gpu:
                gpu_slot(entry, slot, phases[dest], durations, period)
            slots.append(slot)
        lost.append(not seen_real)
        frames.append(dict(id=key, frame=frame, sid=sid, producer=producer, phase=phase, flags=flags,
                           corrected=hit, worker=s.get('N'), slots=slots, **gpu))
    visible.sort()
    intervals = [y - x for x, y in zip(visible, visible[1:])]
    durations['between_unique_signals'] = intervals
    extra = {'contention': contention(source, frames)} if stats['current_fold'] else {}
    return dict(start=start, end=end, modes=dict(modes), counts=dict(stats), **extra,
                engines={k: dict(v) for k, v in engines.items()},
                unique_per_second=len(visible)*UT/(end-start), worst_correction_gap=longest(miss),
                worst_draws_without_unique_endpoint=longest(lost), layer_samples=sum(start <= t < end for t in ring),
                signal_gaps_over_1_5_period=None if not period else sum(2*t > period*3 for t in intervals),
                phases={k: dict(v) for k, v in phases.items()},
                ms={k: millis(v) for k, v in durations.items()}, frames=frames)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("start", type=int)
    parser.add_argument("end", type=int)
    parser.add_argument("--layer", type=Path)
    parser.add_argument("--out", type=Path)
    args = parser.parse_args()
    period = stamps = None
    if args.layer:
        sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
        import presentation
        period, stamps, _ = presentation.timeline(args.layer.read_text())
    result = inspect(args.trace.read_text(), args.start, args.end, stamps, period)
    if args.out:
        with args.out.open('x') as f:
            json.dump(result, f, indent=2)
            f.write('\n')
    del result['frames']
    print(json.dumps(result, indent=2))
