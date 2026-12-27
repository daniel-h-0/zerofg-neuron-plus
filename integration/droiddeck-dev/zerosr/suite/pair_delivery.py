"""Cross-check offscreen SR, Neuron+ and timestamp records. No scanout inference."""
import argparse
from itertools import groupby
import json
from math import ceil, isfinite
from pathlib import Path
import re


def require(ok, why):
    if not ok:
        raise ValueError(why)


def spans(values):
    """Nearest rank, including the worst observation and retaining missing series."""
    v = sorted(values)
    if not v:
        return None
    return dict(n=len(v), p50=v[(len(v)-1)//2], p95=v[ceil(.95*len(v))-1],
                p99=v[ceil(.99*len(v))-1], maximum=v[-1])


def streak(bits):
    return max((sum(1 for _ in group) for key, group in groupby(bits) if key), default=0)


def check(text):
    def one(prefix, pattern):
        rows = [s for s in lines if s.startswith(prefix)]
        match = re.fullmatch(pattern, rows[0]) if len(rows) == 1 else None
        require(match, f"bad or ambiguous {prefix}")
        return match.groups()

    lines = text.splitlines()
    require("FAIL:" not in text, "failed replay")
    driver, = one("driver=", r"driver=18 name=turnip Mesa driver info=(.+) gpu=Turnip .+")
    grid, jitter, frames, fixture = one(
        "profile=", r"profile=(any|npu|npuknots)(j?) frames=(\d+) paced=1 depth=2 phase_fixture=([01])")
    frames = int(frames)
    jitter = int(bool(jitter))
    require(jitter == int(fixture) and 16 <= frames <= 128 and not (jitter and frames % 4),
            "input cycle")
    iw, ih, ow, oh, extended = one(
        "input=", r"input=(\d+)x(\d+) output=(\d+)x(\d+) temporal_detail=0( continuous=1)?")
    iw, ih, ow, oh = map(int, (iw, ih, ow, oh))
    fixed = oh == 1080 and (iw, ih) in ((1280, 720), (960, 540))
    require(oh in (720, 1080) and ow == oh*16//9 and 64 <= iw <= ow and 64 <= ih <= oh
            and (iw, ih) != (ow, oh) and fixed != bool(extended), "feature geometry")
    count = int(one("PASS", r"PASS pairs=(\d+)")[0])
    require(2 <= count and lines[-1] == f"PASS pairs={count}", "incomplete replay")
    mult, cold, early, same, parallel = one(
        "paced_pair=", r"paced_pair=([234]) warm=32 cold_ms=([\d.]+) early=([01]) same=([01]) parallel=([01])")
    mult, early, same, parallel = map(int, (mult, early, same, parallel))
    require(count * mult <= 18000, "paired run exceeds 150 seconds")
    htp = grid != "any"
    knots = grid == "npuknots"
    require(not (knots and same), "knots require delayed correction")
    require(float(cold) > 0 and parallel <= same <= early <= int(htp), "schedule")
    period, lag = 1000*mult/120, int(htp and not same)
    hits, skips = map(int, one("grid=", r"grid=(\d+) drains=0 skips_including_warmup=(\d+)"))
    fold, folds = map(int, one("early_fold", r"early_fold requested=([01]) submitted=(\d+)"))
    require(fold == early == bool(folds) and folds <= count+32, "fold submission")
    if same:
        require(one("same_source", r"same_source requested=1 submitted=(\d+)") == (str(folds),),
                "current submission")
    else:
        require(not any(s.startswith("same_source") for s in lines), "unexpected current submission")
    if parallel:
        issued, applied, missed = map(int, one("async_source",
            r"async_source requested=1 enabled=1 submitted=(\d+) applied=(\d+) missed=(\d+)"))
        require(0 < issued <= folds and applied+missed == issued and hits <= applied <= hits+32,
                "timeline signal")
    else:
        require(not any(s.startswith("async_source") for s in lines), "unexpected timeline signal")
    clocks = [s.split() for s in lines if s.startswith("pair ")]
    draws = [s.split(",") for s in lines if re.match(r"^\d+,", s)]
    require(len(clocks) == count+32 and len(draws) == count, "missing source records")
    service = {}
    for ix, record in enumerate(clocks, 1):
        _, i, ticket, a, b, want, got, hvx, us, gpu, output, due, start, end, source, display = record
        i, ticket, a, b, want, got, us, source, display = map(
            int, (i, ticket, a, b, want, got, us, source, display))
        hvx, gpu, output, due, start, end = map(float, (hvx, gpu, output, due, start, end))
        require(i == ix and source > 0 and source not in service and us >= -1 and
                all(isfinite(x) and x >= 0 for x in (hvx, gpu, output, due, start, end))
                and end > start and gpu > 0 and output > 0, "invalid timer or identity")
        require((want, a, b) in ((0, 0, 0), (mult-1, ix-1, ix)) and got in (0, want)
                and (not got or (ix > 1 and hvx > 0)), "wrong generation pair")
        require((ticket == 0 or (htp and ticket == source)) and (htp or (us == -1 and ix == source)),
                "worker ticket")
        service[source] = dict(i=i, generated=got, hvx=hvx, gpu=gpu, output=output, us=us, due=due,
                               start=start, end=end, display=display)
    records = list(service.values())
    replies = sum(x["us"] >= 0 for x in records)
    if knots:
        require(int(one("knots_completed", r"knots_completed=(\d+)")[0]) == replies, "knot count")
    else:
        require(not any(s.startswith("knots_completed") for s in lines), "unexpected knot count")
    if extended and htp and not knots:
        require(int(one("packed_completed", r"packed_completed=(\d+)")[0]) == replies, "packed count")
    else:
        require(not any(s.startswith("packed_completed") for s in lines), "unexpected packed count")
    if htp:
        require(replies > 0, "HTP never served a request")
    used, generated, intervals, ages, ready = [], [], [], [], []
    discontinuities = []
    for i, row in enumerate(draws):
        ix, record, worker, read, total, drain, hit, source, residual, display, interval, age, lock = row
        ix, hit, source, residual, display, lock = map(int, (ix, hit, source, residual, display, lock))
        record, worker, read, total, drain, interval, age = map(float, (record, worker, read, total, drain, interval, age))
        r, prev = records[i+32], records[i+31]
        require(all(isfinite(x) and x >= 0 for x in (record, worker, read, total, drain, interval, age))
                and not drain and interval and ix == i and lock == jitter and hit in (0, 1)
                and abs(record+worker+read-total) < .001 and abs(r["end"]-r["start"]-total) < .001
                and abs(r["end"]-r["due"]-age) < .001 and abs(r["end"]-prev["end"]-interval) < .001
                and abs(r["due"]-prev["due"]-period) < .001, "inconsistent schedule")
        require(service.get(source) is r and r["display"] == display == source-lag and
                service.get(display) is records[i+32-lag], "stale source or display")
        discontinuity = display != prev["display"] + 1
        require(not (r["generated"] and discontinuity), "generated across a discontinuity")
        if discontinuity:
            discontinuities.append(i)
        require((not htp and hit and not residual) or
                (htp and residual == hit*display and (not hit or service[display]["us"] >= 0)),
                "unconfirmed correction")
        used.append(hit)
        generated.append(r["generated"])
        intervals.append(interval)
        ages.append(round(r["end"]-service[display]["due"], 5))
        ready.append(age)
    require(sum(used) == hits, "grid mismatch")
    sample, shown, detail, locked, phases = map(int, one(
        "retained=", r"retained=(\d+) source=(\d+) grid=([01]) locked=([01]) generated=(\d+)"))
    require((sample, shown, detail, locked, phases) ==
            ((31+count-lag) % frames, records[-1]["display"], used[-1], jitter, generated[-1]),
            "retained source differs from final measured pair")
    warm = records[32:]
    return dict(driver=driver, input=f"{iw}x{ih}", height=oh, multiplier=mult, cadence=120//mult,
                retained=sample, retained_grid=detail, retained_phases=phases, profile=grid,
                jitter=jitter, schedule=("gpu" if not htp else ("normal", "early", "current", "parallel")[
                    early+same+parallel]), sources=count, lag=lag, cold_ms=float(cold),
                warmup_max_ms=max(round(r["end"]-r["start"], 5) for r in records[:32]),
                generated=sum(generated), missing=(mult-1)*count-sum(generated),
                discontinuities=discontinuities, input_wraps=sum((i+32-lag) % frames == 0 for i in range(count)),
                missing_streak=streak(g == 0 for g in generated), skips_with_warmup=skips,
                corrected=hits if htp else None, eligible=count if htp else None,
                correction_transitions=sum(x != y for x, y in zip(used, used[1:])),
                correction_miss_streak=streak(not x for x in used),
                gpu_input_ms=spans(r["gpu"] for r in warm), gpu_readback_ms=spans(r["output"] for r in warm),
                hvx_call_ms=spans(r["hvx"] for r in warm if r["generated"]),
                htp_execution_us=spans(r["us"] for r in warm if r["us"] >= 0),
                interval_ms=spans(intervals), due_to_readback_ms=spans(ready), image_age_ms=spans(ages),
                over_two_periods=sum(x > 2*period for x in ready),
                late_streak=streak(x > 2*period for x in ready))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stdout", type=Path, nargs="+")
    print(json.dumps([check(p.read_text()) for p in parser.parse_args().stdout], indent=2))
