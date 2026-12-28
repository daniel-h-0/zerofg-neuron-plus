#!/usr/bin/env python3
"""Write the fixed-output figure. Run python3 spatial/chart.py > figures/spatial.svg."""
import json
from pathlib import Path

from comparison import compare

DATA = Path(__file__).resolve().parents[1] / "measurements/evidence/spatial"


def read(name):
    return json.loads((DATA / (name + ".json")).read_text())


def quality():
    # Keep one approximately 16:9 path, including odd widths. A separate test
    # sweeps one axis through each of the old fixed-ratio branches.
    widths, groups = {}, {}
    for dataset in (read("curves"), read("sweep")):
        for scene in dataset["values"].values():
            for case, arms in scene.items():
                w, h = map(int, case.split("-")[0].split("x"))
                groups.setdefault((w, h), []).append(arms)
                widths.setdefault(h, set()).add(w)
    series = {}
    for h, candidates in sorted(widths.items()):
        w = min(candidates, key=lambda v: (abs(9*v-16*h), v))
        if h >= 1080 or w >= 1920 or abs(9*w-16*h) > 18:
            continue
        cases = groups[w, h]
        if len(cases) != 6:
            raise ValueError(f"Incomplete comparisons at {w}x{h}")
        for route in ("lite", "fsr20", "previous", "gpu", "npu"):
            change = compare(cases, route, "plain")["delta"]
            series.setdefault(route, []).append((h, -change[0], -change[1]))
    return series


def costs():
    series = {}
    for row in read("thor-timing")["measurements"]:
        w, h, method, mhz, samples, median, *_ = row
        if mhz != 615 or samples != 36:
            raise ValueError(f"Mixed clocks or incomplete run at {w}x{h}")
        series.setdefault("gpu" if method == "menu" else method, []).append((h, median/1000))
    for run in read("thor-pace")["runs"]:
        if run["fps"] != 60:
            continue
        if run["sharp"] or not run["hits"]:
            raise ValueError("Expected corrected NPU draws at 60 fps")
        series.setdefault("npu", []).append((run["height"], run["corrected_gpu_us"]["median"]/1000))
    return series


INK, SUBTLE = "#17283c", "#485e72"
COLORS = dict(gpu="#1463bb", npu="#007a57", previous="#b65317", lite="#8464a9", fsr20="#566479")
NAMES = dict(gpu="ZeroSR GPU · 10%", npu="ZeroSR NPU · 0%", previous="C9 · 20%",
             lite="Grid Lite", fsr20="FSR 1 · 20%")


def plot():
    frame = ['<svg xmlns="http://www.w3.org/2000/svg" width="1160" height="985" role="img" '
             'viewBox="0 0 1160 985" aria-labelledby="title desc">',
             '<title id="title">ZeroSR at a fixed 1920 × 1080 output</title>',
             '<desc id="desc">Image and motion error saved relative to the plain scaler, then GPU '
             'time per input. Unjittered host replays and offscreen AYN Thor measurements.</desc>',
             '<rect width="100%" height="100%" fill="#fafbfd"/>',
             '<g font-family="DejaVu Sans, sans-serif">']

    def text(x, y, s, size=16, color=SUBTLE, weight=400, anchor="start"):
        frame.append(f'<text x="{x:g}" y="{y:g}" fill="{color}" font-size="{size}" '
                     f'font-weight="{weight}" text-anchor="{anchor}">{s}</text>')

    def line(x0, y0, x1, y1, color, width=1):
        frame.append(f'<path d="M{x0:g} {y0:g}L{x1:g} {y1:g}" stroke="{color}" stroke-width="{width}"/>')

    def panel(top, title, data, column, ticks):
        def x(h):
            return 96 + (h-180)/900*1004

        def y(v):
            return top + (ticks[-1]-v)/(ticks[-1]-ticks[0])*172

        text(38, top-20, title, 20, INK, 700)
        for h in range(180, 1081, 180):
            line(x(h), top, x(h), top+172, "#d6dee8", 1.8 if h in (540, 720) else 1)
            text(x(h), top+197, f"{h}p", anchor="middle")
        for tick in ticks:
            line(96, y(tick), 1100, y(tick), "#a9b9c8" if tick == 0 else "#d6dee8", 1.6 if tick == 0 else 1)
            text(82, y(tick)+6, f"{tick:g}", anchor="end")
        for route, samples in data.items():
            color = COLORS[route]
            pts = [(x(r[0]), y(r[column])) for r in sorted(samples)]
            if any(b < top-.01 or b > top+172.01 for _, b in pts):
                raise ValueError(f"Data outside chart for {route}")
            path = " ".join(f"{a:.1f},{b:.1f}" for a,b in pts)
            width = 3 if route in ("gpu", "npu") else 2
            frame.append(f'<polyline points="{path}" fill="none" stroke="{color}" '
                         f'stroke-linejoin="round" stroke-width="{width}"/>')
            for a,b in pts:
                frame.append(f'<circle cx="{a:.1f}" cy="{b:.1f}" r="{width}" fill="{color}"/>')

    text(38, 44, "ZeroSR at a fixed 1920 × 1080 output", 30, INK, 700)
    text(38, 77, "Both axes enlarged. Each quality point averages three scenes with and without 2 × 2 coverage.", 17)
    for x, route in zip((40, 278, 514, 746, 922), NAMES):
        line(x, 112, x+25, 112, COLORS[route], 4)
        text(x+34, 118, NAMES[route], color=INK, weight=600)
    series = quality()
    panel(187, "Image error saved vs. the plain scaler (%)  ↑", series, 1, [-15,-10,-5,0,5,10,15])
    panel(460, "Motion error saved vs. the plain scaler (%)  ↑", series, 2, [-15,-10,-5,0,5,10])
    panel(733, "GPU time on the Thor (ms)  ↓", costs(), 1, [0,.5,1,1.5,2])
    text(38, 967, "The NPU line in the timing panel shows only GPU work. HTP runs separately and buffers one source frame.", 17)
    return "\n".join([*frame,"</g></svg>"])


if __name__ == "__main__":
    print(plot())
