# Camera holdout and GPU timing overhead

Use the same 20 real 720p recordings and three reconstructed 1080p
scenes as the [earlier paired holdout](../README.md#paired-holdout).
The 1080p cases include unknown and discontinuous input sequences.
Each factor runs against the same input frames and known output
checksums. This holdout pairs the two [camera shaders](README.md)
using the original control and the strongest candidate from the
constructed scenes.

## How to interpret the four arms

* `whole` and `duo` measure the entire pair, with one timestamp before
  interpolation and one after. Use these for the decision about the
  paired-shift candidate.
* `trace` and `clock` use respectively the same Whole and Duo modules.
  They also take a timestamp at every existing profiler site. Each span
  starts at the preceding timestamp and ends after a compute dispatch.
  It includes barriers, fills and other intervening work. The final
  span ends at the pair timestamp. The sum must match the exact pair
  duration in ticks. The test checks that both shaders used identical
  sequences of dispatches at each phase and input.
* For each marked arm, measure the cost relative to its own unmarked
  counterpart on the same source data. Extra timestamps can serialize
  work. Treat the breakdown as a guide to where to investigate. Use
  the unmarked controls to judge the cost of any actual change.

The per-stage values are sums per source pair with both motion
directions combined, all levels combined and all phases included.
The `finest_` entries are the contributions from the last flow level,
already part of the corresponding totals. The 400-pixel width limit gives a
finest level of 320×180 for 720p and 240×135 for 1080p. The marker at
the clean pass follows an indirect dispatch. Its reported grid is
zero because the actual group count lives on the GPU. A zero time
for an individual stage can occur at the device's timestamp resolution.

## Software checks

The vote-readback version omits the timestamp hooks. The winner matched
for all 205 pairs. All 47,500 packed scores matched over 76 fresh-pair
captures. The other version matched the prior images under both timing
methods at every generated phase, 349 per arm. It also verified the
integrity of 410 complete marker sequences. Host timestamps do not
estimate phone cost. Independent rebuilds matched both software
programs byte for byte at both heights, and the two ARM programs
differed only by the linker build ID.

## Reproduction

Use the [bench setup](../README.md#paired-holdout), with the input
directory matching `scope.sha256`. Keep generated artifacts in private
scratch. These commands run offline, with only the software ICD enabled
and the assigned CPU budget.

```bash
set -eo pipefail
python3 -B scope_probe.py "$WORK/joined" "$DD" "$WORK/scope-read" --read
python3 -B scope_probe.py "$WORK/joined" "$DD" "$WORK/scope-host"
python3 -B scope_probe.py "$WORK/joined" "$DD" "$WORK/scope-arm" --ndk "$ANDROID_NDK_HOME"
log="$WORK/scope-logs"
mkdir "$log"
(
    cd "$HOLDOUT"
    for h in 720 1080; do
        for mode in read host; do
            path="$log/scope-$mode-$h"
            "$WORK/scope-$mode/replay/fg-$h" > "$path.csv" 2> "$path.err"
        done
    done
)
python3 -B scope_report.py "$log" --host | cmp - scope-software.json
python3 -B -m unittest discover -s . -p 'test_*.py'
```

## A740 device check, 28 December 2026

The [paired results](scope-device.json) confirm the smaller camera
search from the constructed scenes. All four arms matched the retained
checksums on both drivers. Each comparison below is for a complete
source interval, even if it produced multiple generated frames.
Use the middle two unmarked rounds for the warm comparison. The
last column averages all four signed differences within each pair
before taking the median. Times are in microseconds. Negative means
that Duo took less time.

| Driver | Height | Warm delta | Faster | Warm p90 delta¹ | All four delta | Faster |
|---|---:|---:|---:|---:|---:|---:|
| System | 720 | −32.47 | 304 / 320 | −10.94 | −32.94 | 160 / 160 |
| System | 1080 | −25.42 | 79 / 90 | +2.34 | −24.64 | 45 / 45 |
| Turnip | 720 | −27.87 | 302 / 320 | −7.92 | −28.14 | 159 / 160 |
| Turnip | 1080 | −15.96 | 71 / 90 | +11.30 | −15.57 | 43 / 45 |

¹ The 90th percentile of signed paired differences. For example,
Turnip 1080p had a +11.30 µs paired p90. The two separate time
distributions had p90 values of 9.643 and 9.648 ms. Neither implies
a universal improvement in the slowest cases.

Each factor, comparison order, first round and retry had a negative
median in all four cells. Each recorded clip and reconstructed source
group had a negative warm median and a negative median over the four
rounds. There were 64 slower or tied warm observations and three
slower or tied four-round averages.

The 3,280 marked spans closed exactly at a tick period of 52.08 ns.
Both programs ran the same dispatch sequence for each input.
Compare each marked program to its own unmarked version. The markers
cost as much as or more than the camera change saved in three cells.

| Driver | Height | Whole overhead µs | Duo overhead µs | Camera delta µs | ×4 final ms | ×4 cleanup ms |
|---|---:|---:|---:|---:|---:|---:|
| System | 720 | +27.19 | +28.91 | −32.92 | 2.491 | 0.239 |
| System | 1080 | +31.46 | +28.65 | −24.01 | 6.838 | 4.520 |
| Turnip | 720 | +44.71 | +44.43 | −28.44 | 2.266 | 0.187 |
| Turnip | 1080 | +43.23 | +44.84 | −16.98 | 5.955 | 2.961 |

The last two columns describe the marked Whole control, summed over
all three generated frames of each ×4 pair. The reconstructed 1080p
inputs need substantial final and cleanup work. Scene content differs
between the heights, so these timings cannot establish the cost of
increasing resolution alone. These are offscreen GPU timestamps.
They do not include game scheduling or displayed cadence.

```bash
python3 -B scope_report.py "$SAVED_DEVICE_RESULTS" | cmp - scope-device.json
```
