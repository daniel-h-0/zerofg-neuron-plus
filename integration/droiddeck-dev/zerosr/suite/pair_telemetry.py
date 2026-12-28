"""Bound dock-input and temperature samples to measured replay work.

This is an offline sidecar for the two paced replay formats. It does not
replace either result checker. All wall clocks use device uptime in seconds.
"""
import argparse
import csv
from math import isfinite
from pathlib import Path
import sys

from pair_delivery import check, require


def work_interval(text):
    """Time of first measured issue and last completion from the replay epoch."""
    lines = text.splitlines()
    if not text.startswith("meta,"):
        check(text)
        measured = [line.split() for line in lines if line.startswith("pair ")][32:]
        return float(measured[0][12]) / 1000, float(measured[-1][13]) / 1000
    fields = lines[0].split(",")[1:]
    meta = dict(field.split("=") for field in fields)
    require(len(meta) == len(fields) and {"steady", "warm", "open_ms", "paced"} <= meta.keys(),
            "bad graphics metadata")
    n, warm, opened = int(meta["steady"]), int(meta["warm"]), float(meta["open_ms"])
    require(lines[-1] == "PASS" and warm > 0 and n > 1 and meta["paced"] == "1" and
            isfinite(opened) and opened > 0, "unpaced or failed graphics replay")
    start = next((i for i, row in enumerate(lines) if row.startswith("frame,")), None)
    require(start is not None, "missing graphics header")
    reader = csv.DictReader(lines[start:-1])
    columns = reader.fieldnames or []
    require(len(columns) == len(set(columns)) and
            {"frame", "measured", "ready_ms", "cadence_ms"} <= set(columns), "graphics columns")
    draws = list(reader)
    require(len(draws) == n + warm, "incomplete graphics replay")
    # cadence_ms is done[i] - done[i-1], with zero for the first draw.
    # Only the span is exact. First issue follows open_ms by at least zero.
    t = opened
    for i, row in enumerate(draws):
        require(None not in row and None not in row.values(), "short or long graphics row")
        ready, delta = float(row["ready_ms"]), float(row["cadence_ms"])
        require(int(row["frame"]) == i and int(row["measured"]) == int(i >= warm)
                and isfinite(ready) and ready > 0 and isfinite(delta)
                and (delta >= ready - .001 if i else delta == 0), "graphics clock or index")
        t += delta if i else ready
        if i == warm:
            first = t - ready
    return first / 1000, t / 1000


def bounds(begin, end, first, last):
    """Intersection for every possible epoch consistent with the shell bracket.

    Reads of /proc/uptime round down to centiseconds. The process, including
    startup and teardown, lies between those reads. Account for both without
    assuming either cost or synchronizing phone and workstation clocks.
    """
    require(0 < begin < end and 0 < first < last, "invalid replay interval")
    slack = end + .01 - begin - last
    require(isfinite(slack) and slack >= 0, "replay outside shell interval")
    lo, hi = begin + slack + first, begin + last
    require(hi - lo >= 1, "less than one second of unambiguous replay")
    return lo, hi


def measure(samples, lo, hi, *, thermal_only=False):
    """Integrate complete sample intervals only. Never turn a missing reading into zero."""
    require(hi > lo and isfinite(hi) and isfinite(lo), "bad measurement window")
    rows = []
    charge = None
    low, high = 100, 0
    previous = None
    for line in samples.splitlines():
        parts = line.split()
        require(len(parts) == 19, "need uptime, USB and battery, clock, four NSP and eight GPU readings")
        t = float(parts[0])
        ua, uv, batt, voltage, soc, hz, *temp = map(int, parts[1:])
        require(isfinite(t) and t >= 0 and (previous is None or t > previous), "sensor clock")
        previous = t
        require(0 < ua <= 10_000_000 and 3_000_000 < uv <= 24_000_000
                and 2_000_000 < voltage < 6_000_000 and 0 <= soc <= 100
                and (abs(batt) <= 10_000_000 if thermal_only else batt == 0),
                "require dock power and zero battery current throughout")
        if charge is None:
            charge = soc
        low, high = min(low, soc), max(high, soc)
        # A single percentage boundary under mixed supply can still
        # qualify temperatures. Never integrate it as dock power.
        require(high - low <= int(thermal_only), "charge changed")
        require(0 <= hz <= 3_000_000_000 and min(temp) > 0 and max(temp) < 150_000,
                "clock or thermal data")
        # The logger timestamps before reading. Keep a 50 ms guard for
        # sequential reads in addition to the 10 ms uptime resolution.
        if lo <= t and t + .06 <= hi:
            rows.append((t, ua * uv / 1e12, max(temp[:4]) / 1000, max(temp[4:]) / 1000, hz / 1e6))
    require(len(rows) >= 4 and rows[0][0] - lo <= .5 and hi - rows[-1][0] <= .6,
            "insufficient sensor coverage")
    energy = 0.
    for a, b in zip(rows, rows[1:]):
        dt = b[0] - a[0]
        require(dt <= .5, "sensor gap")
        energy += dt * (a[1] + b[1]) * .5
    duration = rows[-1][0] - rows[0][0]
    require(duration >= .7, "short observation")
    _, power, nsp, gpu, clock = zip(*rows)
    sensors = dict(samples=len(rows), observed_s=round(duration, 3),
                   nsp_peak_c=max(nsp), gpu_peak_c=max(gpu), nsp_delta_c=round(nsp[-1]-nsp[0], 2),
                   gpu_delta_c=round(gpu[-1]-gpu[0], 2), gpu_min_mhz=min(clock), gpu_max_mhz=max(clock),
                   battery_pct=charge)
    if low != high:
        del sensors['battery_pct']
        sensors['charge_span_pct'] = high - low
    if not thermal_only:
        sensors.update(usb_mean_w=round(energy/duration, 4), usb_peak_sample_w=round(max(power), 4),
                       usb_observed_j=round(energy, 4))
    return sensors


def report(case):
    first, last = work_interval((case/"out").read_text())
    begin, end = (float((case/file).read_text().split()[0]) for file in ("begin", "end"))
    lo, hi = bounds(begin, end, first, last)
    return dict(case=case.name, window_s=round(hi-lo, 3),
                **measure((case/"sensors").read_text(), lo, hi))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("case", nargs="+", type=Path)
    rows = [report(case) for case in parser.parse_args().case]
    writer = csv.DictWriter(sys.stdout, fieldnames=list(rows[0]))
    writer.writeheader()
    writer.writerows(rows)


if __name__ == "__main__":
    main()
