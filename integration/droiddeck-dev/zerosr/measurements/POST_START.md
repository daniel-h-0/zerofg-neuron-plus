# Cold startup with jitter assistance

On 28 December 2026 the Thor delivered its first **registered motion
source at 741 ms** in a 540p replay with background preparation. The
matching foreground control took 1,499 ms. The first picture itself
was slower, 377 ms against 230 ms. Preparing the motion shaders
competed with compiling the spatial filter. These are offscreen
experiments. The shipping defaults remain unchanged. A [follow-up](POST_BUDGET.md)
measures staggered compilation, ordinary history during a switch and
an explicit spatial shader loop hint.

The 615 MHz Adreno 740 ran Turnip 27.0.0-devel at 1920×1080 output.
All arms used a private application cache, disabled Mesa's disk cache,
and requested the shared layout. Each cold process began with an empty
cache. The 24 inputs cycle through the same four jitter phases, with
204 credited draws per source. These clips and timings cannot establish
game performance, display scanout or image quality on unseen content.

## Moving first-use work off the render thread

QB kept the first temporal draw at input 7 in all arms. With 540p
input the ordinary recording took 1,374.737 ms with the original
coarse shader, 437.075 ms with [strip1](POST_CACHE.md#a-smaller-coarse-search-loop)
and 8.624 ms with strip1 and three preparation jobs. Motion took
2,052.349 ms, 1,112.512 ms and 712.072 ms with the corresponding
five-job plan. The post resolve was still compiling at input 7. A
partial cache left stalls of 205.58 and 918.53 ms respectively.
The [strip1 tradeoff](POST_CACHE.md) still applies at 720p.

QD2 used the same strip1 shader throughout. For each requested family
the renderer started jobs on the first labelled input. Each job had a
separate pipeline cache. The current source could still be shown with
the ordinary spatial correction while jobs finished. The verifier and
the source history continued to run. This trial allowed at most 90
inputs or 1.5 s before ordinary foreground creation took over.

In the next table, **first** is the fence for input zero. **Entry** is
the first actual temporal draw, counting from zero. **Busy** runs from
that draw's input to its fence. **Elapsed** runs from input zero to
that same fence. Times are milliseconds. The last three columns give
temporal draws and registered motion sources completed in the first
second, then total motion sources across 192 inputs. These single runs
requested a 60 Hz cadence. Each input waited for the previous fence.

| Height | Request | Jobs | First | Entry | Busy | Elapsed | Temporal in 1 s | Motion in 1 s | Motion total |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 540 | ordinary | 0 | 230.438 | 7 | 441.510 | 773.482 | 15 | 0 | 0 |
| 540 | ordinary | 3 | 263.576 | 7 | 10.863 | 375.309 | 38 | 0 | 0 |
| 540 | motion | 0 | 230.257 | 7 | 1106.833 | 1438.360 | 0 | 0 | 181 |
| 540 | motion | 5 | 377.148 | 19 | 12.836 | 692.102 | 19 | 16 | 170 |
| 720 | ordinary | 0 | 233.573 | 7 | 443.362 | 778.095 | 14 | 0 | 0 |
| 720 | ordinary | 3 | 267.657 | 7 | 12.070 | 380.883 | 38 | 0 | 0 |
| 720 | motion | 0 | 234.713 | 7 | 1111.280 | 1447.258 | 0 | 0 | 181 |
| 720 | motion | 5 | 408.811 | 18 | 14.972 | 710.193 | 18 | 15 | 171 |

With background preparation every input after zero reached its fence in
under 16.667 ms. This includes the 540p partial-cache and warm restarts.
After a six-input seed with no temporal draw, the ordinary and motion
restarts first reached a temporal fence at 262.714 and 584.462 ms.
A further restart from each complete cache reached it at 131.070 and
132.334 ms. The motion runs gained coverage early in wall time but
lost 10–11 motion sources over the same 192 cold inputs.

The pixel controls used six separate unpaced 24-frame replays.
The two ordinary and motion controls entering at 7 matched the
previous display digests. A deterministic delay to 11 gave a new
digest in each mode. At that same entry the worker and foreground
versions matched byte for byte. These comparisons isolate worker
parity at a fixed start. They do not prove pixel equivalence when
the number of spatial frames changes.

## Why the initial check failed

The first QD run stopped on its fifth launch. A previous 720p check
had expected the detector's first PASS on frame 55. The new ordinary
control passed on 57. Its recorded interval from input 7 to 8 was
443,767 µs. The lock count at 55 was still 49, with zero rotation
and a zero phase vote.

The independent [CPU replay](evidence/turnip/post-start-probe.c)
reads the same central 240×135 crops and uses the renderer's admission
and verification code. A gap under 500 ms leaves the first complete
source ring at input 7. At 500 ms or more the ring restarts on input 8
and fills at 15. The non-overlapping five-source probe windows see
different content. The 720p clip passes after ten windows starting at
7, or eight starting at 15. The 540p clip stays undecided. All ten
replays approved 185 inputs. The first 500 ms gap affects admission to
the probe, even where the labelled accumulator remains eligible.

QD2 repeated all 20 processes using the original QD binary and input
manifest. It checked the exact expected verdict from the measured
input gap and rejected ambiguous microsecond rounding at the boundary.
The per-input lock, correction count, phase, rotation, device clock,
worker handoff and readback checks remained independent. All 2,460
inputs passed. The first attempt stays separate from the results.

## Starting after the first successful submission

QF kept preparation out of the first picture. A matching submission
of a new labelled spatial draw enabled one attempt. On input 1 the
renderer started two or three jobs for the requested mode. After
verification the first eligible draw with **all** jobs complete merged
their private caches together. A failed or stale job, cancellation,
or expiry of the 90-input or 1.5 s limit restored foreground creation.
Changing back could not revive a cancelled attempt.

The table uses the same clocks as QD2. **Over** counts busy intervals
of at least 16.667 ms after the first picture, including entry.

| Height | Request | Jobs | First | Entry | Busy | Elapsed | Temporal in 1 s | Motion in 1 s | Motion total | Over |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 540 | ordinary | 0 | 230.444 | 7 | 437.281 | 768.604 | 15 | 0 | 0 | 1 |
| 540 | ordinary | 3 | 231.356 | 16 | 10.421 | 493.885 | 31 | 0 | 0 | 0 |
| 540 | ordinary | 2 | 233.332 | 21 | 11.427 | 581.165 | 26 | 0 | 0 | 0 |
| 540 | motion | 0 | 231.035 | 7 | 1109.871 | 1441.808 | 0 | 0 | 181 | 1 |
| 540 | motion | 3 | 232.959 | 43 | 13.325 | 950.487 | 4 | 1 | 146 | 0 |
| 540 | motion | 2 | 230.655 | 52 | 15.153 | 1101.215 | 0 | 0 | 137 | 0 |
| 720 | ordinary | 0 | 234.440 | 7 | 439.097 | 775.398 | 14 | 0 | 0 | 1 |
| 720 | ordinary | 3 | 233.949 | 16 | 12.255 | 498.118 | 31 | 0 | 0 | 0 |
| 720 | ordinary | 2 | 232.458 | 21 | 12.615 | 580.667 | 26 | 0 | 0 | 0 |
| 720 | motion | 0 | 233.054 | 7 | 1106.346 | 1440.963 | 0 | 0 | 181 | 1 |
| 720 | motion | 3 | 232.894 | 45 | 16.949 | 1004.408 | 0 | 0 | 144 | 1 |
| 720 | motion | 2 | 234.092 | 52 | 14.706 | 1104.559 | 0 | 0 | 137 | 1 |

The three-job plan kept first pictures within 2 ms of their respective
controls. The first registered motion fences took 997.612 ms at 540p and
1,049.494 ms at 720p, against 1,503.699 and 1,503.247 ms. Three jobs
gave more registered sources than two, with fewer than QD2. At 720p the
three-job entry reached 16.949 ms and a later two-job draw on input 97
reached 18.571 ms. The first temporal fences after partial and complete
cache loads were 279.005 and 132.475 ms for ordinary, 766.716 and
131.920 ms for motion. These are individual runs on the same short clip.

The 24 launches covered 3,228 inputs. All 144 readbacks matched the
corresponding QD2 controls at the same entry. For the forced entry at
11 the worker always cancelled and merged nothing. This control checks
rendering after cancellation. It cannot price a successful merge.

The private trace published a draw only for its submitted command.
The ordinary S3–S5 counters still describe recordings. Native tests
of the callbacks covered abandoned, mismatched and duplicate commands,
unbound draws, repeated mode changes, incomplete jobs and merge failure.
All passed with and without address and undefined behavior sanitizers.

Three CPU Vulkan attempts on partial caches exceeded the software
replay's five-second wait. Both modes passed with a finite 60-second
wait in the host copy. The original failed log digests are recorded
below. The device still used its original five-second wait in every arm.

## Rechecking the evidence

The [records](evidence/turnip/post-start.json) pin the shaders, inputs,
programs, host validation, individual traces and audits. Input and
display bytes remain private. Recompute the tables from the workspace
root with the following command.

```sh
python3 -B -m unittest discover -s integration/droiddeck-dev/zerosr/tests/quality -p test_zerosr_post_start_evidence.py
```

With the matching clips and labels in `$KIT`, run the probe from the
ZeroSR directory. Its columns are input height, interval in ns, index of
the first probe source after the last reset, first PASS (−1 if absent)
and approved count.

```sh
tmp=$(mktemp -d)
cc -std=gnu11 -O1 -I compositor -I layer measurements/evidence/turnip/post-start-probe.c -lm -o "$tmp/probe"
for height in 540 720
do
    "$tmp/probe" "$height" "$KIT/$height.rgba" "$KIT/l192"
done
```
