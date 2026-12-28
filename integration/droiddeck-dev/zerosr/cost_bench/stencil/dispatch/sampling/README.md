# Cleanup and color filter controls

The [timed breakdown](../camera/SCOPE.md) shows that the final warp
and cleanup account for much of a ×4 GPU interval. Stage markers
themselves incurred measurable overhead. These trials compare complete
intervals with the unmarked camera control. Every source tree, module,
submission pattern and input outside the indicated pass stays fixed.

## Box arithmetic

The existing cleanup collects doubtful pixels in a nine-by-nine
neighborhood. At high density it blends a five-by-five RGB average
into the current color. The [first comparison](box-modules.json)
changes when packed RGB10 words become floating-point colors.

* `duo` is the exact paired-camera tree.
* `open` spells out all 25 additions in their original row-major order.
* `rgb` shares decoded colors across the tile using the existing
  vote barrier. It needs a two-pixel halo on each side of the 16×16
  output. The density test retains the original four-pixel halo.
* `stream` combines predecoding with the explicit additions.

The [software comparison](box-negative.json) matched the original in
`open`. Both predecoded forms changed the same 1,095 pixels across
262 of 559 generated phase observations. Every changed channel moved
by at most one code. Although the formulas look equivalent, moving
decoding into scratch did not preserve the rendered bytes. Both
predecoded forms stop here.

| Inputs | Height | Observations | Changed | Changed pixels |
|---|---:|---:|---:|---:|
| Constructed | 720 | 105 | 66 | 119 |
| Recordings | 720 | 280 | 56 | 124 |
| Constructed | 1080 | 105 | 87 | 277 |
| RW1 and sequence controls | 1080 | 69 | 53 | 575 |

The [second comparison](loop-modules.json) retains `duo` and
`open` byte-for-byte and replaces both rejected forms. `fixed`
specializes the cleanup filter to the only setting the measured
host sends, the five-by-five box. The host assignment is checked
before compiling that trial. Non-specialized builds keep the original
dynamic selector. `both` also spells out the 25 additions.

## Final color filter

The [third comparison](shade-modules.json) preserves the integer-center
bilinear reuse and two-by-two clamp from the earlier control.

* `quad` replaces the three channel gathers with four explicit RGB
  texel reads. The gather lies halfway between centers in both
  dimensions. Clamp each coordinate separately to the image bounds.
* `axis` omits a pair of outer Catmull–Rom taps only when its
  fractional coordinate is exactly zero. The two corresponding weights
  are zero. Keep the order of all nonzero contributions, the
  denominator and the color clamp.
* `both` combines these changes. All four midpoint and phased
  modules, in both output formats, are built and verified.

## Software checks

Every active output route must match the historical control
fingerprints. A visible change in any channel blocks a speed claim,
including in packed storage and transfer-only mode. Each surviving
candidate must pass 559 full-height frames, 1,152 small-chart phase
observations across four routes, and 288 further observations on
odd-size charts with partial workgroups. The chart counts include
four passes, the last with an abandoned recording and retry. These
are software Vulkan correctness checks. Android timings and equality
checks are separate.

The [cleanup](loop-software.json) and [color](shade-software.json)
controls completed that entire set with exact checksums and zero
changed pixels for all alternatives.

## A740 cleanup result, 28 December 2026

The [cleanup packet](loop.sha256) stopped after its first cell,
System 720p. The [rejection receipt](loop-rejected.json) keeps all
1,680 records represented in the file checksums. It verifies the
reference images, comparison order, measurements and repeated
counters separately from the acceptance screen. Each of four passes
changed the same 100 pixels in 58 of 105 frames under `fixed`. The
largest channel change was one code. Independent specialization
therefore fails the exact-output criterion despite the software result.

Times are differences in microseconds per source pair. Warm uses the
middle two passes. The last column averages the four differences for
each source pair before taking their median. Negative means faster.

| Option | Warm | Faster | All four passes |
|---|---:|---:|---:|
| open | +1.90 | 46 / 106 | +2.71 |
| fixed, changed output | −9.95 | 81 / 106 | −9.47 |
| both | +0.26 | 51 / 106 | −0.33 |

Both exact alternatives failed the required warm median in this cell.
There was no reason to use additional comparison slots on either one.
The remaining driver and height combinations were not measured.

## A740 final color result, 28 December 2026

The [color packet](shade.sha256) completed all four driver and height
combinations. Every alternative matched the 1,680 generated images
from the paired-camera control. The [full results](shade-device.json)
include both program orders, each multiplier, the first pass and
the abandoned-recording retry. All of those medians got slower.
The [predefined selection](shade-selection.json) yields no candidate.

Times are paired differences in milliseconds per complete source
interval. The last three columns take the median of the four-pass
averages. Positive means slower.

| Driver and height | Quad warm | Axis warm | Both warm | Quad all | Axis all | Both all |
|---|---:|---:|---:|---:|---:|---:|
| System 720 | +0.0391 | +0.1819 | +0.2206 | +0.0387 | +0.1799 | +0.2215 |
| System 1080 | +0.0781 | +0.3854 | +0.4591 | +0.0888 | +0.3683 | +0.4761 |
| Turnip 720 | +0.0201 | +0.1311 | +0.1491 | +0.0212 | +0.1319 | +0.1542 |
| Turnip 1080 | +0.0514 | +0.2764 | +0.3176 | +0.0459 | +0.2794 | +0.3330 |

Keep the existing filter. No recorded phone comparison followed
either screen. The recordings were used only for software correctness.

## Reproduction

Use the [earlier replay prerequisites](../README.md#reproduction).
Set `JOINED` to the earlier joined source, `DD` to the pinned DroidDeck
tree, `SCENES` to the two synthetic inputs and `HOLD` to the [recording
and reconstruction inputs](../README.md#paired-holdout). Use absolute
paths, fresh scratch and llvmpipe with synchronization validation.
Run from this folder inside the shared CPU slot wrapper.

```bash
set -eo pipefail
python3 -B test_sampling.py
mkdir -p "$OUT/log"
for study in box loop shade; do
    modes=(audit real edge odd)
    if [[ $study == box ]]; then modes=(audit real); fi
    for mode in "${modes[@]}"; do
        work="$OUT/$study-$mode"
        python3 -B sampling_probe.py "$study" "$JOINED" "$DD" "$work" --mode "$mode"
        for h in 720 1080; do
            file="$OUT/log/$study-$mode-$h"
            if [[ $mode == edge || $mode == odd ]]; then
                routes=(GPU_DIRECT GPU_COMPAT GPU_PACKED GPU_TRANSFER)
                if [[ $mode == odd ]]; then routes=(GPU_DIRECT); fi
                for route in "${routes[@]}"; do
                    (cd "$SCENES" && env GPU_STRESS=1 "$route=1" "$work/replay/fg-$h" > "$file-$route.csv" 2> "$file-$route.err")
                done
            else
                data="$SCENES"
                if [[ $mode == real ]]; then data="$HOLD"; fi
                (cd "$data" && "$work/replay/fg-$h" > "$file.csv" 2> "$file.err")
            fi
        done
    done
done
python3 -B sampling_report.py box "$OUT/log" --host | cmp - box-negative.json
for study in loop shade; do
    python3 -B sampling_report.py "$study" "$OUT/log" --host | cmp - "$study-software.json"
    python3 -B sampling_probe.py "$study" "$JOINED" "$DD" "$OUT/$study-android" --ndk "$ANDROID_NDK_HOME"
done
python3 -B failed_cell.py loop "$LOOP_CAPTURE" | cmp - loop-rejected.json
python3 -B sampling_report.py shade "$SHADE_CAPTURE" | cmp - shade-device.json
```

Only the dedicated rejection reader accepts the already pinned failed
cell. The standard reader always requires a full packet with matching
pixels. The NDK check verifies every compiled and linked shader and
allows only an isolated GNU build ID change in the stripped programs.
