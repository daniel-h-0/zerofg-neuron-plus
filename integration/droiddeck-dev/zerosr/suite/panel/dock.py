"""Join dock power to an in-game SR interval by fresh source markers."""
import argparse
import json
import math
from pathlib import Path
import sys

import readback

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import pair_telemetry

require = readback.require


def marker(text, records):
    """Match both the lead-in and the newer source to this exact trace."""
    lines = text.splitlines()
    require(len(lines) == 4, 'source marker')
    before, after = float(lines[0]), float(lines[3])
    require(0 <= before <= after and after - before <= .35, 'stale source marker')
    rows = []
    for line in lines[1:3]:
        items = line.split(',')
        require(len(items) == 11 and items[0] == 'S', 'source marker type')
        seq, ns = map(int, items[1:3])
        require(0 < seq <= len(records) and records[seq - 1] == line, 'different panel trace')
        rows.append((seq, ns))
    require(rows[0][0] < rows[1][0] and 0 < rows[1][1] - rows[0][1] <= 350_000_000,
            'no fresh source observation')
    # /proc/uptime is printed to hundredths. Its epoch includes suspend.
    # Never directly subtract the compositor clock from an uptime reading.
    return before, after + .01, rows[1][1]


def attach(result, trace, first, last, sensors, *, allow_thermal_only=False):
    records = trace.splitlines()
    b0, e0, t0 = marker(first, records)
    b1, e1, t1 = marker(last, records)
    require(t0 == result['start'] and t1 == result['end'], 'different source interval')
    duration = (t1 - t0) / readback.UT
    require(b1 - e0 <= duration <= e1 - b0, 'device clocks disagree')
    lines = []
    mixed = 0
    for line in sensors.splitlines():
        parts = line.split()
        require(len(parts) == 20, 'sensor line')
        mixed += int(parts[3]) != 0
        begin, end = float(parts[0]), float(parts[-1])
        require(math.isfinite(begin) and 0 <= end - begin <= .050001, 'slow sensor read')
        lines.append(' '.join(parts[:-1]))
    # Cover only the interior bounded by the *latest* possible start and
    # *earliest* possible end. measure() also guards complete sensor intervals.
    data = pair_telemetry.measure('\n'.join(lines), e0, b1,
                                  thermal_only=allow_thermal_only and mixed > 0)
    if mixed:
        data['nonzero_battery_readings'] = mixed
    return dict(start=t0, end=t1, bounds_s=[e0, b1], **data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    args = parser.parse_args()
    root = args.directory
    def read(name):
        return (root / name).read_text()
    trace = read('trace.csv')
    start, end = int(read('start')), int(read('end'))
    result = readback.inspect(trace, start, end)
    print(json.dumps(attach(result, trace, read('start.edge'), read('end.edge'), read('sensors')), indent=2))


if __name__ == '__main__':
    main()
