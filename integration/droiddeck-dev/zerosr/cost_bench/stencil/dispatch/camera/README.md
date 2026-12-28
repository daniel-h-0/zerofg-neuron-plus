# Camera overlap and paired shifts

The GPU's camera estimate scans 625 translations of the coarsest luma
images. Each translation needs support from at least half the picture.
The weighted support of a pixel is one minus its nonnegative HUD hold
weight. The number of overlapping pixels is therefore an upper bound
on the total support. Keep the original rule, including a tie at exactly
half. This check uses no game inputs beyond the two images and the
existing overlay state.

## Exact changes under test

All three camera modules use the same [integer-center control](../README.md#paired-holdout).
They retain the original CPU dispatch size, scratch offsets, tie breaker
and fresh-pair competitor check. The latter must see an explicit zero
for every ineligible shift. Leaving a prior score there can affect cut
handling even when the best translation is unchanged.

* `limit` returns uniformly before the first barrier when
  `2 × max(0, w − |dx|) × max(0, h − |dy|) < w × h`. For the supported
  pictures, even the loose bound of 16,384 × 24 coarsest pixels is
  within exact integer range in a float. Each partial sum is bounded
  by the corresponding exactly representable integer count.
* `rows` adds a shorter loop over vertically overlapping rows. It rounds
  the first linear index down to a multiple of 64, skips earlier lanes
  and preserves each pixel's original lane and accumulation order.
* `duo` gives each active workgroup up to two adjacent horizontal shifts.
  A source luma sample and its HUD check serve both. Each has its own
  interval test, sum and reduction. There are 13 active groups per row
  of offsets before the overlap test. The last has a single shift. The
  other 300 groups in the original dispatch exit uniformly. A change
  to dispatch dimensions would require a separate CPU-side contract.

For the tested sizes, ceiling division by two stops at 40×23 for 720p
and 30×17 for 1080p. The bound rules out 162 and 328 of 625 shifts
respectively, saving 64,508 of 353,636 and 58,964 of 159,786 overlapping
pixel visits. This calculation excludes any sharing within a group.

## Verification

The software-only readback checks the winning packed word at every cut
decision. For a fresh pair it also copies all 625 scores before the tile
list reuses the memory. The copy must match across all four engines.
It checks each encoded shift index, the maximum and every shift that
must have zero support. Each trial matched the reference on 106 winners
and 53,750 individual fresh-pair scores. No copy or extra barrier enters
the timing builds.

Each alternative also matched all 210 generated phases from the
[constructed pairs](../../README.md) and 1,152 additional phases from
the 66×80 and 97×67 charts. The charts exercise direct output, Compat,
packed and transfer. The last pass retries after discarding an unsubmitted
recording. `lens_report.py` checks the historical software output hashes
after independently validating the actual four labels and run order.

## Paired Android benchmark

Each alternative matched all 1,680 generated phases over two drivers,
two heights and four passes. Count the GPU work once for each source pair,
including every generated phase. The table gives the median difference
in milliseconds from the unchanged `whole` engine across the two middle
passes, followed by the median after averaging all four differences
within each pair. A negative value is faster.

| Driver and size | Limit warm | Rows warm | Duo warm | Limit all | Rows all | Duo all |
|---|---:|---:|---:|---:|---:|---:|
| System 720 | −0.0142 | −0.0221 | −0.0334 | −0.0118 | −0.0205 | −0.0317 |
| System 1080 | −0.0109 | −0.0152 | −0.0257 | −0.0135 | −0.0135 | −0.0241 |
| Turnip 720 | −0.0122 | −0.0180 | −0.0304 | −0.0122 | −0.0155 | −0.0291 |
| Turnip 1080 | −0.0173 | −0.0149 | −0.0151 | −0.0175 | −0.0166 | −0.0139 |

`limit`, `rows` and `duo` won 344, 353 and 378 of 424 warm comparisons
respectively. The corresponding four-pass counts were 199, 198 and
210 of 212. `rows` lost 0.007 ms on System 1080p with the control first.
`duo` saved time on both orders, the first and retry passes and all three
factor medians in every cell. Its warm median gain was smaller than
`limit` on Turnip 1080p. This qualifies `duo` for an independent real
and reconstructed input trial. These measurements cover GPU processing
of a pair, with uploads and readback outside the timed region.

The [separate holdout](SCOPE.md) repeats the comparison with 20 real
recordings and RW1 endpoints and measures the overhead of timing
individual stages.

## Reproduction

Use the [earlier replay setup](../README.md) for the joined source,
Vulkan environment, private fixtures and CPU allowance. Start in this
folder with an isolated work directory. The NDK rebuild checks the
stripped binaries, accepting only a changed linker build ID.

```bash
set -eo pipefail
python3 -B lens_probe.py "$WORK/joined" "$DD" "$WORK/lens"
python3 -B lens_probe.py "$WORK/joined" "$DD" "$WORK/lens-edge" --edge
python3 -B lens_probe.py "$WORK/joined" "$DD" "$WORK/lens-arm" --ndk "$ANDROID_NDK_HOME"
log="$WORK/lens-logs"
mkdir "$log"
(
    cd "$WORK/scenes"
    for h in 720 1080; do
        "$WORK/lens/replay/fg-$h" > "$log/lens-audit-$h.csv" 2> "$log/lens-audit-$h.err"
        for mode in GPU_DIRECT GPU_COMPAT GPU_PACKED GPU_TRANSFER; do
            path="$log/lens-edge-$h-$mode"
            env "$mode=1" GPU_STRESS=1 "$WORK/lens-edge/replay/fg-$h" > "$path.csv" 2> "$path.err"
        done
    done
)
python3 -B lens_report.py "$log" --host | cmp - lens-software.json
# With the retained device logs in LENS_RESULTS
python3 -B lens_report.py "$LENS_RESULTS" | cmp - lens-results.json
python3 -B test_lens.py
```
