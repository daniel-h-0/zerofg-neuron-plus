# Comparing resident foreground decisions

This host-only replay builds two independent C++17 workers from resident source
trees. Use the same compiler and mode for both. Each arm sees only real endpoints,
keeps its own motion history and starts fresh on every clip and gap. Ground truth
and optional region labels stay in the scorer. The default comparison covers all
generated phases of ×2, ×3 and ×4. A gap of four, for example, uses frames 0 and
4 to predict 1, 2 and 3, then frames 4 and 8 to predict 5, 6 and 7.

For a shared CPU and GPU test with analytic camera motion, use the
[reflected texture controls](reflected/README.md). They produce compatible
per-gap manifests and separate endpoint hashes from two local RGBA8 frames.

Use the [rolling camera tests](turns/README.md) to regenerate the synthetic
turn sweeps and the 12 fixed Crown pairs without any private inputs.

## Running

Use Python 3.11+ and a local JSON manifest. Every named entry has this shape,
with real SHA-256 hex digests in place of the placeholders. Paths are relative
to the manifest directory or the supplied `--root`.

```json
{
  "turn": {
    "height": 1080,
    "frames": 47,
    "rgba": "turn/truth.rgba",
    "rgba_sha256": "...",
    "labels": "turn/id.bin",
    "labels_sha256": "..."
  }
}
```

The inputs are consecutive, tightly packed RGBA8 pictures at 1280×720 or
1920×1080. Omit both label keys for unlabeled clips. Labels, when present, are
one byte per pixel per picture with values 0–7. The renderer used for the
synthetic controls assigns sky, opaque, foliage, wire, actor, held object, HUD
and live content in that order. The runner checks lengths and hashes before
using each input. Keep the private manifest, footage and result tables outside
the repository.

From the workspace root with `prior` pointing to the reference tree’s
`resident/adaptive` directory and `data` to a private working directory, run

```sh
study=bench/resident/adaptive/foreground_study
env THOR_JOBS=1 python3 "$study/run.py" \
    "$prior" "$data/clips.json" "$data/scores.csv" \
    --landings "$data/landings.csv" --tiles "$data/tiles.csv"
python3 "$study/summary.py" "$data/scores.csv" --by clip gap arm
python3 "$study/summary.py" "$data/scores.csv" --by zone gap phase arm
```

Run `python3 "$study/test_study.py"` for a self-contained check of the scorer,
including the severe threshold and a short final tile.

The last two CSV outputs of `run.py` are optional. Use fresh output names.
Use `--clip turn` for one sequence, `--candidate` for another adaptive tree,
or `--cross --gap 2` with Pillow to resize both endpoints **and** the withheld
targets to the other supported height. Cross-size runs drop all labels.
Both source trees must support the requested mode and expose the resident
mode 70 work, plan and foreground types.

## Check each phase

Keep the control tree, inputs and query schedule fixed between runs. Set
`--reference` to the earlier scores to check for removed or extra targets
and changes to the control flags, RGB totals or severe counts. Use a fresh
output path for the report.

```sh
python3 "$study/phase_audit.py" "$data/scores.csv" --reference "$data/frozen.csv" \
    --gate phase >"$data/phases.csv"
python3 "$study/test_phase_audit.py"
```

This reads full frames for the candidate arm only. Pass more score files
before `--reference` for disjoint clips, or use `--arm` for another comparison.
Each observed pair must have one row per interior phase. Omitting the
reference leaves entirely missing pairs undetectable. These checks supplement
input hashes and per-phase CRCs.

For each height, gap and phase, `phase_ok` is 1 when neither the absolute RGB
error sum nor the severe count increases. The comparison uses integers before
any rounding. `targets_worse` counts individual targets increasing either
measure. Review the worst tile too, since local defects can hide in a frame
average. A valid report exits 0 by default. The optional `--gate phase` exits
1 on a failed phase, while `--gate target` exits 1 on any worse target.
Invalid data exits 2.

## Synthetic comparisons

Rebuild the same endpoint pairs and all withheld phases locally. This uses
the reference worker’s fast-yaw scene generator and the lattice test here.
No recording or device is needed. Use different output names for each run.

```sh
env THOR_JOBS=1 python3 "$study/sweep.py" \
    "$prior" "$data/turns.csv"
python3 "$study/summary.py" "$data/turns.csv" --by height gap phase arm
python3 "$study/summary.py" "$data/turns.csv" --by height clip zone arm
```

At each size the default run scores 74 yaw targets, 42 with independent
camouflage, 42 with a stationary panel crossing a moving object, 18 with a
moving lattice and 18 with edits behind that lattice. The first three use
zone 1 for the backdrop and 5 for the object. The panel adds zone 6 with
both opaque ink and a translucent border. Lattice ink is zone 3. The
edited scenes have known changes halfway between the observations.
Compare cut flags and preserve mistakes in the analysis even when the
two trees produce identical results.

`--set yaw camo panel` omits the lattice cases. Reserve `--set reverse` for
a separate 24-target test at each height with opposite camera direction,
a different position, mixed texture and diagonal fixed ink. The runner
checks the complete set of named targets before writing the final table. The
same `--consumers`, `--candidate` and `--gap` options work here.

Use the following sweep for moving objects, repeated slats, translucent
layers, large crossings and parallax against a turning backdrop. It
generates a 13-frame sequence per variant, reuses it across gaps and
checks every expected start and phase before publishing the table.
Four subpixel samples supply the RGB reference. Region labels use
the lower-right sample on mixed pixels. Zone 1 is the backdrop,
3 is a rail, 5 is the moving panel, 6 is stationary lettering and
7 is an opening. The blind case removes lettering halfway through.

```sh
env THOR_JOBS=1 python3 "$study/sweep.py" \
    "$prior" "$data/occlusion.csv" \
    --set slats glass faint cross parallax blind --variant 0 1 2 3
python3 "$study/phase_audit.py" "$data/occlusion.csv"
```

Each set can also be requested separately. The default variants 0–3
provide 1,104 targets over all six sets and both heights. Variants
4–7 repeat the schedule with different travel, background texture,
screen placement and rail spacing. `test_study.py` checks byte digests
from both groups. The scene generator does not link an estimator.

Use `--set glide early late` together for 108 more targets per height. All
three paths share each pair of observations. The scorer checks that the
endpoints match byte for byte and the withheld targets differ. The same
object translates at constant speed, slows down, or speeds up. This second
silhouette has uneven edges, a six-level light shift and a translucent
stationary strip. Report the three results separately. Their differences
measure sensitivity to ambiguous timing that a single pair cannot resolve.

Use `--set stripes stripe_edit` to add 30 targets per height. The clean
masks span every row or column. The other masks have two plausible speeds,
two broken pixels, or an edit behind the bars. Compare severe errors and
the worst local error as well as MAE. At ×4 some moving background pixels
are hidden by ink in **both** real pictures. They have no observed donor.

### Resolving striped motion

Modes 70 and above first try ordinary motion and then a fixed aperture.
If both fail and a flat color has support, form a bit mask along each
possible axis. A single perpendicular motion must align every overlapping
bit within the ±20 search range. The parallel component cannot be measured
when every pixel along that axis has identical membership. Leave it at zero.

On a separate set of strips, require at least 128 backdrop samples.
The mean summed channel difference must be at most 48, with at least
half of the samples within 24. If the coarse
background motion is close, accept a unique, exact replacement within
three pixels only after testing it independently. Verify **every pixel**
in both masks on the workers before accepting the combined motion. A
clipped foreground tap may then use the other endpoint’s exact membership.
Reject the repair on a single hole, conflicting speed or unsupported
backdrop. This path never asserts a cut.

With exact background agreement and integer motion at the requested
phase, a narrow gap may be covered by the stripe in both pictures and
empty in the middle. Search up to four pixels in each direction across
the stripe for background samples visible in one source. Average them
only when both sides supply a sample. This estimates missing detail.
Keep stationary non-stripe colors and skip clipped groups, fractional
motion, uncertain backgrounds and one-sided gaps.

Preserve the two verified row or column masks only after the entire
fit succeeds, including the exact background check. The camera fit
is skipped on this path, so its scratch holds both bit sets until
the last phase renders. Determine candidate gaps and visible neighbors
from those masks. This avoids repeatedly reading endpoint colors from
the rolling window to decide which samples are occluded. Index rows
from the original image origin. Keep the pixel checks for stationary
non-stripe colors and the actual visible colors.

The rolling renderer replicates the true last scanline below the screen.
Those padded rows cannot confirm a moving stripe. Use the original image
height when deciding whether the fast HVX path is eligible. The rebased
bottom test in `check_evidence.cpp` fails without this check. The same
test program checks horizontal and vertical gaps, stationary lettering,
missing support and fractional displacements on the simulator and host.

## Separating foreground decisions

With `--consumers reference` or `--consumers candidate`, the selected mode 70
tree makes three or four extra draws for each active foreground pair. Each arm is
scored against the selected tree's normal output and prefixed by the tree's
name. This keeps the camera fit and the local plan identical. The host first
replays the original draw and requires exact agreement across all saved
output planes. A changed renderer must pass this test before the ablations
can be trusted. Use `--by before_flags gap arm` or `--by after_flags gap arm`
to separate full projection from mixed camera and local decisions.

* `no_repaint` keeps projection masking, including any donor exclusions,
  and skips only the final foreground colors.
* `no_projection_mask` uses ordinary camera and donor decisions with the
  fitted foreground paint still applied.
* `stationary_repaint` zeroes both repaint displacements. Visibility and
  projection decisions retain their original evidence.
* `no_exposure` disables only the additional visible-background recovery
  when an independent fit beyond four pixels passed its precision test.
* For a rejected component, `ordinary_vote` removes the separate camera
  recheck at clipped or opposing landings. This comparison also requires
  a byte-exact control draw first.

## Reading the comparisons

* `candidate` scores the reference against the candidate on every target.
  `disabled` compares the reference with a second render from the same plan,
  with the foreground pointer removed. `vs_disabled` compares this second image
  against the candidate. Both latter arms run only when either tree activates
  foreground. This holds midpoint refinement, the camera fit and cuts fixed
  in the reference ablation.
* `start` and `phase` add to the zero-based target index. Before and after flag
  bits 1, 2, 4, 8, 16 and 32 mean foreground, full projection, overlay, cut,
  exact scroll and sheets. Flags 64 and 128 indicate rejected-mask evidence
  retained for the camera check and precise extra-range exposure respectively.
  A flag indicates eligibility. Actual changed pixels are measured separately.
  Zone −1 covers the whole target. Never add whole
  targets to their zone rows.
* `e0/e1` and `q0/q1` are integer RGB absolute and squared error sums. The
  denominator is three times the pixel count. A severe pixel misses any channel
  by at least 64. `fixed` and `added` count distinct transitions across that
  threshold. The worst tile is the largest increase in RGB MAE over a 32×32
  tile. A short final row uses its actual visible height. Zone rows give that
  region’s contribution to a tile with the same whole-tile denominator.
* `--tiles` records all tiles whose RGB changed. `delta` is the signed absolute
  error sum after minus before. Join to `--landings` on clip, resolution, gap,
  start and the containing tile of each sample. The latter table records one
  high-gradient point per 8×8 cell in the proposed mask or projection halo.
  `vote` and `ordinary` are the camera decisions with and without foreground
  evidence. On a rejected proposal include direct hits and any additional tile
  where the decision changed. No fitted vectors are read on that path.
  `fg_x16/fg_y16` give the renderer’s tile displacement in sixteenths. The
  camera vectors (ax, ay and bx, by) and local vector are in pixels. The
  directional columns give summed RGB disagreement at nearest-pixel landings
  for foreground, point camera, tile-corner camera, local motion and its second
  proposal. `overlay_region` records the screen detector at that point. −1 means
  unavailable. A full-projection pair has no local vote. Component 8 can
  include overflow fragments. These dense probes include cells outside the
  smaller set used for fitting.
* Keep the complete target and clip summaries, especially worst regressions,
  when comparing alternatives. These host comparisons cannot establish DSP
  cost, device timing, scanout or presentation quality.

## Testing alternative decisions

To test a one-threshold fallback rule, first run the comparison above with
`--consumers reference`, `--tiles` and `--landings`. Hold out every clip in
a motion family before fitting. Use the complete names of those clips, e.g.

```sh
python3 "$study/fit.py" "$data/tiles.csv" "$data/landings.csv" reference_no_repaint \
    --test turn_a turn_b
```

The rule can choose the unmodified output or the isolated fallback on a
32×32 tile. It uses only endpoint evidence, with a common decision across
phases. Training must save both RGB error and at least as many severe pixels
as it introduces. It requires at least 64 changed pair-tiles. The fit never
uses the held-out scores to choose the threshold. Zero change on unlisted
tiles is implicit. Read the selected phase count, affected clip count,
wins, losses, integer RGB difference, severe fixes and additions, and worst
local increase together. A useful training rule can fail this test.

## Public worker alternatives

For these diagnostics use one public adaptive tree that includes the mode 71
layer (the last one is [`2a5b5c4`](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/2a5b5c460c86a871d2de82557eecde1dde7d6aea)) and the optional sparse selector under `joined/protect/worker/sparse`.
The normal mode 70 comparison does not require either. For private clips use
`run.py PUBLIC manifest.json results.csv --policy layers` or
`--policy strokes --gap 2`. Recreate the small, fully synthetic controls
with NumPy and new output filenames.

```sh
env THOR_JOBS=1 python3 "$study/policy_sweep.py" \
    layers "$public" "$data/layers.csv"
env THOR_JOBS=1 python3 "$study/policy_sweep.py" \
    strokes "$public" "$data/strokes.csv"
python3 "$study/summary.py" "$data/layers.csv" --by height clip arm
python3 "$study/summary.py" "$data/strokes.csv" --by clip zone arm
```

* `layers` checks the public mode 71 draw against 70, then removes one
  decision at a time. `scroll_only` and `veto_only` isolate those changes.
  Removing both must reproduce every byte of mode 70. The ×3 and ×4
  controls must already be identical. Flag bits 256 and 512 report layer
  activity and parallax. A scrolling band can move by −12 or +28 pixels
  between the same real endpoints, with different intervening images.
* `strokes` compares mode 70 with and without the optional 1080p midpoint
  selector. It explicitly checks that the unmodified output matches and
  drops history on cuts and between clips. Bits 1024 and 2048 indicate a
  candidate and one aged to four observations. The fixed and periodic
  moving tally pairs have identical observed endpoints, yet different
  withheld targets. The runner asserts that ambiguity before scoring.
  Change the texture with `--seed`. Treat a stationary-only win cautiously.

Neither diagnostic changes the running worker, app settings or preset.

## Foreground policy from mode 70 onward

A proposed silhouette no longer authorizes all three uses by itself.
Per component, the normal quarter-resolution fit supplies a candidate
translation. At up to 64 high-gradient sites the worker checks raw RGB
agreement in both directions and compares with whichever camera rays
land inside the image. If the confirmed area is too small, preserve the
ordinary camera vote. Require stronger endpoint support near a fit limit.

A dominant component can retry a clipped axis out to eight pixels.
An independent search tests integer translations up to 16 pixels on
each axis for the largest eligible component. It requires at least
48 sites, 96 cells and appreciable camera motion. Each block of eight
sites nominates one anchor, preferring sites outside screen graphics.
The anchors must agree on a common RGB change of up to eight levels.
A competing motion can veto the proposal. The full set of sites must
then verify both directions. If overlay coverage interferes, try the
same motion excluding those sites, with at least half of the original
evidence still required. Failure restores the earlier estimate.

Beyond four pixels the fit can repaint its own component without
changing the camera vote. Near a precise silhouette, fill a missing
cell only when at least three of four raw samples change and match the
same motion and brightness in one direction. Keep these extra cells
out of the projection mask. Screen-fixed contrast protects lettering
even when the detector misses a small stroke.

A precise fit also permits a separate visibility check on a full
camera projection without acceleration. One camera landing must match
the object and the other must disagree. Every pixel of a 3×3 target
neighborhood must reject the moving object. Only then sample the
visible background, skipping overlay coverage on the screen or either
donor, vector edges and unsafe border taps. The host and rolling
renderer use the full source mapping for this check. The overlay draws
last. Use the `no_exposure` arm to measure the contribution independently.

In an accepted projection mask, unconfirmed fragments must support each
source separately before hiding its donor. The mask stores four early
and four late 4×4 coverage bits per cell in expired scratch. In a weak
component, suppress final paint in any cell where both camera footprints
are valid and reduce nontrivial luma disagreement by more than half.
This does not change the mask used for camera selection or source
visibility. Final color uses the actual warped endpoint difference even
in an eroded interior. Overlay composition still follows the foreground
draw.

A rejected proposal has no right to repaint or hide a donor. It can still
identify a mixed-projection tile near an image boundary, or one where
camera and local motion point in opposite directions. In either case,
repeat the camera vote with the proposal and compare full-resolution
forward and reverse landings independently. At a clipped edge normally
require a camera cost below two thirds of a poor local match. For a
wide turn, also check when the full camera displacement carries the
tile center at least 32 pixels beyond the image on one axis. Require
128 pixels of summed travel, a local displacement at most half as long,
and direct evidence inside the tile. Local and stationary mean RGB costs
must each reach 48 on the capped samples, and the camera mean must stay
less than eight levels above stationary. For opposing motion require a
poor stationary and local explanation, and a camera fit better than the
stationary one and close to or better than the local one. Keep the local
decision if too few landings are available. Both the split and the banded
renderer carry this decision through the rest of the batch.

`check_foreground.cpp` exercises both landing directions, clipped camera
rays, interior rejection and softening, sparse and periodic alternatives,
and all six phases across ×2, ×3 and ×4. For an unsupported large motion
it checks exact agreement with the ordinary output. For a successful
extension it checks the whole image, the moving interior and severe counts.


### Independent displacement checks

Run `bash "$study/check_padding.sh" "$sdk" "$scratch"` for both heights
on the host and the v73 QuRT simulator. Repeat with `SIM_ARCH=v81`.
The direct tests include exact translations, controlled lighting changes,
sparse and competing matches, hidden sites and RGB edge comparisons.
`check_foreground.cpp` also replays the same plans in split and rolling
layouts and checks stationary screen detail.

On the host, comparing mode 70 to `de04e73a` with the same compiler and
the full set of phases gave the following results. The constant-speed
group combines yaw, camouflage, panel, reverse and glide. Early and late
use the glide endpoints with different withheld timing. Wins and losses
count whole-frame MAE. Severe counts use a peak RGB channel error of 64
or more. The last column gives the largest increase in a 32×32 tile's MAE.

| Height | Group | Targets | Wins / losses | MAE before → after | Severe before → after | Worst increase |
|---|---|---:|---:|---:|---:|---:|
| 720 | Constant speed | 218 | 138 / 23 | 0.80953 → 0.65141 | 304,982 → 153,143 | 4.950 |
| 1080 | Constant speed | 218 | 184 / 8 | 0.82000 → 0.67111 | 547,740 → 236,392 | 9.151 |
| 720 | Early and late | 72 | 26 / 10 | 0.82064 → 0.72167 | 90,920 → 76,172 | 1.023 |
| 1080 | Early and late | 72 | 71 / 1 | 0.89080 → 0.70083 | 172,573 → 105,726 | 5.546 |

A separate 918-target, 11-clip 1080p rendered test against the same
baseline reduced severe pixels by 5,766. Of 308 changed targets, 243
improved and 65 worsened. The worst tile cost 2.038 MAE. Thin shapes,
partially covered objects and ambiguous velocities can still lose detail.
These are controlled host comparisons. They do not measure gameplay
latency, presentation or end-to-end quality after upscaling.

## Comparison with the earlier mode 70 worker

The following host scores use `806edb4c` and the complete experimental
worker, including the second camera check. The recorded sets use 720p
frames. Eleven rendered sequences use 1080p. Each score counts a withheld
target once. The last column is the largest *increase* over the earlier
worker in an individual tile, clipping the bottom tile to the visible rows.

| Set | Targets | Wins / losses | RGB MAE before → after | Severe before → after | Worst increase |
|---|---:|---:|---:|---:|---:|
| 20 archived clips | 1,786 | 283 / 0 | 3.359761 → 3.304523 | 3,565,252 → 3,232,593 | 28.994 |
| 8 additional recordings | 590 | 293 / 187 | 7.390236 → 7.343743 | 6,217,913 → 6,015,609 | 57.771 |
| Rendered | 918 | 318 / 7 | 3.955481 → 3.933732 | 26,188,456 → 25,862,781 | 8.594 |
| Controlled sweep, both heights | 712 | 523 / 47 | 7.393849 → 5.965847 | 62,841,569 → 49,965,774 | 21.763 |

Scores combine the full comparisons with exact reruns of affected
pairs. No recorded or rendered target used the stripe path. Retesting
all clips with rejected proposals changed only five targets. No sweep
target had a rejected proposal. In the sweep the mask optimization
reproduced the earlier results on all 132 lattice, stripe and edit
targets, including the 42 using a fitted sheet. The 48 edit targets
remained identical to the earlier mode 70 worker. Large controlled
gains on repeated stripes dominate the combined score.

In the two worst recorded tiles, suppressing the old projection mask
reproduced the loss even with painting held fixed. At ×4, start 12,
phase 1 of `b_walk_r1`, the tile at (160,704) moved from +29.592 MAE
to −1.193. At ×3, start 27, phase 2 of `live_s100`, the tile at
(896,672) moved from +63.532 to −7.491. The new edge check improved
54 of the 55 changed tile phases across both clips. The remaining
tile cost 0.168. Severe count fell by another 4,572. In a separate
forced-camera replay at shifted starts and in reverse on ten related
clips, the rule selected 788 tile phases. Fourteen worsened, with
a worst increase of 8.99, and the net severe count fell by 74,547.
This does not establish performance on unrelated games.

On the archived clips a broad camera override regressed 2,186 of
3,114 tile phases and added 14,100 severe pixels. On the additional
recordings 810 of 1,269 tile phases regressed and 153 severe pixels
were added. Keep the narrow
test and the local fallback where motion is ambiguous. Failures remain
on adjacent tiles, thin details and screen overlays. In particular
`live_diag` worsened by 1.44% RGB MAE and `live_s055` by 0.07%.
Keep this worker optional while those losses remain.

### Stationary strips in a projected view

A screen graphic can stay still on top of a rotating view even when
the other fragments of an apparent foreground are unreliable.
After the ordinary foreground check fails, try **one** narrow strip.
Only try it on fully projected motion with no existing overlay.
The component's fitted motion must be zero. At least eight sampled
cells must span a long axis twice the shorter extent. At least one
quarter of them need matching luma and RGB patches. At least two
must also carry repeated contrast. Do not extend the silhouette
or use it to change projection, hide an endpoint or infer new
background. Check colors again when painting.

Compare to `e6967426`, using the same standalone host compiler.
Of 169 changed phases on the additional recordings, 167 improved in
whole-frame RGB MAE. Severe count fell by 38,498 and the largest
local MAE increase was 6.069. At shifted starts and in reverse, 490
of 500 changed phases improved out of 1,106. Severe count fell by
120,756 with one local increase of 11.760. These checks reuse the
same five source clips. Changing the projection mask too made the
largest observed tile loss 34.330 on the initial trial.

None of the 79 eligible targets in the preceding controlled sweep
changed. On 176 separate horizontal and vertical panels over rotating
and translating backgrounds, eight phases improved, all in the fade
control. The rest were identical, including moving panels, repeated
patterns and graphics already handled by the overlay path.
The archive and rendered sets had no eligible fully projected pair
without a foreground. The low-cost screen check leaves them alone.

Across all 590 additional recording targets, the comparison against
`806edb4c` now yields 330 wins and 150 losses. RGB MAE falls from
7.390236 to 7.331608, severe count from 6,217,913 to 5,977,111.
Local failures remain. The worst increase is 57.771 in the mixed
projection case, which does not take this path. The increases for
`live_diag` and `live_s055` are now 0.48% and 0.05%. Retain the
previous release default and evaluate this worker separately.

The ordinary comparisons above use generic host arithmetic. Verify
the [device reference](device/README.md) with the matching compiler
settings before using a phase CRC as a hardware expectation.

### Checking a local motion against the camera

On a projected tile with no nearby tracked foreground, `Project::secondary`
can prefer a local translation to camera motion. A repeating edge can line
up well enough on the quarter-resolution luma grid to win that choice.
An example from the [joint test](joint/README.md#matched-post-motion-switch-december-27-utc)
starts at source 22 in the blinking town turn. At (256,544) camera motion
was (−46.15,4.74) and the local fit was (−52.31,4.41). Ten of sixteen
luma samples favored the local fit. Even a second luma grid gave it
thirteen votes. At half time the local fit raised tile MAE to 39.7327.

In this experimental mode 70 worker, first require an ordinary accepted
translation. Only reconsider one supported by all 16 samples and within
16 pixels of the view in Manhattan distance. The luma test must have
passed by no more than two additional levels per sample. This protects
large independent motions and avoids extra work on decisive fits.

Check the other three phases of the 8×8 sampling grid directly on RGB,
using the local and projected endpoint positions centered on each sample.
Require both endpoints for both choices at all 48 positions. The rolling
job must use the original full sources. Ignore alpha, cap summed absolute
channel error per position at 128, and count a win if the local error
beats the camera by more than four. Fall back to the camera only if the
local fit wins fewer than 24 times and saves at most one level per sample
in total. At the town tile it won 21 times and cost 2,036 versus 1,990.
The camera reduced MAE to 11.2126 and severe pixels from 453 to 12.

Compared with `05363898`, the original town post-motion trial improved
on all 12 changed phases across ×2 to ×4. Generated MAE at ×3 fell from
2.685530 to 2.680583 and severe count from 55,047 to 53,693. The matched
switch-off control reached 2.541439 and 56,838 on this worker. The color
regression in the upstream experiment still needs separate attention.

| Input family | Generated targets | Changed | Lower MAE | Higher MAE | Severe change | Largest tile loss |
|---|---:|---:|---:|---:|---:|---:|
| Town, five source variants | 270 | 48 | 36 | 12 | −7,221 | +0.60 |
| Other town turns, 720 | 1,026 | 138 | 131 | 7 | −31,505 | +2.14 |
| Town turns, 1080 | 216 | 72 | 68 | 4 | −10,407 | +1.48 |
| Additional recordings | 590 | 3 | 1 | 2 | −3 | +1.15 |
| Shifted or reversed recordings | 1,106 | 6 | 6 | 0 | −21 | 0 |
| Other rendered sequences | 468 | 0 | 0 | 0 | 0 | 0 |

The counts include correlated phases, source variants and repeated
recordings. Do not interpret them as independent samples. The 720 turn
seeds were 948337, 79177, 34411, 25436 and 9840. The 1080 comparison
used 571243 and 48261. Inputs included both reconstructions and high
resolution oracle endpoints. For the five shifted and reversed recordings,
the same final frame can start two reverse schedules.

The `live_up` pair starting at 16 lost on the first two ×4 phases and
gained on the third. The shifted `live_diag` midpoint at 1 reduced RGB MAE
but added 27 severe pixels. A trial without the complete-visibility and
distance limits cost up to 14.66 local MAE on a clipped independent object.
The [device probe](device/README.md) includes both adverse cases and
guard exclusions. Keep the existing default while evaluating this variant.

### Local fallback and unconfirmed repaint

Two independent changes in `0caa51c9` target different failures in the
experimental mode 70 worker. For a local single-surface fallback with
no view or line fit, try the middle two components of four staggered
corner motions. The corners must agree within four pixels in Manhattan
distance, three of them within three. Skip screened, dual, layered and
bracketed tiles. Require all candidate and comparison trajectories to
keep the full tile in bounds. The 128 center taps must reject the old
motion, zero motion and the other local candidate. Preserve the original
plan for adjacent tasks. Skip half-step refinement on a substituted tile.

For a projected view, an unconfirmed small fragment can follow the
camera even when the tile origin suggests a different motion. Let the
camera veto repaint at this cell only when its bilinearly interpolated
motion wins on both total cost and at least four of eight directional
comparisons. Require a complete two-way footprint, no nearby protected
graphic, a motion greater than one pixel on at least one axis, and a
component of at most 64 cells. Keep component membership and visibility
bits. Confirmed motion continues to use the original path.

Host replay against `32ece585` used identical endpoint bytes on both
arms. It compared RGB in generated frames to held-out references, with
a severe error defined as any channel off by at least 64. The last
column gives the largest increase in the mean absolute RGB error of a
32×32 tile, clipped to the real image height. Lower and higher refer to
whole-image mean absolute error. Equal images still count as targets.

| Inputs | Targets | Lower / higher | Severe fixed / added | Largest tile increase |
|---|---:|---:|---:|---:|
| Eight recordings and shifted or reversed schedules | 1,696 | 12 / 0 | 141 / 27 | 0 |
| Six rendered scenes with endpoint variants | 936 | 498 / 34 | 18,038 / 785 | 0.469 |
| Two 30 Hz town turns with two reconstructions | 144 | 107 / 1 | 5,807 / 119 | 0.358 |
| Extra layers inserted into those turns | 1,728 | 346 / 14 | 14,839 / 617 | 1.126 |
| Separate synthetic occlusion and parallax controls | 1,104 | 0 / 0 | 0 / 0 | 0 |

The [joint tests](joint/README.md#matched-post-motion-switch-december-27-utc)
use ten scored reals after fourteen warmup frames. For the rendered
scenes use each compatible factor, including ×2 and ×4 on the 30 Hz
forest. Endpoint variants include ideal and reconstruction SHA-256
prefixes `bba27e6fba0dd8c3`, `34dc1104732e29e1`,
`91542d637aa22ff4` and `b4ed4b3dd9df900c`. For the 40 Hz 720 town and
forest include `1ee573b96118c1a4`, `397fcd9d981f6353` and
`09308c19d5c03a95`. With `91542d637aa22ff4`, the 720 forest
midpoint after real 22 reduced error by 32.541 in the tile at (224,448).
That midpoint occurs at both ×2 and ×4.

For the 30 Hz town turns, keep seed 571243, blinking HUD and RGSS.
Use heights 720 and 1080 at ×2 and ×4 with `bd1f55dcad91c111` and
`b4ed4b3dd9df900c`. Run both directions of each of the six
[additional controls](joint/README.md#visibility-controls-on-moving-scenes).
These layers enter **after** reconstruction. Most of the improvement
comes from the surrounding scene. The inserted graphic stayed unchanged.
The moving low-contrast layer gained 30 severe errors and the reveal
mask gained one. The largest regression was at (864,192) on the third
×4 phase after real 18, height 1080, low-contrast variant 1. A version
allowing clamped corner comparisons lost 3.822 on a separate clipped
crossing. Keep the full-footprint guard.

The pooled change was 118,206,162 to 118,168,885 severe errors over
6,986,188,800 target pixels. Only 635,661 RGB pixels changed. Repeated
phases, sources and schedules are correlated. This is a narrow repair
and leaves large errors in moving thin structures and reveals. Keep the
trial opt-in. Host replay cannot establish timing or delivered cadence.

### Small two-color moving silhouettes

The opt-in worker also tests a narrow case left open by the full-sheet
fits. A moving object can have many gaps through which an unrelated
background is visible. Reuse the adjacent-color nomination already made
by `Coats`. Only try a compact object when the leading color is opaque
and has support on multiple changing strips in both images. Reject
clipped bounds, shifts over 16 pixels on either axis, incompatible
opposing edges, too little motion and disagreement after translation.
An additional color must repeatedly touch the first one at both ends.

A second object can reuse the palette. Check both colors for lost or
new support around the swept tile before using the fit. For each
interpolated pixel, require the moving color at **every** contributing
integer tap in both images. Also require a palette member at the
target location in at least one input. Keep exact stationary pixels.
These tests run after the usual motion render and before overlay
restoration. No replacement is inferred for a gap or a reveal.

Host replay used the same 30 Hz town inputs as the previous section
with both `slats` and `blind`. Against `0caa51c9`, 564 of 576 generated
targets improved and 12 were identical. Among 52,761,474 bar pixels,
severe errors fell from 25,333,009 to 8,204,427. Every one of the
29,706,819 changed pixels was on a bar. No new severe error appeared.
The inserted graphic, gaps, reveals and surrounding scene were
unchanged. These are opaque layers inserted after reconstruction.
They say little about a filtered or translucent object inside a game.

The detector stayed off over 967 pair schedules from recordings,
252 pairs from reconstructed scenes, 324 other composited or native
town pairs and 624 synthetic controls. A separate challenge varied
shape, slant, velocity, opacity, editing, clipping and competing
motion. A global overlap test alone misplaced 98,962 writes when
two objects reused the same colors. Adding the neighborhood check
removed these failures. Across 224 challenge pairs, the final fit
activated on 88. At quarter, third, half and three-quarter phases,
all 24,623,813 writes matched the generated reference. The geometric
test uses rigid surfaces with known integer endpoint motion. A new
object can still break the assumption of constant motion.

`check_stencil.cpp` exercises the full fit on the host, including two
overlapping objects. Its host and HVX paths also compare all output
stores against a scalar reference across regular and arbitrary phases
and rebased row windows. Use `foreground_study/check_padding.sh` with
both supported simulator architectures.

For larger frames the full-width detector scans resident input outside
the rolling cache. Divide each image's original every-eighth-row scan
among four tasks. Reduce their bounds at the barrier, refine each end
independently, then combine four overlap counts and a companion color
vote. No worker mutates another task's partial result. All three
dispatches must succeed before the fit becomes active. The test also
forces each barrier to fail after partial work, under both launch paths.
The grouped version matched all 576 targets, detector controls and
224 challenges from the serial version.

Both the global and local projection paths carry the joint overlay
and foreground tile map. A joined tile with both masks absent in its
one-tile halo can skip the two narrower donor checks when the same
extent proof as the quarter-strip path holds. With only one nearby
mask, consult that mask. An unjoined map leaves the independent overlay
test enabled. A held graphic always takes priority. `check_mesh.cpp`
compares the chosen flags and donor offsets with the independent
overlay path across 6.4 million random strips at the two heights.

## Phase audit of the combined trial

A separate host replay compared the combined trial with `32ece585`.
This replay also decoded the four coverage cells once per tile. It
matched all 5,608 control CRCs and all 5,608 expected output CRCs from
the prior comparison and the 16 approved slat and blind sequence
variants. It used the same endpoints and held-out references. Replaying
them verifies consistency and does not increase the sample size.

| Height | Gap | Targets in each phase | Change in severe pixels by phase | Targets worse by either measure |
|---|---:|---:|---|---|
| 720 | 2 | 1,038 | −1,514,130 | 13 |
| 720 | 3 | 539 | −2,578 / −2,529 | 1 / 9 |
| 720 | 4 | 638 | −1,137,297 / −1,514,322 / −1,245,426 | 7 / 13 / 11 |
| 1080 | 2 | 378 | −3,508,248 | 4 |
| 1080 | 3 | 141 | −131 / −138 | 0 / 0 |
| 1080 | 4 | 306 | −2,078,228 / −3,503,456 / −2,659,376 | 4 / 4 / 6 |

Every aggregate phase also reduced absolute RGB error. Of the individual
frames, 1,427 improved in this metric, 41 worsened and 72 worsened in
either RGB or severe pixels. The largest local increase was still 1.126
levels on the low-contrast layer at 1080, gap four, phase three.
The opaque bars account for 17,128,584 of the 17,165,859 net reduction
in severe pixels. They were tested at gaps two and four. Gap three
has a different input mix. Keep the worker opt-in and review the
individual frame losses alongside these totals.

## Independent checks for repeated rails and rounded camera votes

Two cases justified changing the foreground trial after `03e7f23d`.

* On a marginal local fit, the displaced RGB taps can all round to
  the same addresses as the camera. Only for a complete tie, repeat
  the comparison at sixteenth-pixel precision, interpolating each
  endpoint horizontally then vertically. Require 24 of 48 points
  with RGB disagreement at most nine and an improvement greater
  than four. The total clipped loss must also fall by more than half.
  Accepting every rounded tie added a net 50 severe pixels elsewhere.
* A moving fence can put a similar rail in the same place at both
  endpoints. In an exterior cell with no held graphic, withhold only
  weak stationary stroke paint when a parallel ridge changes and
  both ridges continue through a second cell. Each ridge needs the
  same polarity and contrast of at least 24 against both sides in
  both pictures. Test separations of two to four quarter-grid cells.
  The anchor needs a stable sample within 12 levels. Both samples
  of the other ridge must change by more than 12. A single cell of
  evidence admitted a reverse-playback error. Strong strokes, held
  graphics, and foreground coverage remain intact.

`check_evidence.cpp` tests the 23/24 support boundary, both directions
of subpixel drift, clipped tiles, both ridge orientations and polarities,
broken pairs, contrast changes and held graphics. The host and both
v73 and v81 simulators passed at 720 and 1080.

| Direct comparison with `03e7f23d` | Targets | Lower absolute RGB error | Severe fixed | Severe added |
|---|---:|---:|---:|---:|
| Eligible camera or combined overlay and foreground cases | 3,558 | 24 | 15 | 1 |
| Reconstructed 60 Hz endpoints | 82 | 3 | 12 | 0 |
| Extra and reverse development controls | 630 | 26 | 5 | 0 |
| New camera and reconstruction controls, both directions | 864 | 12 | 4 | 2 |
| New synthetic occlusion variants | 1,104 | 0 | 0 | 0 |

The first row selects affected paths from the 5,608-target comparison.
The last two rows were run after the decision rules were frozen. Some
subjects and frames recur across gaps and playback directions. At this
step no tested target or 32×32 window gained aggregate absolute RGB
error and no target gained severe pixels on balance. All 12 changes
in the new camera set were from the same turn in forward and reverse.

The comparison with the original mode 70 still has losses. Of the 82
reconstructed 60 Hz targets, 46 improved and ten worsened in absolute
RGB error. Twelve worsened in RGB or severe pixels despite 837,329 fewer
severe pixels in total. The worst 32×32 increase was 0.938 levels at
(896, 704) on the clean town turn. At the glass reveal the severe excess
fell from 25 to 14. Keep this path opt-in.

## Midpoint checks after the first repeated-rail trial

Three narrow changes improve the opt-in worker in the 60 Hz comparison
above. The inputs are post-reconstruction colors. The worker does not
receive object IDs, the target image or compositor history.

* A marginal local fit on a soft edge can win consistently without
  clearing the four-level margin on half the samples. On a complete tie
  of the rounded addresses, keep the 24-vote test. Also accept
  16 clear wins when at least 32 of the 48 RGB taps improve strictly
  and have residuals of at most nine. In either case the clipped RGB
  error must fall by more than half. Flat ties give no support. The town
  turn at 1080p had 22 clear wins and 33 close improvements with
  residuals totaling 331 against 849.
* A changing grating can fool the strong stroke test at a rim or
  border. Look for a common crest changing by at least eight levels
  over four quarter-grid samples. Two further parallel ridges at
  eight-pixel spacing must both appear in one view and disappear
  in the other. The camera must move by at least two periods in
  each direction. On the full-resolution images require the two
  camera predictions to beat stationary RGB by over four levels at nine or more
  of 16 sample points and cut the total clipped error by over a
  quarter. This only withholds optional stationary ink. Keep the
  existing overlay exclusion and all core paint.
* A moving fragment can agree with the camera at both endpoints
  while one camera donor becomes hidden in the middle. At 720p the
  local camera won seven of eight luma comparisons at (48, 672).
  Its midpoint donors disagreed by 116 levels. In the top left
  quarter-grid sample the candidate object matched the endpoints to
  within two and four levels. Keep the ordinary pixel test when the
  observations differ by at most 12, support the object in both
  directions and the camera donors sit at least 32 levels on opposite
  sides of those observations. This narrows the optional local veto
  without forcing new paint or changing donor visibility.

Against `d9759e6a` the 82 reconstructed 60 Hz targets changed in four
places. RGB values below are sums of absolute errors over all channels.
The temporal column includes the difference in generated-to-generated
residuals at both adjacent transitions. Negative numbers are better.

| Town input | Height | Time | RGB change | Severe pixel change | Temporal change |
|---|---:|---:|---:|---:|---:|
| Clean | 720 | 15½ | −2,599 | −12 | −5,026 |
| Clean | 1080 | 15½ | −2,881 | 0 | −5,330 |
| Edited layer | 1080 | 18½ | −2,789 | −13 | −828 |
| Faint layer | 1080 | 18½ | −2,743 | −13 | −440 |

The last two are the same view under two artificial layers. Each
increased the incoming temporal error slightly, by 31 and 229
respectively. The outgoing improvements were larger. Removing ink
where the two midpoint donors simply agree proved unsafe. In a separate
diagnostic on the previous worker, requiring donor RGB agreement within
nine, endpoint disagreement over 24 and a gap of at least 64 from
both donors would have added 74 severe pixels on balance and worsened
13 targets by RGB or severity. The foreground test needs independent
evidence of a moving pattern.

Compared with the original mode 70 the 82 targets contain 46 RGB wins,
ten RGB losses and 11 worse targets by RGB or severity. The largest
local increase is now 0.731 levels in the 32×32 window at (448, 672)
on the faint layer at 17½. The net decrease of 837,367 severe pixels
includes 835,877 from the slats and disappearing-graphic tests.
On the 36 ordinary forest and town examples, 20 improved and four
worsened in RGB, with 1,155 fewer severe pixels in total. The small
number of subjects, reused camera paths and remaining local costs
all support keeping this an opt-in trial.

We repeated the same five groups against the first repeated-rail
trial. The four examples above and the reverse of the clean 1080
turn were the only changes in 6,238 target evaluations. The reverse
pair also saved 2,881 RGB error units. No change increased total RGB
error in a 32×32 test window or created a new severe pixel. These
tests reuse earlier material.

As a separate check we placed a stationary 24-pixel-high stripe
at (1016, 800) across the suspect region in the 1080 slats, edited
and faint sequences. We used widths of one to five and eight pixels,
50%, 87.5% and 100% opacity, with fixed, ramping, switching or
flashing colors. All 648 midpoints had identical pixels and cut
flags before and after. This probes one position over three times
on the same underlying scene. It does not rule out a changing
graphic that looks like another slat.

The focused checks in `check_evidence.cpp` exercise the soft vote
boundaries, both axes and contrast polarities, missing ridges, a
held graphic, full-resolution disagreement, the last scanline and
the two-sided reveal check. Both resolutions passed under address
and undefined-behavior sanitizers and on v73 and v81 simulators.
