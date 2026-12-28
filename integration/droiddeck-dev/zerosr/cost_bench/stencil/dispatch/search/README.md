# Reusing samples in the eight-lane motion search

The control is the [paired camera trial](../camera/README.md) called
`duo`. These private tests change only the eight-lane patch shader.
The four-way comparison keeps the other patch implementations and
the ordinary driver selection rules.

* `ring` fills the eight center values of one lane's 4×2 block before
  computing gradients. A neighbor inside that block reuses a center.
  Each lane still fetches 12 values around the perimeter. This brings
  the logical count of source fetches from 40 to 20, including edge
  clamps. Actual driver cost depends on indexing and register use.
* `first` keeps the weighted sum and weighted squared sum of the first
  residuals. Those eight samples use the unmodified starting motion
  even if the update is rejected. Use those same two moments in the
  final comparison and sample only the updated motion. Preserve the
  summation order and subgroup reduction. With zero iterations the
  answer always equals the initial motion, so bypass the comparison.
* `both` applies the second edit on top of the first. All other
  modules match `duo`.

## Software checks

On the host only, copy the complete patch vector buffer after both
directions on every pyramid level. Compare each vector's two words
before the next level overwrites that buffer. Check the final RGBA
bytes separately, including a fourth pass with an abandoned command
buffer and retry on the two small charts. The [software receipt](strike-software.json)
records the order and reference checksums. It verifies each pass and
all earlier image fingerprints independently. Neither the extra
barriers nor the transfer into diagnostic memory enter the Android
programs.

| Workload | Input pairs including repeats | Output phases | Compared vectors |
| --- | ---: | ---: | ---: |
| Synthetic 720p and 1080p | 106 | 210 | 756,734 |
| 20 retained recordings at 720p | 160 | 280 | 1,468,160 |
| RW1 and sequence controls at 1080p | 45 | 69 | 229,590 |
| Small charts, direct, packed and transfer | 432 | 864 | 89,856 |
| Small charts, explicit Compat | 144 | 288 | 29,952 |

Each trial matched the control on all 2,574,292 vectors and 1,711
phases. The Compat row exercised the unchanged fallback, which has
a zero shader replacement mask. The changed path accounts for
2,544,340 vector comparisons and 1,423 output phases per trial.
These are llvmpipe checks. Driver-specific arithmetic and frame
cost require separate Android verification.

## Reproduction

Follow the [dispatch setup](../README.md) for the frozen joined tree,
DroidDeck source, software Vulkan and CPU allocation. Use the
[holdout](../README.md#paired-holdout) folder containing
`first-nine.gz` and the 1080p RW1 packet as `$HOLD`. Use the
camera study's synthetic inputs as `$SCENES`. Run from this directory
using fresh build folders and absolute paths.

```bash
python3 -B test_strike.py
mkdir -p "$OUT/log"
for kind in audit real edge; do
    program="$OUT/$kind"
    python3 -B strike_probe.py "$JOINED" "$DD" "$program" --mode "$kind" || exit 1
    for h in 720 1080; do
        file="$OUT/log/strike-$kind-$h"
        if [[ $kind == edge ]]; then
            for route in GPU_DIRECT GPU_COMPAT GPU_PACKED GPU_TRANSFER; do
                (cd "$SCENES" && env GPU_STRESS=1 "$route=1" "$program/replay/fg-$h" > "$file-$route.csv" 2> "$file-$route.err") || exit 1
            done
        else
            data="$SCENES"
            if [[ $kind == real ]]; then data="$HOLD"; fi
            (cd "$data" && "$program/replay/fg-$h" > "$file.csv" 2> "$file.err") || exit 1
        fi
    done
done
python3 -B strike_report.py "$OUT/log" --host | cmp - strike-software.json
python3 -B strike_probe.py "$JOINED" "$DD" "$OUT/android" --ndk "$ANDROID_NDK_HOME"
python3 -B strike_report.py "$STRIKE_CAPTURE"
```

The Android build validates every linked shader and the stripped
programs against [the private packet](strike.sha256). It reports
the actual hashes and accepts only the documented GNU build ID
variation. The device timing comparison uses the uninstrumented
synthetic workloads and identical scene files as the camera study.

## Device decision, 28 December 2026

Keep the existing eight-lane search. The [device comparison](strike-device.json)
matched all 105 phase fingerprints on every arm in all four rounds,
at both sizes on both drivers. All three changes raised the median
paired GPU time on System. Each one lost all 106 warm comparisons at
720p on System. On Turnip some medians improved, but all six Turnip
cells were slower when the original ran first.

| Variant | System 720 | System 1080 | Turnip 720 | Turnip 1080 | Faster warm | Faster all four |
|---|---:|---:|---:|---:|---:|---:|
| Ring | +53.46 | +32.16 | −1.61 | +1.90 | 127 / 424 | 63 / 212 |
| First | +48.52 | +7.68 | −5.57 | −1.75 | 167 / 424 | 86 / 212 |
| Both | +65.99 | +22.47 | −6.51 | −1.17 | 139 / 424 | 79 / 212 |

The first four columns give the median warm difference in microseconds
per source pair. Each all-four vote averages the signed differences
at all four positions before determining the winner. System losses
persisted in all six all-four medians. Fewer logical taps alone did
not yield a faster motion search. Keep the same software checks for
future compilers and avoid paying for an extra production module.

```bash
python3 -B strike_report.py "$SAVED_DEVICE_RESULTS" | cmp - strike-device.json
```
