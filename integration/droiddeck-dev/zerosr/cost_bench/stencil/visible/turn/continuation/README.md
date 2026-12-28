# Continuing through rapid camera turns

This offline study compares the inferred-cut camera option (Arc6), a
continuation experiment (Follow5) and a reduced-cost version (Fold2).
All consume only the two bracketing RGBA images and existing history.
The selected controls span 720p and 1080p. The phone used 1080p.

## What changed

The detector often calls the first interval of a fast turn a cut and
accepts the subsequent low-correlation intervals as ordinary motion.
The camera solver could only repair that first interval.

Follow5 passes the prior camera command's accepted dispatch width to
the next group on the GPU. A new non-cut is eligible only if the
previous group actually applied the camera and the current correlation
is below 0.30. Reset, flow-only work without a picture, explicit cut
policy and unavailable pipelines disqualify that history. The fit
still starts from the input pictures. A previous success never selects
a new output on its own.

The full-resolution RGB check counts poor matches on overlapping 4×4
windows in a 32×16 sample grid. Five errors of at least 56 block the
repair. On a continued non-cut, each endpoint also votes for colors
missing from the other endpoint using three bits per channel. Five
unrepresented samples, or four in a two-row or two-column band, block
the fit. This catches some new panels outside the overlap. The color
pass now runs after normal cleanup so a later tile pass cannot overwrite
an accepted turn.

A shortcut discarding the entire ordinary result on later phases
changed 12 of 18 trial phases. At an edge both camera rays can miss.
Fold2 instead preserves an ordinary outer band and executes the
original first phase, including HUD history. On subsequent direct
RGBA8 phases the default command covers the whole image until the
RGB check accepts the camera. If accepted, only the border shader
runs the ordinary warp. The alternative command uses 16 extra bytes
after the existing correlation and dispatch words. Failure to create
a border pipeline retains the ordinary full dispatch for that variant.

The guard in [protected.glsl](protected.glsl) bounds each homogeneous
frustum plane at the corners. On either half of the trajectory the
nearer endpoint is at most half a time unit away. For the product of
the three rotations, a bound on the second derivative is the square
of the sum of absolute angular velocities. Linear interpolation over
half an interval has a maximum error of this bound times the ray
length divided by 32. The check also requires a positive depth margin
and retains 40 extra pixels for cleanup and quadrants. It disables
skipping for large uncertainties. Floating-point implementations
still require comparison on each driver.

## Results and limits

The [unchanged controls](retained.json) reproduce all 472 original
camera pairs (930 withheld phases), including the previous 61
corrections. The continuation also retained every picture in the
[1,786 recording phases](../recordings.json) and [172 post-upscale
phases](../chain.json). The [chronological test](track.json) changed 19 of 156
pairs, 50 of 342 phases. Mean absolute RGB error on changed phases
fell from 21.463 to 6.632. No phase lost spatial, gradient or temporal
accuracy in the absolute sums or counts at a channel error of 64.

The [warm challenge](warm.json) includes a lead interval before each
of 144 trials. The first continuation version added 11 incorrect
recoveries on edited panels (27 phases). An intermediate six-bin
check left two. Follow5 retained all 136 unchanged outcomes and
improved eight moving pairs (18 phases), 23.306 to 7.467 RGB error.
These are development cases. On the changed frames, 482 of 25,520
tiles got worse. The repair eliminated 3,501,046 severe pixels and
introduced 32,805. A sparse endpoint check alone missed seven
of 84 additional small 1/64-area panels.

The [further challenge](extra.json) keeps the 71 of those cases with
an in-view lead. On the unedited turns, Fold2 changed 29 pictures in
23 pairs, from 25.373 to 8.039 RGB error. No changed phase regressed,
although 1,469 tiles and 86,119 severe pixels were newly worse. Each
turn was also paired with a mirrored, inverted 1/64-area panel, labeled
as a jump immediately after A. Two previously missed edits now repeat
B exactly. One gets worse, at 1080p seed 37 and factor two. Its severe
pixel count increased from 838,246 to 992,646. The other 68 matched.
A strong camera fit does not rule out a small edit.

The exact Fold2 library also reproduced the 472 prior pairs and all
1,958 recording and post-upscale phases byte for byte. Re-run the
preservation and recording checks with the protected build to verify.

On [156 edit controls](cuts.json), four central panel errors disappear,
with no new changes to flash or recording controls. Six intentionally
ambiguous jumps with a geometrically valid camera still select motion.
When the producer knows a boundary, it should declare it.

[Native Station](station.json) compares the previous GPU path and
its camera option against the [shared Neuron+ evidence](../../../../../../../../bench/resident/adaptive/foreground_study/turns/station/README.md).
Both GPU outputs matched on every one of 384 withheld pictures. Over
213 continuous pairs GPU RGB MAE was 9.078 versus 8.761, severe RGB
43.80M versus 45.44M, gradient 22.40M versus 24.76M, temporal 78.10M
versus 79.69M. Both still scenes were exact. All nine cross-edit
pairs escaped GPU detection. Neuron+ marked five. See the shared
offset schedule before inferring that an endpoint hold helps.
Station remains evaluation material. The [edit study](EDITS.md) follows
the missed intervals through ambiguous event times, motion after a
hold and changes in exposure. It keeps the existing policy.

## Private offscreen delivery

The [continuation](device.json) and [protected border](fold-device.json)
use the same 25 pictures, 24 successive groups and real Android
adapter as the [changing-angle study](../WORKER.md). For each
comparison there are two fresh processes per arm on each driver,
with opposite ordering between drivers. The original archive names
the Arc6 manifest `arc3-modules.json`. Its SHA-256 is checked against
the Arc6 digest. Later packets carry the explicit Arc6 name.

Both drivers improved all 69 changed phases out of 72 on the
continuation sequence. Initial output stayed fixed. RGB MAE fell
from 20.496 to 6.587 on system and 6.577 on Turnip. Severe counts
fell from 15.17M to 228,827 and 227,651. The additional hypotheses
cost about 5.2 and 3.2 ms per group respectively.

The second comparison matched all image CRCs and eight reported
image statistics. Each process also checked its paced tail against
the scored pass. The control repeated the first comparison's exact
image and score hash on each driver.

| Driver and path | Median ready ms | p95 ms | Worst ms | Past first nominal insert / 48 | Burst past period / 16 |
| --- | ---: | ---: | ---: | ---: | ---: |
| System continuation | 21.00 | 26.69 | 26.85 | 48 | 15 |
| System protected | 16.32 | 18.42 | 18.73 | 48 | 8 |
| Turnip continuation | 15.54 | 19.37 | 19.48 | 46 | 8 |
| Turnip protected | 12.11 | 13.45 | 13.60 | 47 | 0 |

All 30 Hz ×4 groups finished before the next period. The burst
changes input cadence to 60 Hz with the original capacity estimator.
Its periods and the first nominal insert differ from an actual
pacer plan. This offscreen measurement ends at fence completion.
There is no swapchain, screen latch or scanout here. Additional
camera pipelines raised cold creation and resize from about 325 to
405 ms on system and 283 to 331 ms on Turnip.

[Retry controls](retry.json) cover abandoning a different pair and
count, retrying the identical pair and running normally. Each matched
the unguarded continuation through an unrelated edit, hold, count
change, following group and reset. Both heights used Vulkan sync
validation on the software driver.

The [failure replay](failure.json) refused each of the seven additional
shaders, then each of the seven pipelines, at both supported heights.
A required camera failure matched the ordinary dispatch output through
two continuations, an unrelated cut and a hold. Refusing either border
pipeline retained camera output. An intermediate unsupported size loaded
no camera modules. Resizing back after each failure restored the qualified
result. The native software driver identity separately verified ordinary
selection on both builds. These tests used Vulkan sync validation.

## Reproduction

Begin in this directory after the [original controls](../README.md).
Use fresh external work directories and the measured exports. The
staging script refuses changes to the pinned solver and patch.
The CPU replay uses only the software Vulkan ICD. Run long jobs
under the shared host slot manager.

```bash
F=$(python3 -B prepare.py "$WORK/follow-source")
K=$(python3 -B prepare.py --fold "$WORK/fold-source")
python3 -B "$F/device_build.py" "$DISPATCH" "$DD" "$WORK/follow-host" --diagnose
python3 -B "$K/device_build.py" "$DISPATCH" "$DD" "$WORK/fold-host" --diagnose
python3 -B ../production.py "$WORK/follow-host" "$DD" "$WORK/follow" --branch follow
python3 -B ../production.py "$WORK/fold-host" "$DD" "$WORK/fold" --branch fold
python3 -B preserve.py "$STUDY" "$CAP" "$TEXTURES" "$WORK/rows" "$WORK/follow" | cmp - retained.json
python3 -B challenge.py "$STUDY" "$WORK/selector" "$WORK/follow" track | cmp - track.json
python3 -B challenge.py "$STUDY" "$WORK/selector" "$WORK/follow" warm | cmp - warm.json
python3 -B challenge.py "$STUDY" "$WORK/selector" "$WORK/fold" extra | cmp - extra.json
python3 -B ../cuts.py "$STUDY" "$CAP" "$WORK/ref" "$WORK/trial" --extension "$WORK/follow" | cmp - cuts.json
python3 -B retry.py "$STUDY" "$WORK/follow" "$WORK/fold" | cmp - retry.json
python3 -B failure.py "$STUDY" "$WORK/fold-host" "$DD" | cmp - failure.json
python3 -B station_score.py "$STUDY/turns/station" "$CACHE" "$STATION/packets.json" "$WORK/ref" "$WORK/selector" "$STATION/scores.csv" | cmp - station.json
python3 -B "$F/device_build.py" "$DISPATCH" "$DD" "$WORK/follow-arm" --diagnose --ndk "$ANDROID_NDK_HOME"
python3 -B "$K/device_build.py" "$DISPATCH" "$DD" "$WORK/fold-arm" --diagnose --ndk "$ANDROID_NDK_HOME"
python3 -B pair.py "$STUDY" "$ADAPTER" "$WORK/sweep" "$WORK/follow-arm" "$WORK/follow-sweep" --ndk "$ANDROID_NDK_HOME"
python3 -B pair.py --fold "$STUDY" "$ADAPTER" "$WORK/follow-sweep" "$WORK/fold-arm" "$WORK/fold-sweep" --ndk "$ANDROID_NDK_HOME"
python3 -B ../sweep_score.py --follow "$FOLLOW_DEVICE" | cmp - device.json
python3 -B ../sweep_score.py --fold "$FOLD_DEVICE" | cmp - fold-device.json
python3 -B ../test_continuation.py
```

The Android commands only build and review evidence. A new capture
requires the coordinating device owner and a new manifest if the
toolchain produces a different binary. The scorer rejects unrelated
payloads or ambiguous shader sets.
