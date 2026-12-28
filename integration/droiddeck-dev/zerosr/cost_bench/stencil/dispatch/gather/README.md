# Sharing unwarped camera-guide samples

The control is [Duo](../camera/README.md). The experiment changes
the four final shaders. It leaves motion search, the choice of
corner weights, warped samples and all cleanup stages alone.

* `late` fetches the original unfiltered RGB endpoints inside the
  placement test. The overlay blend reuses those values when present.
  Otherwise it checks its weight before reading both endpoints. Keep
  the bilinear reads for the motion guide.
* `tile` shares the center flow and guide over each 8×8 workgroup.
  The direct path has 64 pixels, two directions and three gathers per
  direction, or 384 gathers. At flow scale 4 the group touches four
  center cells. With four representative positions per cell and both
  directions it uses 96 gathers. Scale 8 needs one cell and 24 gathers.
  Both sizes reserve 1,536 bytes of shared storage. The group barrier
  uses a workgroup-uniform condition and precedes every bounds return.
  Other scales keep the existing center lookup.
* `pair` combines the two changes.

## Negative control

The [first attempt](integer.patch) assigned integer texel addresses
before fetching the flow data. It applied at scales 2 and 4. The
small 66×80 charts passed. Their 97×67 counterparts exposed changes,
and the trial failed on all 280 retained phases at 720p and 102
of the 105 synthetic phases at 720p. Scale 8 at 1080p bypassed
this path. Including repetitions, the [rejected receipt](integer-negative.json)
records 1,726,385 changed output pixels over 438 phases. This count
includes packed data, where a byte difference cannot be interpreted
as an RGB error level. The independent `late` variant still matched
the reference, and both variants using integer fetches agreed with
each other. Leave that path out of production.

An aligned lookup is particularly sensitive to rounding. For example,
for coordinate 26, scale 2 and width 49, converting 13.5/49 to
binary32, multiplying by 49 in binary32, subtracting 0.5 and taking
the floor can produce 12. Choosing texel 13 in advance loses this
possibility. This demonstrates the numerical hazard without assuming
that a particular driver rounds all of its gathers the same way.

The [grouped alternative](grouped.patch) preserves the original
normalized coordinate for each aligned axis. Fractions from 1/8
through 7/8 use the footprint of the middle position. The interpolation
weights and guide values still use each pixel's own position. This
keeps both integer axes, either one or neither, giving four possible
gather positions per cell. At the edge, the sampler continues to clamp
its neighbors. This optimization is specific to the 8×8 workgroup,
the two power-of-two scales and the selected guide format.

## Software checks

The [grouped replay](grouped-software.json) matched all 1,999
generated phases per trial under llvmpipe and synchronization
validation. Its 1,711 core cases are the [patch study](../search/README.md)
inputs, including original recordings, RW1 and discontinuous or
unknown sequences. The two small charts bypass sharing at scale 2.
Two additional padded workgroup controls at 811×173 and 1609×137
exercise scales 4 and 8 with partial workgroups and abandoned
recordings. Together they add 288 phase observations per trial.
These checks establish output equality on this software device.
Hardware timing and output checks remain separate.

## Reproduction

Use the [dispatch setup](../README.md) for the frozen joined source,
DroidDeck source, llvmpipe and synchronization validation. The
[holdout](../README.md#paired-holdout) folder `$HOLD` contains
`first-nine.gz` and the matching 1080p packet. Use the camera study's
two synthetic inputs as `$SCENES`. Run from this folder through the
host CPU slot wrapper with fresh output folders and absolute paths.

```bash
python3 -B test_gather.py
mkdir -p "$OUT/log"
for trial in tile safe; do
    flags=()
    modes=(audit real edge odd)
    if [[ $trial == tile ]]; then flags=(--integer); modes=(audit real edge); fi
    for mode in "${modes[@]}"; do
        work="$OUT/$trial-$mode"
        python3 -B gather_probe.py "$JOINED" "$DD" "$work" --mode "$mode" "${flags[@]}" || exit 1
        for h in 720 1080; do
            file="$OUT/log/$trial-$mode-$h"
            if [[ $mode == edge || $mode == odd ]]; then
                routes=(GPU_DIRECT GPU_COMPAT GPU_PACKED GPU_TRANSFER)
                if [[ $mode == odd ]]; then routes=(GPU_DIRECT); fi
                for route in "${routes[@]}"; do
                    (cd "$SCENES" && env GPU_STRESS=1 "$route=1" "$work/replay/fg-$h" > "$file-$route.csv" 2> "$file-$route.err") || exit 1
                done
            else
                data="$SCENES"
                if [[ $mode == real ]]; then data="$HOLD"; fi
                (cd "$data" && "$work/replay/fg-$h" > "$file.csv" 2> "$file.err") || exit 1
            fi
        done
    done
done
python3 -B gather_report.py "$OUT/log" --host --integer | cmp - integer-negative.json
python3 -B gather_report.py "$OUT/log" --host | cmp - grouped-software.json
python3 -B gather_probe.py "$JOINED" "$DD" "$OUT/android" --ndk "$ANDROID_NDK_HOME"
python3 -B gather_report.py "$GATHER_CAPTURE"
```

Only the grouped variants enter [the private Android packet](gather.sha256).
The rebuild verifies both stripped programs. It reports the actual
hashes and allows only the documented GNU build ID difference.

## A740 timing, 28 December 2026

Reject all three changes. [All four rounds](grouped-device.json)
preserved the original image checksums on both drivers and sizes.
Every variant had a slower warm median and a slower four-round
median in all four cells. Both comparison orders showed the loss.

| Variant | System 720 | System 1080 | Turnip 720 | Turnip 1080 | Faster warm | Faster all four |
|---|---:|---:|---:|---:|---:|---:|
| Late | +29.48 | +75.91 | +65.70 | +159.12 | 48 / 424 | 16 / 212 |
| Tile | +326.75 | +732.97 | +339.48 | +727.24 | 1 / 424 | 0 / 212 |
| Pair | +377.11 | +847.73 | +436.15 | +968.75 | 0 / 424 | 0 / 212 |

The first four columns show the median difference in warm microseconds
per complete source interval. The last column counts intervals that
improved on average over all four timed rounds. The single-factor
System 720p ×2 median for Late improved by 5.70 µs. The ×3 and ×4
medians lost 48.54 and 46.43 µs. Keep the original center lookups
and early reads for the measured drivers.

```bash
python3 -B gather_report.py "$SAVED_DEVICE_RESULTS" | cmp - grouped-device.json
```
