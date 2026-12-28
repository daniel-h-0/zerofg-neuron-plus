# 120 Hz targets during a changing turn

This private Android replay compares the [GPU scheduler](../PLANNER.md)
with the same scheduler plus [continued turns](README.md). The planner,
adapter and 25 source pictures are unchanged. Each arm ran twice per
driver, in opposite order on system and Turnip. Each process first
forced the same three pictures before and after its eight timed passes.
The Android checks require the camera and ordinary control CRCs specific
to each driver, and the [scorer](../plan_score.py) checks shader sets.

Each arm submitted 872 inserts across 384 paced groups. In every
group the last fence signaled before the first planned insert.
The fixed-input check and last readback per train establish execution.
They do not establish which pictures would reach a live display. The
worker has no swapchain, actual frame feedback or concurrent gameplay.

## Required and planned wait

All values are milliseconds. Time zero for a group is the beginning of
the planning call after the newer source B becomes available. Ready is
time to completion of the whole group including the GPU fence. The lead
assumption follows the compositor's readiness model of one refresh plus
2 ms. Adding that lead to the observed completion estimates the earliest
usable instant before rounding to the refresh grid. The next column
requires a scheduled tick strictly after the previous real frame.
Planned B is when the newer source itself would be presented.

| Continued turns, 48 groups per row | Ready | Ready + lead | First eligible tick with lead | Planned first | Planned B |
| --- | ---: | ---: | ---: | ---: | ---: |
| System 30×4 | 16.20 | 26.54 | 30.15 | 29.58 | 54.58 |
| Turnip 30×4 | 11.93 | 22.26 | 25.35 | 25.35 | 50.36 |
| System 40×4 | 12.74 | 23.07 | 30.16 | 29.65 | 46.32 |
| Turnip 40×4 | 9.51 | 19.85 | 26.11 | 26.11 | 42.78 |
| System 40×3 | 12.85 | 23.18 | 27.47 | 27.41 | 44.11 |
| Turnip 40×3 | 9.45 | 19.79 | 23.66 | 23.66 | 40.33 |
| System 30→60→30 | 13.03 | 23.36 | 32.28 | 32.23 | 53.47 |
| Turnip 30→60→30 | 9.68 | 20.01 | 31.38 | 31.43 | 48.89 |

Each cell is a median. At 30×4 the scheduling call came about one
source interval after A. First planned insert age relative to A was
63.02 ms on system and 58.78 ms on Turnip. The first 30×4 group after
priming finished in 10.00 and 7.77 ms, with first targets at 23.13 and
20.81 ms. The [paired score](paced.json) also retains implicit-route
timing, exact submitted counts, fence times relative to B's due time,
the first period alone and full trains. At the transition to 60 Hz,
both system arms finished two previous groups after the next source
time. Turnip had none.

The shortest measured time from an entire group completing until the
planned first insert was 3.15 ms on system and 9.21 ms on Turnip.
The modeled 10.33 ms lead failed on 43 and 3 groups respectively.
This is a modeled risk. Only presentation feedback can demonstrate
a missed latch. The two clocks for group entry and planner issue are
read separately. The calculation conservatively counts their interval
as work. A single Turnip control interruption left a 101 µs difference
between adjacent estimates. All other differences on that route were
under 5 µs. The same tick counts follow from phases and time differences.

## Missing refreshes

There are two different ways to miss the requested 120 Hz.

* A 30 Hz source needs three inserts, 40 Hz two, and 60 Hz one. Both
  arms supplied every requested count on all jittered passes (±1.1 ms).
  On each return from 60 to 30 Hz, zero-based periods 14, 15 and 16 of
  pass 4 supplied one insert instead of three. This is 12 missing
  inserts per arm per driver. The upper-median capacity recovers after
  three groups. No period overran its own source interval.
* Even with enough inserts, the plan may leave time for additional
  refreshes between targets. Given span S from the prior planned real
  picture A to B, the phase of each planned output is its offset in
  ticks divided by S. The first phase and first-to-last time determine
  S, which the [audit](margins.py) checks against consecutive B times.
  Every integer offset with no output is an empty scheduled refresh.
  The first group includes time after the priming target. These gaps
  overlap count deficits and cannot be added to them.

| Paced passes | Groups with empty ticks | Empty ticks | Below modeled lead |
| --- | ---: | ---: | ---: |
| System control | 24 | 40 | 43 |
| System continued | 25 | 42 | 43 |
| Turnip control | 23 | 38 | 15 |
| Turnip continued | 21 | 37 | 3 |

The [per-period receipt](margins.json) names every affected process,
pass, group and empty tick offset, with timing fields in minimum,
median, maximum order. With the previous plan held fixed and the same
slot count, an earlier B tick would still leave the modeled lead on
only 10 system and 12 Turnip groups. A blanket one-refresh reduction
would sacrifice that protection on many other groups.

## Reproduction

Start with the [joined scheduler](../PLANNER.md) and
[protected camera build](README.md). Use the same Android adapter.
The staging script verifies the baseline binary and source kit before
relinking just the camera arm. Collecting new data requires private
device coordination and fresh toolchain pins. Review existing evidence
offline with the last two commands.

```bash
python3 -B pace.py "$ADAPTER" "$WORK/join-arm" "$WORK/fold-arm" "$WORK/continued-arm" --ndk "$ANDROID_NDK_HOME"
python3 -B ../plan_score.py "$PACED_RUN" --trial continued | cmp - paced.json
python3 -B margins.py "$PACED_RUN" | cmp - margins.json
```

A [follow-up study](CLOCKS.md) checks whether an unavailable insert
can safely give its reserved tick back during acceleration.
