# Comparing render sizes at a fixed camera position

An exact ratio and its one-pixel neighbour can look similarly sharp and
still differ in stability, grain or grid patterns. Compare each path to
the same supersampled reference. Use the [resize test](RESIZING.md) to
check a live size change. Here each resolution has its own complete
replay, including warmup.

## What to compare

* **Trial vs R8 on the same processor** tests the network alone. Hold
  the display code, tracker, settings and incoming pixels fixed.
* **Trial vs Lab 13 Full** compares the complete display paths. Full uses
  its own tracker, 20% sharpening and its original model selection. Both
  continuous pairs use 0% in single mode and 20% display sharpening with
  history. The integer worker predicts the four knots at 0% in both
  modes. Every NPU reply is available for the correct source picture.
* **Single vs four phases** changes the projections. Single starts with
  genuinely centered renders. Four phases uses the prescribed offsets and
  history. Compare them with direct sampling first, then repeat with a
  2 × 2 box average. The latter smooths the input before reconstruction.

Four cameras each supply one 1344 × 756 target movie. There are ten input
sizes, two projections and two input filters, giving 160 cases. The exact
896 × 504 and 672 × 378 inputs have neighbours at 897 × 503 and 671 × 379.
The others cover near-native, intermediate, 3× and unequal scales,
including one unscaled axis in each direction. The separate pilot uses
a fifth camera at only two sizes. Pick the two trial networks **before**
running the four cameras. Keep the pilot and the evaluation separate.

Each case uses 36 draws. The [scorer](../temporal_bench/score.cpp) measures
luma error across the entire output over the last 22 draws. Motion measures
the change in smoothed error along the reference motion, with a separate
raw reading before smoothing. Detail projects fine contrast onto the
reference. Lower error is better. A sharp but inaccurate picture can
have a high detail score. The phase trace also records wrong rotations.

## Where to look for grid and grain

The [surface check](../temporal_bench/trial_surface.py) measures draws
18–25 in 6,710 non-overlapping 12 × 12 tiles, omitting the outer ring.
The masks use **only the reference**. The same tiles keep their group
for every input size, projection, sampling choice and route on that camera.

Use the [recording test](SURFACES.md) convention for these measurements.
Luma is (R + 2G + B) / 4 on a 0–255 scale. The fine component is each
pixel minus the mean of its four axial neighbours. Quiet tiles stay at
or below 1.5 levels of fine luma RMS, 6 levels of luma standard deviation
and 3 levels of fine red-minus-blue RMS on every draw. Textured tiles
have at least 4 levels of fine luma RMS across all eight draws. The
other tiles are counted separately. A missing group gives no score.

* **Grain** is the RMS fine component left after matching the reference
  with one gain between 0 and 1 per tile per draw. This includes
  misplaced texture and excess contrast. **Lost detail** measures the
  portion of the reference removed by that gain. Showing both keeps
  blur from counting as a clean reconstruction.
* **Excess grid** compares the amplitudes projected onto the input
  lattice, including diagonals, after removing DC. Pool the positive
  differences from the reference as RMS. A persistent tile exceeds
  the target by more than 0.25 levels on at least six draws. The ledger
  also retains the projection of the signed error. Compare routes at
  the **same size**. At native or double scale on one axis there are
  fewer independent basis functions.
* **Red–blue** measures fine colour error. **Contrast** measures how much
  fine luma agrees with the texture, before clipping the gain. An exact
  match gives 100%. Compare error and motion alongside it.

The picture is a crop of draw 25. Choose the location once per camera from
the reference, balancing edges and quiet pixels near the centre. Only the
crop error refers to this rectangle. Hold R to compare the same region
with the target. Wipe and the two error maps help locate small differences.
Cycling changes render size at one instant in the camera move.

## Repeating the test

From the ZeroSR directory, follow the [host build](../temporal_bench/README.md#qualifying-spatial-defaults)
for the renderer, scorer, current chain and integer worker. Build the two
[Full host controls](../tests/resolve/README.md#repeating-the-15-full-comparison)
with `split` and `split-direct`. Build the trial chain and worker in a
copy under `$trial`, replacing only the indicated headers. Use the same
compiler and graphics device for all five routes. No handset is involved.

```sh
python3 temporal_bench/trial_bank.py run "$work/cases" --surfaces \
  --render "$work/render" --score "$work/score" \
  --full "$work/full-split" --check-full "$work/full-split-direct" \
  --current "$work/chain" --worker "$work/ref" \
  --trial "$work/trial" --trial-worker "$work/trial-ref" \
  --gpu-header compositor/zsr_weights.h --npu-header npu_sr/knot_weights.h \
  --trial-gpu-header "$trial/compositor/zsr_weights.h" \
  --trial-npu-header "$trial/npu_sr/knot_weights.h"
python3 temporal_bench/trial_bank.py collect "$work/cases" "$work/scores.json"
python3 temporal_bench/trial_bank.py report "$work/scores.json" --sizes
python3 temporal_bench/trial_surface.py "$work/scores.json"
python3 temporal_bench/trial_view.py "$work/scores.json" "$work/cases" "$work/local.html"
python3 temporal_bench/trial_view.py "$work/scores.json" "$work/cases" "$work/gallery.html" --gallery
```

For a quick check add `--pilot` to both `run` and `collect` with new
paths. Split long runs by `--camera` or `--sizes` on `run`. Repeating the
command validates completed cases and resumes missing ones. Collection
requires every case, a common set of fingerprints and intact RGB samples.
The [runner](../temporal_bench/trial_bank.py) verifies the large kernel
arrays in the little-endian host binaries against the supplied headers.
Small slope constants can be folded into instructions. It hashes all
programs and headers and demands identical full output, metrics and phase
trace on repeat. At exact 1.5× both Full implementations must agree.

The [packer](../temporal_bench/trial_view.py) uses lossless RGB differences
and verifies the decoded pixels before writing. Each page works without
sibling files or network requests. The local file stays below 3.7 MB by
cropping more tightly. The gallery allows up to 16 MiB. Both keep the
same centre. Keep raw samples, compiled programs and pages outside Git.

## Compare the networks through one display filter

A win over Lab 13 Full can come from tracking, sharpening or reconstruction.
Choose **Same filter** to feed Full's learned correction through the R8
display with the same settings as the trial. This comparison retains the
networks' own output formats. Full supplies one value per output pixel,
using a specialist at exactly 1.5× and 2× and its general network
[elsewhere](RESIZING.md#what-caused-the-jump-in-lab-13). The continuous
models supply four knots per source pixel. Select
**No correction** to keep the R8 filter at full strength and supply
four neutral bytes (128) per source pixel. Setting the strength to zero
also disables part of the quiet-area filter on single frames. The test
uses that setting only to cross-check the display paths.

The [second pass](../temporal_bench/network_bank.py) reads the completed
render-size ledger. It verifies the same renderer, inputs, reference,
score program and GPU replay for each case. Both display paths must agree
byte for byte at zero strength. The two builds must also agree on the
full-strength neutral replay. The Full replay with the common filter must repeat exactly, including startup. At 1.5×
it must also match the independently implemented read of the final layer.
Both controls use the reference masks and crop from the first pass.

Use the [two control builds](../tests/resolve/README.md#repeating-the-15-full-comparison)
with the R8 filter. The existing ledger selects the pilot or full run.
Run from the ZeroSR directory with the same paths as above.

```sh
python3 temporal_bench/network_bank.py "$work/scores.json" run "$work/networks" \
  --render "$work/render" --score "$work/score" --current "$work/chain" \
  --matched "$work/control-split" --direct "$work/control-split-direct"
python3 temporal_bench/network_bank.py "$work/scores.json" collect \
  "$work/networks" "$work/networks.json" --by-size
python3 temporal_bench/trial_view.py "$work/scores.json" "$work/cases" \
  "$work/matched.html" --networks "$work/networks.json" "$work/networks"
```

Append `--gallery` for the larger page. On both pages, changing the
selected network updates the pictures, the scores and the quiet
and textured surface readings together.

## Check the same weights in recorded games

Keep the [registered games](TRACKING.md#reproduction-and-checks) separate
from the scale sweep. The former compare centered input and four-phase
input at 1.5× and 2×. They also include the older Full display and
tracker. The **Full through R8** control changes only how the specialist's
correction reaches the screen. Use that control to separate the effects of
the spatial network from the effects of the tracker and reconstruction.

The [game replay](../temporal_bench/game_trial.py) checks source,
reference, flow and phase identities against the archived windows. It
repeats every new full-size render and worker response. The same code
measures the [persistent luma grid](../temporal_bench/visible_detail.py)
and [colour errors](../temporal_bench/tracking_colour.py) on both archived
and newly rendered pixels. The integer worker answers every request here.

Use the two private source roots, the original lossless panel frames
and the split control from the [moving comparison](PAN.md#reproduce).
Keep the normal R8 chain and worker from the scale sweep. Set `origin`
to the approved private HTTPS origin without a trailing slash. Building
the pages does not serve them.

```sh
python3 temporal_bench/game_trial.py run "$work/games" \
  --root20 "$root20" --root15 "$root15" --matched "$work/control-split" \
  --current "$work/chain" --worker "$work/ref" \
  --trial "$work/trial" --trial-worker "$work/trial-ref" \
  --gpu-header compositor/zsr_weights.h --npu-header npu_sr/knot_weights.h \
  --trial-gpu-header "$trial/compositor/zsr_weights.h" \
  --trial-npu-header "$trial/npu_sr/knot_weights.h"
python3 temporal_bench/game_trial.py collect "$work/games" "$work/games.json"
python3 temporal_bench/game_trial.py report "$work/games.json" --reference "$work/scores.json"
python3 temporal_bench/game_view.py "$work/games.json" "$work/games" "$frames" \
  "$work/scores.json" "$work/clips.html" "$work/clips-local.html" \
  --origin "$origin/clips.html"
```

Use `--names` with disjoint window names to split the render. Both the
report above and the [viewer](../temporal_bench/game_view.py) check the
same trial and R8 binaries and headers against the full scale sweep.
The local file includes four excerpts. The large file includes all 24.
Both store eight consecutive frames per excerpt, each with 13 selectable
images including the reference. Four excerpts reuse the old inspection
sites. A fixed rule on the reference alone selects the other twenty.
If needed, `--units 5` reduces the centered crop from 96 × 54 to 80 × 45.
Scores still cover the entire registered window and every scored frame.
