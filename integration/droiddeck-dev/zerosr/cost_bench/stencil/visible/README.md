# GPU ZeroFG at the image boundary

This private replay asks whether a Neuron+ visibility idea can
transfer to ReallyZero. It shares the reflected camera cases and the
two clean EV4 textures with the CPU study. It also uses 20
earlier real recordings, including every withheld phase at ×2, ×3 and
×4. The textures, footage and rendered frames stay outside the repo.

**Keep the new color rules in the lab.** A lower pooled error can hide
a visibly less stable edge. The GPU has its own pixelwise motion and
HUD logic. The trial tests whether one clipped source can be replaced
more safely. It cannot infer the identity of a newly exposed surface
from agreement somewhere else on a pan.

### What changes

The [joined control](../dispatch/README.md) renders normally. Each
variant changes only the four final shader modules. A candidate runs
after both sharp samples and only if the existing stationary HUD decision
left them active. Exactly one sample must fall more than two pixels
beyond a boundary and the other must lie at least one pixel inside.
The warped luma disagreement must exceed eight byte levels and the
unwarped RGB mean absolute difference must exceed 0.05 on a unit scale.

* `clip` replaces the clipped color with the other endpoint's warped color.
* `echo` also checks a motion cycle over the full A–B interval. Starting
  at the current pixel on the clipped side, the full step must land
  in bounds and exceed twelve pixels. Both the initial motion and the
  inverse step there must agree within the larger of 3.5 pixels and
  8% of travel. Displaced color must differ by under 0.065 and less
  than 67% of the unshifted difference.
* `flat` adds four oblique texture taps around the visible sample to
  `echo`. All four must agree with that color to within 0.05.
* `cap` uses the `echo` checks and limits the correction to 70% or a
  shift of 0.06 in the most affected RGB channel, whichever is smaller.
* `detail` uses `cap` and requires local texture around both unwarped
  endpoints. For each endpoint, at least one of four neighbors four
  pixels up, down, left or right must differ from the center by 0.05
  or more in mean absolute RGB. The taps clamp to the image.

The blend weights, downstream cleanup, shutter position, cut behavior
and temporal state remain fixed. The replay receives A, B, a phase
count and a history-reset flag. Only the scorer receives ground truth.

### Scoring

A frame improves if its summed absolute RGB error decreases. Severe
means at least one channel differs from truth by 64 or more levels.
Fixed and added count separate threshold crossings. The local extrema
are sums over individual 32×32 tiles, clipped at the image boundary.
The projected text mask covers the known subtitle rectangle. The real
recordings have no pixelwise text labels.

For each adjacent pair of generated phases in a single interpolation
interval, subtract the true RGB change from the predicted RGB change
at each coordinate. Sum the absolute values. The recorded `adj` value
is the trial sum minus the control sum. A negative value favors the
trial. This measures neither optical flow along a trajectory nor the
transition to a real endpoint. ×2 has no such pair. No extra history
or scene labels are provided to the shader.

`intervals` includes both transitions to the real endpoints in addition to
those internal differences. This is valid for these withheld-frame inputs
where A and B are exact by construction. The residual on either outer
transition is the RGB error on the adjacent generated frame because
the endpoint has zero error. ×2 counts that single frame twice. This
measure describes the whole interval at fixed pixel coordinates. It
cannot measure timing or track a moving object.

### Camera holdout

The 16 diagnostic seeds produced 30 intermediate frames. A naive
replacement improved 19 of 24 changed frames but introduced 28,287
severe pixels against 10,144 fixed. It touched 290 text pixels and worsened
the preselected left-edge tile of seed 73 by 2,332 summed RGB levels.
`echo` reduced the counts to 384 introduced and 404 fixed. Neither it
nor the stricter rules changed the subtitle rectangle or either of
the two preselected 720p tiles in seeds 73 and 84.

The next four sets use new camera parameters over the same two
textures. Seed ranges include both endpoints below. Win and loss
counts omit unchanged frames. The last column counts adjacent pairs
of generated frames whose change was further from truth.

| Pixels high | Seeds | Rule | Frames | Wins | Losses | Fixed | Added | Worse transitions |
|---:|---:|---|---:|---:|---:|---:|---:|---:|
| 720 | 96–127 | flat | 64 | 53 | 3 | 497 | 53 | 1 |
| 720 | 96–127 | cap | 64 | 55 | 1 | 1,132 | 153 | 0 |
| 720 | 128–191 | flat | 124 | 107 | 3 | 815 | 145 | 1 |
| 720 | 128–191 | cap | 124 | 108 | 3 | 1,424 | 366 | 2 |
| 1080 | 192–223 | flat | 71 | 65 | 0 | 2,323 | 91 | 0 |
| 1080 | 192–223 | cap | 71 | 65 | 0 | 2,862 | 506 | 0 |
| 1080 | 224–255 | flat | 66 | 59 | 0 | 2,031 | 218 | 1 |
| 1080 | 224–255 | cap | 66 | 59 | 0 | 2,443 | 670 | 1 |

The final rule also covered the 80 unused seeds from 0–95. With
`detail` none of the 505 projected frames changed a pixel inside the
known subtitle rectangle. Those images still share the two textures
used during development. New camera parameters alone cannot substitute
for a different set of games.

| Pixels high | Seeds | Detail frames | Wins | Losses | Fixed | Added | Worse transitions |
|---:|---|---:|---:|---:|---:|---:|---:|
| 720 | Diagnostic | 30 | 23 | 1 | 79 | 33 | 2 |
| 720 | Rest of 0–95 | 150 | 113 | 12 | 868 | 185 | 11 |
| 720 | 96–127 | 64 | 52 | 2 | 619 | 85 | 2 |
| 720 | 128–191 | 124 | 104 | 6 | 774 | 200 | 5 |
| 1080 | 192–223 | 71 | 64 | 1 | 1,432 | 282 | 1 |
| 1080 | 224–255 | 66 | 57 | 2 | 1,328 | 353 | 3 |

### All 20 recordings

The real inputs cover 1,786 intermediate frames in 1,016 complete
intervals. The replay checks each recording's ordinary output against
the earlier evidence in `inputs.json`. Here RGB and adjacent changes are
sums of absolute error differences, in 8-bit levels. A win in the table
only means a lower total RGB error on that frame.

| Rule | Wins | Losses | Fixed | Added | RGB change | Adjacent change | Worse intervals |
|---|---:|---:|---:|---:|---:|---:|---:|
| flat | 602 | 218 | 366 | 52 | −963,304 | +43,819 | 130 |
| cap | 686 | 155 | 5,559 | 1,053 | −8,338,764 | −3,184,649 | 84 |
| detail | 599 | 90 | 4,798 | 898 | −6,490,202 | −2,564,861 | 56 |

`flat` lost 95 of 118 frames on `h1_r1` and increased adjacent error
there by 282,986. It reduced RGB error on `f_level_r1` by 5,409 while
adjacent error increased by 60,344. `cap` retained the `h1_r1` loss and
regressed `aceflight`. Those cases motivated `detail`. The 20 recordings
therefore include development examples. With `detail`, 11 clips improved
in total RGB and nine stayed unchanged. Adjacent error on `acecloud`
still increased by 135.

| Factor | Frames | Wins | Losses | Better intervals | Worse intervals | Tied intervals |
|---|---:|---:|---:|---:|---:|---:|
| ×2 | 472 | 167 | 16 | 167 | 16 | 289 |
| ×3 | 636 | 207 | 35 | 106 | 22 | 190 |
| ×4 | 678 | 225 | 39 | 79 | 18 | 129 |

The full recordings contain 1,645,977,600 pixels. Only 0.0901% changed.
The average improvement was 1.458 levels per channel on changed pixels
and 0.001314 levels across all pixels. Net severe error fell by 2.37
pixels per million overall, with 23.59 per million on `sky13walk`.

Of the 599 winning frames, 481 still worsened at least one 32×32 tile
and 302 added at least one severe pixel. Of 770 transitions between
generated phases, 246 improved and 71 worsened. Recheck these losses
before accepting an alternative. Indexing starts at zero for inputs and
one for generated phases.

* The largest local loss is 2,147 in `h1_r1` 21→24, phase one.
* `b_pan_r1` 18→20 lost 7,917 over the frame. The transition into
  phase two of 18→21 lost 10,544.
* `b_walk_r1` 4→8, phase two, added 11 severe pixels.

### Android replay

The four arms are the joined control, `detail`, the integer-center
optimization `whole`, and `both`. Each driver ran eight selected real
clips at 720p (first nine frames) and 53 EV4 or constructed pairs at
1080p. These inputs reuse development material. All 1,736 comparisons
per arm had equal joined and integer-center outputs and equal results
for the two detail versions. The ordinary CRCs match the earlier
receipts. The two drivers can differ at individual pixels.

On each driver, 67 of 112 real phases improved and 17 worsened. Two
changed without a net RGB difference. Fixes and additions were 575 and
113. The short `f_turn_r1` window lost in RGB and adjacent error, and
`f_level_r1` lost in adjacent error. At 1080p 102 of 105 improved,
three stayed fixed and severe crossings were 530 fixed and 79 added.
The 1080p sample contains no full game recordings.

GPU timestamps cover all interpolation passes for the input pair,
excluding uploads, readback, application rendering and display. The
first round warmed the engines. Two measured rounds reversed the order,
then the fourth included an abandoned recording before retry. Count
each measured pair once across all generated phases. The table gives
the median paired additional time to enable `detail` on `whole`.

| Driver | Height | Pairs | Slower | Median ms | P90 ms |
|---|---:|---:|---:|---:|---:|
| System | 720 | 128 | 128 | +0.127 | +0.265 |
| System | 1080 | 106 | 105 | +0.322 | +0.533 |
| Turnip | 720 | 128 | 128 | +0.105 | +0.205 |
| Turnip | 1080 | 106 | 104 | +0.233 | +0.430 |

Both orders of each driver and height slowed at the median. The
cost and the local regressions keep all five color rules experimental.
No shader in this study goes into an app build.

### Rebuild

Start with the exact joined lab tree from the dispatch guide. Use the
same host slots, software Vulkan environment and tool versions as that
guide. Point `reflected` at the Neuron+ study if the camera generator
is in a separate worktree (revision `b4c53901ce`). Software clocks have
no bearing on Adreno cost. The two private
texture files per height are the first clean forest and town endpoints
in the EV4 chain, stored as tightly packed RGBA8. Their names are
`forest-720.rgba`, `town-720.rgba`, `forest-1080.rgba` and
`town-1080.rgba`. The recording root contains `games` and `footage`.
The source and ordinary output hashes are in `inputs.json`.

```bash
set -e
export LP_NUM_THREADS="${THOR_JOBS:-1}"
export VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json
export VK_ICD_FILENAMES="$VK_DRIVER_FILES"
reflected=../../../../../../bench/resident/adaptive/foreground_study/reflected
python3 -B rim_probe.py "$WORK/joined" "$DD" "$WORK/visible"
out="$WORK/visible/answers"
mkdir "$out"
python3 -B rim_replay.py "$WORK/visible" "$TEXTURES" "$out/diagnostic.csv" diagnostic \
    --reflected "$reflected" --arms clip echo flat cap detail
python3 -B rim_replay.py "$WORK/visible" "$TEXTURES" "$out/remaining.csv" remaining \
    --reflected "$reflected" --arms detail
for set in first second large final; do
    python3 -B rim_replay.py "$WORK/visible" "$TEXTURES" "$out/$set.csv" "$set" --reflected "$reflected"
done
python3 -B rim_replay.py "$WORK/visible" "$CAPTURE" "$out/recordings.csv" recordings
python3 -B rim_score.py "$out" > "$out/results.json"
cmp "$out/results.json" results.json
python3 -B -m unittest discover -s . -p 'test_*.py'
```

For the smaller replay, use the complete 20-clip `first-nine.gz`
from [witness](../witness/) and the 1080p EV4 and constructed inputs
from the [stencil test](../). `WORK` and `PACKETS` are absolute paths.
The Android build compares against `edge.sha256` and permits only the
GNU build ID to differ in the stripped programs. The commands below
run entirely on the host.

```bash
mkdir "$WORK/short"
python3 -B subset.py "$PACKETS/first-nine.gz" "$WORK/short/first-nine.gz"
cp "$PACKETS/clip-1080.gz" "$WORK/short"
python3 -B rim_probe.py "$WORK/joined" "$DD" "$WORK/edge" --cost
python3 -B rim_probe.py "$WORK/joined" "$DD" "$WORK/arm" --cost --ndk "$ANDROID_NDK_HOME"
(
    cd "$WORK/short"
    for h in 720 1080; do
        "$WORK/edge/replay/fg-$h" > "edge-host-$h.csv" 2> "edge-host-$h.err"
    done
)
python3 -B edge_report.py "$WORK/short" --host | cmp - edge-software.json
python3 -B edge_report.py "$SAVED_DEVICE_RESULTS" | cmp - edge-results.json
```

### Cheaper alternatives

A [second replay](SHORT.md) checks two exact shortcuts to the clamp,
moves the texture decision before sharpening and records four cheaper
texture rules. Its controls keep the same schedules, endpoint checks
and measurements as the original color study.

### After upscaling

The [stacked ×2 replay](CHAIN.md) measures the same correction on RW1
and EV4 endpoints. It preserves the two distinct 720p forest exceptions
and uses each reconstructed endpoint's actual error in the temporal score.

### Repair boundaries

The [seam check](SEAM.md) compares directional gradients inside and
across changed regions. It also measures eight softer color rules on
recordings and both reconstructed sources. Detail can create sharp new
edges even where the frame and temporal errors improve.
