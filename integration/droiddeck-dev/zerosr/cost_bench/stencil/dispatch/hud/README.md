# Reading screen-overlay weights once

These private trials target the Auto pass that renders the middle
picture and the cleanup pass that revisits uncertain regions. Both
look up the same fixed screen-overlay weight at a pixel. Each lookup
interpolates four cells in the overlay grid. The earlier integer-center
control is called `whole`. The experiment changes neither the fitted
rule nor when a pair updates the cells.

* `stamp` reserves the high bit of the internal packed word only when
  final has already observed a bilinear overlay weight of exactly zero.
  Cleanup then omits a second read. The low 30 bits are RGB10 and bit
  30 carries doubt. The vote extraction masks off the high bit. Every
  nonzero weight follows the original path, including values below the
  rule's 1/1024 threshold. This change depends on both final and cleanup
  using the same overlay grid and on that grid remaining immutable
  between passes.
* `cache` stages the overlay cells for a listed 16×16 cleanup tile in
  shared memory and uses the existing group barrier before reading them.
  At unit scale, cell positions within one axis of the group range from
  −0.375 through 3.375 relative to the group's first cell. Both bilinear
  neighbors are among six cells, including the one on either side. The
  first 36 invocations each load one clamped value. Partial tiles clamp
  both the image positions and cell indices.
* `twin` adds a similar prefetch to the 8×8 final group. Four cells per
  axis suffice. This variant adds a barrier before any lane can exit
  the group. Both prefetch variants use the original reads outside unit
  scale and bypass lookup as before when screen-overlay blending is off.

The new high bit belongs only to the frozen internal scratch format.
Neither the bits nor the fixed tile dimensions are portable to other
shader combinations without rechecking the readers. In particular,
do not apply the 16×16 indexing to an 8×8 cleanup build.

## Controls

The [earlier holdout](../README.md#paired-holdout) defines the input
files, software Vulkan environment and exact joined tree. Use the
first nine frames from every one of the 20 recordings at 720p. Use the
three RW1 synthetic foreground scenes at 1080p, plus unknown and
discontinuous sequence tests. All three factors exercise Auto. Two
small charts use direct Auto, explicit Compat, packed and forced
transfer. They include partial tiles and a discarded recording before
retry. Compare complete RGBA bytes for every phase. Verify the
previously pinned ordinary checksums independently of the new trial.
The host receipt also checks the earlier two-arm digest in its original
field order, after verifying the actual four-arm schedule.

The 24 entries in `badge-modules.json` represent 18 unique modules.
`cache` retains the four ordinary final modules. `twin` shares both
cleanup modules with `cache`. `stamp` changes all six. None of the
controls changes the library's CPU code or the presentation path.

Each trial matched the control on 1,501 software phases. Those include
280 real phases, 69 from the reconstructed scenes and sequence controls,
and 1,152 from the eight small-chart runs. This checks image identity.
Use hardware timestamps to judge cost.

## Android results

All three trials preserved every byte of 2,792 generated images each.
The 20 real sequences at 720p contribute 160 source pairs per pass
per driver. The 1080p RW1 and sequence controls contribute 45. Measure
the entire GPU work for a pair once, including all generated phases.
The warm columns give median paired differences for the middle two
passes in milliseconds. The last three columns give the median after
averaging the four differences per pair, including first use and retry.

| Driver and size | Stamp warm | Cache warm | Twin warm | Stamp all | Cache all | Twin all |
|---|---:|---:|---:|---:|---:|---:|
| System 720 | +0.010 | +0.016 | +0.089 | +0.010 | +0.013 | +0.096 |
| System 1080 | +0.024 | +0.097 | +0.226 | +0.021 | +0.098 | +0.225 |
| Turnip 720 | +0.007 | +0.008 | +0.110 | +0.006 | +0.004 | +0.111 |
| Turnip 1080 | +0.010 | +0.051 | +0.224 | +0.010 | +0.051 | +0.216 |

`stamp`, `cache` and `twin` saved time on 226, 195 and 0 of 820 warm
pairs respectively, and on 58, 63 and 0 of 410 four-pass averages.
The first and retry medians were also slower on every cell. Only
`cache` on Turnip 720p got faster in one warm order, by 0.003 ms
when the variant ran first. In the other order it added 0.014 ms.
Three of those 20 clips had faster medians. No factor median favored
a change on either driver. Keep all three out of the product. The
full measurements by scene, order and factor are in `badge-results.json`.

## Reproduction

Start here with the paths, environment and slot allowance of the earlier
holdout. Keep the raw images and work directory outside the checkout.
These commands perform no device work. The NDK check accepts only a
changed linker build ID in the otherwise identical stripped programs.

```bash
set -eo pipefail
python3 -B badge_probe.py "$WORK/joined" "$DD" "$WORK/badge"
python3 -B badge_probe.py "$WORK/joined" "$DD" "$WORK/badge-edge" --edge
python3 -B badge_probe.py "$WORK/joined" "$DD" "$WORK/badge-arm" --ndk "$ANDROID_NDK_HOME"
log="$WORK/badge-logs"
mkdir "$log"
(
    cd "$HOLDOUT"
    for h in 720 1080; do
        "$WORK/badge/replay/fg-$h" > "$log/badge-host-$h.csv" 2> "$log/badge-host-$h.err"
        for mode in GPU_DIRECT GPU_COMPAT GPU_PACKED GPU_TRANSFER; do
            path="$log/badge-edge-$h-$mode"
            env "$mode=1" GPU_STRESS=1 "$WORK/badge-edge/replay/fg-$h" > "$path.csv" 2> "$path.err"
        done
    done
)
python3 -B badge_report.py "$log" --host | cmp - badge-software.json
# With the retained Android packet logs in BADGE_RESULTS
python3 -B badge_report.py "$BADGE_RESULTS" | cmp - badge-results.json
python3 -B test_badge.py
```
