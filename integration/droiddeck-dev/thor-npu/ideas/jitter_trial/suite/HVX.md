# Neuron+ worker timings

The paired 1080p worker spent **0.28 ms less per call** with two changes
to motion estimation. In four paced replays the mean time inside the frame
generation service fell from 8.644 to 8.364 ms. The median through output
readback stayed near 21.9 ms with two frames in flight. These measurements
establish a saving inside the service. Display pacing and power consumption
need separate measurements in a game.

## Changes

* **Layer votes.** Each tile selects between the original motion estimate
  and a corrected one. The worker updates the old plan in place after its
  last read. This removes seven calls to `memcpy` from the compiled
  `Plans::finalize` path while preserving stationary, second-layer and
  screened-tile decisions.
* **Camera search.** Adjacent candidates now share vector loads. Each half
  row accumulates six differences capped at 32, so the largest byte sum is
  192. The worker widens before adding the halves. A minimum over cost and
  horizontal position keeps the scalar search's first winner on ties.
  Separating the inner range from the wider search preserves both results.

Neither change affects profile selection, the SR model or the treatment of
late results. Both run on Hexagon.

## Isolated replay

The [timing records](evidence/turnip/hvx.json) cover an AYN Thor, Hexagon
v73, Turnip 1.7.0, four Neuron+ workers in mode 70 and the 4 MiB symmetric
HTP graph. The replay submitted 1280×720 F1 frames at 60 Hz and requested
one midpoint at 1920×1080. `npu60j` adds a synthetic jitter sequence.
Both profiles used the current source with an early SR submission.

The trace build recorded 32 warm-up inputs, then 96 measured pairs over a
32-frame loop or 92 pairs without wrapping over 128 inputs. Each row below
shows the range of four run medians across the two profiles and two repeats.
A positive value is time saved against the matching control at the same
input position, in microseconds.

| Change | Input | Timed work | Median saved | Faster pairs |
| --- | --- | --- | ---: | ---: |
| Layer votes | Continuous, 128 inputs | Planning | 283–290 | 368/368 |
| Layer votes | Within the short loop | Planning | 279–284 | 372/372 |
| Camera search | Loop boundary | Search | 452–475 | 12/12 |
| Both | Within the short loop | Service | 304–314 | 367/372 |
| Both | Loop boundary | Service | 680–759 | 12/12 |

Replaying frame 0 after frame 31 creates a large artificial jump. The three
such jumps per run exercise the wider search. The camera change alone saved
3–5 µs in the four ordinary search medians. The short-loop runs tested
control, camera, votes and the reverse order. The two combined runs followed
later. Only the vote change got a separate continuous-input comparison.

Search includes motion search, separation and tracking after preparation.
Planning sums the non-drawing band tasks, including copies and refinement.
Both use the DSP's 19.2 MHz counter. Service time surrounds the resident RPC
in the owner process and excludes the local socket and GPU readback.
`owner_median` covers ordinary pairs. The `ordinary` and `wrap` arrays
follow `timing_columns`. The measured indices of skipped SR corrections
are in `misses`. A missed correction stayed absent. All applied corrections
matched their displayed source. There were no history losses or forced
drains. The combined worker applied 373/384 corrections against 372/384
for the control in the short-loop trace.

## Output checks

A second replay without the stage probes used the Vulkan timeline path
with `-EarlyFold -SameSource -AsyncSource -Sequence` on `npu60`. Run order
was control, both, both, control. Each run applied 93/96 measured corrections
and 123/128 including warm-up. The service means above include all 127
calls per run. The first input seeds history. Dividing the service totals
by the 254 calls per configuration gives the comparison.

The trace retained one real frame and one midpoint per run at source 15.
The timeline test retained 12 of each per run at sources 12 through 23.
The hashes matched across workers for each case. These are samples from
the warm-up window. Pixel comparisons cover only those samples.

The source tree includes the focused vote and tie checks in
`adaptive/check.cpp` and `adaptive/test.cpp`.
`native_tests/hvx_test.py` checks the archived counts and timings offline.
The input digests cover the replay manifests with the worker removed. The
record contains no game footage, device paths or worker binaries.

The worker hashes identify the binaries used in the tests. Six recompiles
with Hexagon Tools 19.0.04 produced six distinct objects from identical
preprocessed source. A new build needs its own binary hash and checks.

## Camera and coarse search

A [second set of replays](evidence/turnip/hvx-search.json) tested two more
changes on the same device, clip, driver and model. The control here
includes both changes above. Compare each worker to its control within
this set. The baseline service time changed between sessions.

* **Camera fit.** A rejected axial fit can lead to a second sweep of the
  same coarse motion field. The solver keeps the first sweep's outcome
  for the duration of one fit, including a negative result. Subsequent
  fits work on their own copies of the initial coefficients.
* **Coarse motion.** In mode 19 and later, the wide search visits 421
  candidates across 17 vertical offsets. For each row and direction the
  worker loads two 128-byte vectors, then aligns them for each horizontal
  offset. A constant table holds the offsets, motion penalty and original
  candidate index. The least index still wins ties. The narrow search
  keeps its original loop.

### Continuous inputs

Each comparison used 128 inputs without a wrap and measured 92 pairs
after warm-up. The first four runs in each profile tested the control,
sweep, sweep and control. The next four tested sweep, both, both and
sweep. The table gives the range of four medians for matched input
positions across both profiles. All six missed SR corrections are
included in the timing results.

| Change | Search saved, µs | Service saved, µs | Faster service | Applied SR, control → candidate |
| --- | ---: | ---: | ---: | ---: |
| Camera sweep | 58–72 | 37–56 | 318/368 | 368 → 368 |
| Coarse search after sweep | 136–143 | 123–171 | 360/368 | 362 → 368 |
| Both across the two sets | 199–205 | 159–187 | 364/368 | 368 → 368 |

The JSON uses zero-based run indices within each profile. `vote_turn`
identifies the starting worker, `sweep` adds camera reuse and `coarse`
includes both changes. The last row compares the first set's controls
to the second set's combined runs. It reuses measurements from the two
rows above. Planning took 10–19 µs longer in those comparisons, already
included in service time.

The second set's first sweep run missed five corrections with synthetic
jitter. Its last sweep run missed one without jitter. The worker published
those six results 6.64–9.21 ms from the start of the input, after the
6.2 ms deadline. Each affected frame used no neural correction. All
applied corrections matched their source.

### Timeline replay

The independent timeline replay used 32 inputs and 96 measured pairs per
run. It first ran the control, sweep, both and control. Two additional
runs tested both followed by control.

| Worker | Runs | Mean service per call, ms | Applied SR |
| --- | ---: | ---: | ---: |
| Control | 3 | 8.243 | 279/288 |
| Camera sweep | 1 | 8.197 | 93/96 |
| Both | 2 | 8.070 | 188/192 |

The first combined run applied 95/96 corrections. The second applied
93/96, matching its control. The timing improvement repeated. The gain
in correction coverage did not. Median time through readback ranged
from 21.89 to 22.06 ms across the six runs.

Saved real-frame and midpoint hashes matched across every worker for
each profile in both tests. The sampling windows and timing definitions
are unchanged. `adaptive/check_view.cpp` checks the fit retry and
`adaptive/test.cpp` compares wide motion fields with saturated inputs
and asymmetric row padding.
