# Judging a temporal resolve against a known-correct picture

This page is the record of the bench and of what it decided. For how the accumulator works, with drawings, read
[How ZeroSR adds up frames](../TEMPORAL.md) first.

For the continuous models see [training the history filter](TRAINING.md)
and [the comparison with Zero Lab 13](../measurements/ZERO13.md).

The optional `post_motion=1` trial reprojects the last three original
colours. A small network estimates screen overlays at quarter width and
height. A single compute group fits an eight-parameter displacement from
the compositor's tiles. For a missing stroke the current shade must be
quiet, the fit must be coherent across intervals and two older samples
must support the stroke. The moving colour correction only affects the
display. The sign, phase, cycle and screen checks still matter.
The trial takes no engine velocity, depth or UI input.

Run `python3 verify_post.py STOCK_CHAIN TEST_CHAIN SCENE` with a 720p
RGSS4 input of at least 24 frames. The check compares 1080p bytes,
resubmission and eleven unsupported settings. Build either executable
with `build_chain.sh`. `ZERO_POST_MOTION=1` changes the test build's
default. A command-line setting wins. In a requested replay,
`post_motion_sources` counts distinct source draws that reached the
extra resolve after a complete cycle. It cannot establish how many
pixels changed, whether the source labels were correct or what scanned
out. Explicitly compare a centered control, late labels, moving wires,
text changes and a prefiltered image. Keep results for each input type.

With `state=FILE`, the host replay saves one fixed-size record per
input. Keep stderr with the file. Each `state_frame` row gives the
zero-based record index, frame label, phase, and four flags in order.

| Flag | What a value of 1 establishes |
|---|---|
| Submitted | The replay submitted this input. A simulated drop repeats the display and emits an all-zero state record. |
| Voted | A fresh phase vote and half-resolution pass ran. Without this flag every plane is zero, including on a repaint or while reacquiring lock. |
| Motion | A predecessor was available and the search ran. Require this flag before evaluating flow. A first vote has half-resolution data and four zero tile planes. |
| Post | This new motion sample reached the post resolve. It may still have a wrong phase or a poor match. |

For input dimensions `W×H`, half dimensions round up. The first four
planes are RGBA16F at the half dimensions divided by eight, rounded up.
They hold smoothed, coarse, picked and refined motion. The next three
planes are half-sized flow (RG16F), box (RGBA8) and base (RG16F).
Index by record number even if frame labels repeat or skip. Discard
timings from state readbacks.

Game captures cannot say whether a resolve is right: there is no reference, and the in-line dump breaks the
pacing the resolve depends on. This bench renders scenes whose correct output is known, feeds the compositor's
real chain exactly what a game would, and scores the result by class of content.

| File | Purpose |
|---|---|
| `textures.py` | Procedural leaf cards, surfaces and a glyph atlas (no game art) |
| `render.cpp` | `forest` and `town` scenes at rest, panning, turning, walking, stop-go and cut. Writes the jittered one-sample input, its labels, the supersampled truth, true motion and content classes |
| `chain_replay.c`, `build_chain.sh`, `run_chain.sh` | The compositor's own effects chain over such a stream, from the working tree or a commit that has the accumulator. `lead=N` labels every picture N frames too new; `slip=AT:N` changes that lag at frame AT; `stock=N:PCT` shows DroidDeck's own filter N instead |
| `chain.sh`, `regen.sh` | Rebuild the accumulator shaders and the chain from the working tree and replay every sequence; `regen.sh` does the shaders alone |
| `baselines.sh` | The arms a candidate is held against. `spat` (jitter off, spatial only) is the floor |
| `score.cpp`, `score.py` | Error, flicker along the true motion, and in-phase detail, per class |
| `ratio.py` | One output size from 21 source sizes: DroidDeck's own filters, ZeroSR's networks and the accumulator. Shows whether some sizes are treated better than their neighbours |
| [`trial_bank.py`, `trial_surface.py`, `trial_view.py`](../measurements/RATIOS.md) | Compare two continuous GPU and NPU pairs with Full on identical camera paths. Measure grid and grain against the reference and pack the RGB pictures for remote inspection. |
| `still.py` | Ten seconds of a still picture: does the resolve settle, and on the truth's texture? |
| `slip.py` | Count wrong phases after a hitch at frame 18, or from the first vote when starting with an incorrect label (`--initial`) |
| `hitches.py` | Replay repeated and skipped pictures, check the jitter decisions and score the result against the original timeline |
| `tint.py` | Whether a picture that stands still keeps its colour |
| `real.py`, `smear.py`, `recorded.py` | Paired single-sample and jittered replays of recorded game footage, tile scores and audited readbacks |
| `camera_burst.py`, `camera_samples.py` | Compare a reconstruction with later samples at the recorded camera offsets on stationary tiles |
| `surface_tiles.py`, `surface_chart.py` | Check quiet backgrounds and repeated grid patterns alongside real detail |
| `camera_truth.py`, `camera_pairs.py`, `camera_controls.py` | Check how well these comparisons predict [1080p quality](../measurements/CAMERA.md) with and without projection shifts |
| `look.py` | The same crop from several arms beside the truth |
| `proto.cpp`, `proto/`, `try.sh` | A resolve tried in OpenGL before it is moved to the compositor, with the renderer's own motion |

A replay must call `vkp_effects_input_submitted` after each submission. Without it the hook takes every recording
for a discarded one, never locks, and shows the spatial path under a temporal name.

### Surface visibility and replay inputs

The center sample in a new render gives a class and a 32-bit surface number.
The triangles of one leaf share an ID. Other cards, box faces, wires and glyph
positions have their own. Transparent glyph texels leave the underlying
motion and identity intact. The separate coverage image is composited HUD
alpha averaged over the reference samples. It can be nonzero when the center
missed the overlay. Fixed, hidden, blinking and deliberately jittered HUDs
share the same world. The last case uses a centered reference.

The scorer reads both additional planes together. Older captures without
either keep the class-only calculation. A partial pair fails. For a matched
comparison use the same render and match mode in every arm.

| Match | Motion correspondence |
|---|---|
| class | Nearest class agrees, original bilinear interpolation |
| nearest | Nearest surface also agrees, original interpolation |
| support (new default with witnesses) | Same nearest test, renormalize only taps on that surface |
| strict | Every tap with nonzero weight must agree |

Always compare the tracked count with total share. Excluding boundaries can
lower error without improving a single pixel. The visibility section measures
image error and screen-space change of error at all covered pixels, partial
coverage, appearance, alpha change and disappearance. It also separates
in-bounds footprints with no matching previous sample from those with mixed
support. Missing raster support can mean aliasing as well as a reveal.
Severe means absolute luma error of at least 32 on the 0–255 scale.

For integrated comparisons pass `inputs=1`. This keeps the same single-sample
RGBA8 input. The independent truth uses zero LOD bias, float sample colors,
linear-light averaging, linear RGB16F and a final sRGB encode to RGBA8.
The ordinary benchmark keeps its historical averaging. Additional files
are tightly packed, little-endian and top down.

| File | Grid | Contents |
|---|---|---|
| instance.u32, coverage.r8 | output | Center ID and supersampled overlay coverage |
| depth.r32f | input | Reversed infinite depth, 0.05 near, zero sky, near-plane UI |
| motion.rg16f | input | Unjittered previous minus current in input pixels, zero on reset |
| reactive.r8 | input | Composited UI alpha and fully reactive animated texture |
| truth.rgb16f | output | Linear reference before output quantization |

`pattern=halton` uses the ceiling of eight times the squared width ratio.
The labels describe image displacement with positive right and down. Run
`python3 verify_render.py /path/to/render /path/to/textures` to check the
paired inputs and reference. Only color and the phase label go to ZeroSR.
The engine inputs and visibility planes never enter its replay.

The two correction columns in a replay trace act in series. The CPU first
changes the phase of the label. The shader can then change it again. Add
the two rotations modulo four. A CPU correction of 1 and a shader correction
of 3 leave the input unchanged. Two corrections of 1 shift it by two phases.

## Replaying a recording

Run `python3 real.py RECORDING [STEP]` with and without `--single` on
the same directory containing `in.rgba` and `burst.txt`. Both runs undo
the recorded projection offset and produce the same 1280 × 720 reference.
Only the four-phase run adds offsets to the new input. Both default to
852 × 480. Use `--size 961x541`, for example, on both commands to test
an odd size. A single axis can stay at native size. An explicit size
adds a suffix before `_single` and writes `size.txt`. The projection
offsets are always in pixels of the new input. Use the corresponding
size, labels and sampling mode in each chain replay.

For an exact 1.5× host comparison, use `--size 852x480 --crop 1278x720`
in both runs and `out=1278x720` in the replay. A 1280-wide target would
miss Lab 13's specialist. The crop is centered in registered coordinates.
Both images sample the original recording, including the margin for the
Lanczos filter. Only whole-pixel margins are allowed. The suffix
`_to1278x720` distinguishes these inputs. `recorded.py --host` reads
`crop.txt` and checks the reference and readback dimensions.

Run `python3 recorded.py FOLDER CAPTURE STDOUT STDERR` on each generated
folder, passing the RGBA output and both trace files. Add `--temporal`
for four phases, `--npu` for the one-frame delay and final drain, and
`--tail` if the readback starts at source 13. A missing correction,
misaligned frame or incorrect rotation invalidates the run. Report such
failures separately and compare only pairs that passed on both sides.

For full laptop replays, pass `--host` to `recorded.py`. This checks
source order, correction count, lock and phase from the trace without
assuming an HTP response or a clock reading. A precomputed integer
reference uses this mode too. Keep the backend and executable hashes
with the score. The host mode rejects `--npu` and `--tail`. The live and
host modes both read `size.txt` if present. An optional `--size` must
agree with it. Each scored pair needs the same reference hash.

For a stock spatial control such as `stock=4:20` (FSR 1 at 20%),
replay the same centred inputs and use `--host --stock`. This requires
exactly one report of zero Grid dispatches and checks the frame order,
labels and absence of lock. Keep the filter arguments with the results.
The dispatch count alone cannot identify the filter.

The reference is a proxy from a single recorded exposure. Fine texture
and aliasing already in the recording can both earn credit. Screen-space
change measures how much the luma error varies at a fixed pixel between
frames. Only the renderer supplies supersampled truth and surface motion
for the separate motion score.

As a diagnostic, `recorded.py --estimate-motion` also measures how luma
error changes along **estimated** motion. It uses OpenCV DIS (medium)
on the two reference frames in both directions. It tests one site per
2 × 2 block, rotating through the four positions. It excludes borders,
round trips of 0.75 pixels or more and blurred luma differences of eight
levels or more. It compares the current error with the previous error
sampled at the estimated position. The first pair includes frame 13.
Match the reference and correspondence digests across arms and report
the accepted fraction. Occlusions, lighting changes and fast-moving fine
detail can all be underrepresented. Keep the fixed-coordinate score too.

### Scoring repeated and skipped pictures

A timing fault can change which picture arrives under a label. Count
phase errors with `slip.py`. See [phase recovery](../measurements/PHASE.md)
for the schedules and control runs. To measure their effect on image quality,
keep the chain output and score it against the pictures that arrived.
For a rendered sequence, pass `score` an arrival order using
`timeline=order.txt`. Use one zero-based source index per output in
nondecreasing order, including warmup. For example, `0 1 1 3 4` repeats
the second picture and catches up by skipping the third. Use the same
order to select inputs and any precomputed NPU replies. For an
unannounced hitch the labels still advance normally.

```sh
g++ -std=c++17 -O3 -march=native temporal_bench/score.cpp -o "$work/score"
"$work/score" "$original" "$output" "timeline=$work/order.txt" first=14 frames=1
```

Here `original` holds the full reference, IDs and motion vectors. The
RGBA output starts at the first draw. A repeated source has exactly
zero displacement. A one-frame flow cannot cross skipped pictures, so
exclude the transition from the tracked errors and print `null` for
its per-frame motion error. The current image and change at fixed
coordinates still count. With a timeline, `screen` is RMS change in
luma error at a fixed pixel and `tracked` counts samples contributing
to the motion scores. Pair only identical arrival orders. For a fault
beginning on frame 18, use `first=18` to isolate the affected interval
and include frame 17 as its predecessor.

For a paired stress test, start with a 48-frame jittered sequence and
1920 × 1080 truth. Give each scene a zero-based index to vary the start,
delay and time to catch up. Use the same index for all three commands.
For example, for scene 0 at 1147 × 647, run from the ZeroSR directory.

```sh
python3 temporal_bench/hitches.py "$original" 1147x647 0 "$lab13" "$work/score" --grid full
python3 temporal_bench/hitches.py "$original" 1147x647 0 "$chain" "$work/score" --grid any
python3 temporal_bench/hitches.py "$original" 1147x647 0 "$chain" "$work/score" --knots "$responses"
```

`responses` is the contiguous array of 48 RGBA8 knot images computed
on the original inputs at 0% before reordering. The output is one JSON
record per schedule. `normal` checks the baseline. `hold` and `catch`
repeat a frame and recover after one or several draws. `queue` falls
two frames behind in stages. `burst` repeats a frame three times and
then catches up at once. `skip` omits one or two frames. `variable` mixes
advances and repeats. Pass `--event queue` to run just one schedule.
The wrong-vote list starts checking at row 7. Image scoring starts
at row 14 on every schedule, including rows where the phase was wrong.
These are offscreen quality tests with every correction available on time.

Use `--sources` for the [second set of cameras](../measurements/SOURCES.md).
Use the 720p references and run each of the four jittered inputs with
the same camera index. The length comes from the 36 or 48 labels.
`delayed` repeats one picture, catches up after 1–13 draws, then repeats
another. `irregular` varies the delay between zero and three, catching
up by the final four frames. Both schedules use a fixed random seed per
camera and finish on the last original picture.

## What this bench decided (2026-12-21)

ZeroSR had two temporal stages in a row: a four-phase resolve of the last four inputs, then a recursive TSR (V1 to
V6) over its output. They are replaced by **one recursive accumulator at output size** (`jsr_acc*.frag`, `tsr=1`, the
default). It places each jittered input at the position it was sampled at, keeps a sample count per pixel, and falls
back to the spatial picture where the count is low. `tsr=0` still selects the four-phase resolve.

Mean over the nine sequences, lower is better except detail:

| | Error | Flicker | Detail | Foliage error | Foliage flicker |
|---|---|---|---|---|---|
| Spatial only | 7.8 | 6.2 | .57 | 13.0 | 10.4 |
| V6 | 8.0 | 7.7 | .52 | 13.0 | 12.4 |
| Accumulator, first version | 7.3 | 5.2 | .54 | 12.1 | 8.5 |
| Accumulator, a quarter of the GPU time | 7.4 | 5.6 | .54 | 12.1 | 9.1 |
| Accumulator, after Ace Combat 7 (below) | 7.4 | 5.8 | .56 | 12.2 | 9.6 |
| Accumulator, thin things repeat (below) | 7.4 | 5.7 | .56 | 12.2 | 9.4 |
| Accumulator, finer motion (below) | 7.3 | 5.6 | .57 | 12.1 | 9.1 |

**Which phase is shown.** With Grid on the NPU, the compositor labels a picture with the newest frame announced in the ledger,
while the picture shown is one or two frames older. Samples then land up to half a pixel off, which is most of the
foliage fizzle seen in Skyrim, whatever resolve follows. `jsr_acc_phase.frag` finds the lag from the pictures
themselves, from two kinds of evidence. In the frame of a slip, tiles agree with the jump one of the other labels would
leave. If too few did, no tile agrees with anything any more; then the search compares with the last frame alone, and the mean
of all tiles has to follow the pattern from frame to frame, which a walker's bob does not.

Weak spots: grass that moves by itself is softer than the spatial picture, walking through forest keeps less detail
than standing, and HUD error is above the spatial floor (8.4 against 7.4; V6 9.8), as is its flicker (9.2 against 6.3).
Two frames of delay that come at once in the middle of a whip turn are not noticed before it ends.

**A display before a moving world.** What does not change against its own contrast from frame to frame, though the picture is
jittered, is drawn over the scene. `jsr_acc_half.frag` counts that for each source pixel (`moves`) and shows the frame as it is there.

**Thinner than a source pixel.** Seen from behind, the aerial on the back of Ace Combat 7's F/A-18F is less than a source
pixel wide, and each phase of the jitter hits another part of it (83, 143, 144, 116 of 255, over and over). No frame is like the average of the
four, so the misfit test threw the history away in every frame and showed the frame as it came: the aerial flashed at a quarter
of the frame rate, and so did vents, fin lights and pieces of edge. `jsr_acc_half.frag` therefore also asks whether a cell is as
it was four frames ago, at the same phase. Four such frames in a row and the average is trusted, where nothing else moves or where this explains the cell far better than motion does. Changes of more than 8 of 255 from
frame to frame on the aerial: 79 pixels before, none after; on the whole jet a seventh to a third fewer. Trees that pass by smear as
little as before (2.8, 1.4 and 3.1 % against 2.6, 1.2 and 2.8) and keep more detail (.81 to .85 against .77 to .80). What it
cannot help is the haze behind the engines: the game bends the picture there anew in every frame, so nothing repeats.

The first version averaged the last digit of the game's clock into a smudge: at 40 frames a second hundredths repeat every four
frames, too. A display carries no jitter, so its tile seems to move by the jitter's own step, or half of it; such tiles are left
out. A display that repeats every four frames in front of a moving, textured world would still be taken in.

**A still camera.** The accumulator corrects its history only by what it got wrong at the samples. Left alone, that
sharpens a still picture for ever: after ten seconds its finest texture was 1.5 times the truth's, seen in Skyrim as a
mesh on fine edges. A 15 % share of the plain average (`CALM`) ends it within three seconds, at the truth's level.

**Standing still in a real game.** The bench's still scenes did not show this either. In Skyrim, with the camera at rest,
the fast accumulator changed 40 to 50 % more from frame to frame than the slow one (mean step .67 against .48 of 255 at one
spot, .54 against .39 and .51 against .35 at two others): cells of glittering texture preferred a motion of a fraction of a pixel that matched one
phase's glint and not the next one's, so their history was resampled and never settled. While at least half of 40 tiles
spread over the screen stand still, a motion under half an output pixel no longer gets the head start that a larger one
gets. That gives .50, .41 and .38, and the bench loses .1 to .2 of its foliage flicker for it.

**A move too long to find.** The search reaches 76 source pixels a frame, about 114 output pixels at 1.5x, and further
only along last frame's motion. Beyond that, single cells still match something by
chance, and kept a patch of the old ground on a stone (Skyrim, a whip turn over dropped frames; no score showed it). So
`jsr_acc_smooth.frag` tells every cell how badly the tiles around it are explained, in texels: below 1 where motion is found, 2 and more
where it is not.

**Trees that smear in flight (Ace Combat 7, 2026-12-22).** The owner saw crowns run together in motion. None of the rendered scenes showed it, so
`real.py` makes streams with a known answer from recordings of the game. Of the tiles with any detail, 8 to 20 % kept clearly
less of it than the spatial picture; now 1 to 3 %. Four causes, in the order they were found:

1. Motion was searched against the accumulated picture. In haze, where trees differ from their surroundings by 2 or 3 of 255, that picture
   goes soft once a motion is missed, and a soft picture fits "it did not move" best. So it stays soft. The search now compares with the
   last frame as it came; only the last fraction of a pixel is settled against the accumulated picture.
2. Tree crowns have no contrast left at 1/16 size, where the search began. It searches at 1/8 as well, and tiles ask what their neighbours did in the last frame.
3. A match was trusted by the range of colours of the last frames, widened. In dark woods that range is several times the
   contrast, so a wrong match kept 40 % of its weight. While the camera travels, or what is around moves, it is now this frame's own range,
   and less misfit is allowed (loosened since, see *More detail in motion* below). Under a resting camera the old rule holds for what stands still, for there it costs flicker (foliage 4.7 to 6.2).
4. The worst, and also in Labs installed before: a turning jet was taken for a slip of the label. Every tile's motion changes by a pixel or so
   from frame to frame, now and then by a step of the jitter pattern, and as hardly any tile agreed with anything, 8 % of them were enough
   to decide. In two recordings that was 25 of 128 frames, each with 80 % of its detailed tiles lost, a flash of soft picture. The vote now
   expects a turn to go on, allows a tile 15 % more or less of its own way, because games do not keep time, and counts
   evidence against no fewer than 8 % of all tiles. 2 of 128 frames are left. A slip by one frame, the usual
   kind, is still found within 1 to 4 frames; one by two frames now takes up to 8, where it took 1 to 4.

Averages hid all four: over the whole picture the accumulator was better than the spatial picture even then.

**Clouds (2026-12-22).** Ace Combat 7 draws them without jitter, like its HUD. By the label they then seem to move with a pattern of
their own, which is close to that of a slip by one frame. Between cloud layers they are most of the picture and outvoted the jet: a new
false correction in every frame, for seconds. A tile that moves just as something without jitter would now says nothing. In turbulence hardly
any tile agrees with anything, and chance decides; so more evidence is asked for where agreement is rare, and just after a
correction. On sixteen recordings the frames under a wrong phase went from 79, before the changes for this game, to 4 with the label
right, from 96 to 40 with it one frame off and from 108 to 103 with it two off. `smear.py` cannot show this: `real.py` moves the whole picture back by its jitter, so what had
none wobbles in the answer. Do not use it on recordings that are mostly cloud or HUD.

**A lattice in still pictures (Skyrim, 2026-12-22).** The history has eight bits and is rounded with noise. The noise came back
with the jitter every four frames, so a pixel at rest always rounded the same way: after a second a one-pixel pattern stood 1 to 2
steps strong, in every accumulator so far. It now differs in every frame: 1.1 steps became .1, and the finest texture of a still
picture settles on the truth's (.53; it was .57).

**A colder picture at rest (Skyrim, 2026-12-22).** The owner saw the whole scene turn bluer when the camera stopped and greener, as the
game draws it, when it moved. `tint.py` holds four frames of a recording for 64: the mean picture shown was off by R -.91 G -1.53 B +.63 on the Thor, by up
to 1.8 steps of green less magenta in a block, where the spatial picture is within .1. Rock, trees and grass turned violet; flat sky did not. Two causes, found by
changing one thing at a time against a history in full precision:

- Writing a number to an eight-bit target lands about 1/16 of a step low, on the laptop's GPU as on the Thor's. A history that stands for 16 samples adds that up some 22 times.
  Every channel stored sinks, and the two colour differences are among them. The shader now rounds by itself, in full precision, and what it writes is a whole step.
- The noise moved on by the golden ratio every frame, always the same way. With an input that repeats every four frames this kept all channels another .3 low.
  Independent noise does not, but costs grain (.90 against .79 steps) or, one number for the whole picture, a lattice. Now the noise turns round every 21 frames: no
  tint, .72 steps of grain (it was 1.31, tint included), no lattice. Of 1 to 34 frames, 2, 4 and 9 left a pattern.

Leaving the noise out hides the drift, for then a stored number holds on to where it is; that is no cure. The colour differences are now centred on 128, not
between 127 and 128, and small numbers are exact in half precision, so only luma needs full precision. On the Thor: R -.14 G -.06 B +.03. The scores against the
truth did not change, nor did the aerial and the clock of Ace Combat 7.

In the game itself, accumulated less spatial, eight changes back and forth in balanced order: R -1.47 G -1.23 B +.58 before (each +-.04), R +.04 G +.03 B +.07 now. The game has to stand
still for this. In Skyrim the open console does that and leaves the save alone. Unpaused, the evening light moves the whole picture by 25 steps in three minutes, and after two idle minutes the
camera circles: a first attempt that always took the accumulated picture first measured mostly that.

`score.py` averages over the sequences every named arm has: compare means only between runs that cover the same ones.

**More detail in motion (2026-12-22).** The owner noted that a still view gathers far more detail than a moving one. In a pan of 2 output pixels a frame
Zero 05 was in fact behind the spatial picture on walls (error 4.3 against 4.1, detail .59 against .66). What was lost where, stage by stage against the true motion:

1. **The motion was not exact.** After the least-squares steps and the smoothing it was .16 of an output pixel off in the slowest pan, .26 at 2 pixels a frame, .61 in the forest and .65 while walking (medians over tiles).
   A frame has one sample a pixel; the slope of a jagged edge is steep in the wrong places. With both pictures softened by the mean of 2 x 2 texels before the slopes are taken, and with
   the eight tiles around asked as well (`BESIDE`, less the further from here they began), it is .05, .08, .11 and .50. A slightly wider softening, 1 2 1 each way, was tried first; the picture scores the same and it costs .03 ms more.
2. **"Nothing moved" won too often** in cells whose tile moves. Where most of the surroundings move, it now has to fit twice as well.
3. **Trust ended at too small a misfit**, set that strict against the smear in Ace Combat 7 when motion was still wrong. Just loosening it brought the smear back (tiles smeared in a turn: 3.2 to 9 %). What
   tells the two apart is the sign: a jag is off to one side and then the other, a smear to the same side every time. The misfit is therefore also kept with its sign, relative to the local contrast, and averaged
   along the motion (`ODD`; the average is the second channel of `BASE`, the copy of the history's luma at 640 x 360). The plain limit is generous now, the signed one strict, more so with speed.
4. **A new frame** weighs up to .9 instead of .5 in motion while the history is short (`W0_FAST`), and the picture shown is sharpened more in motion, against the softness of resampling (`TRAVEL`). Both go by speed, not by the
   fraction of a pixel: going by the fraction scored the same.

By speed, at the app's sharpness .20, error / flicker / detail. Flicker is `score.py`'s `flick2`, taken after a small blur:

| Sequence | Walls: spatial | Zero 05 | Now | Leaves: spatial | Zero 05 | Now |
|---|---:|---:|---:|---:|---:|---:|
| `town rest` | 4.0/0.4/.67 | 3.4/0.9/.74 | 3.4/0.9/.74 | 12.2/1.9/.60 | 9.3/2.1/.76 | 9.7/2.3/.74 |
| `town pan fps=480`, .5 px | 4.0/2.1/.67 | 3.8/1.6/.64 | 3.5/1.3/.73 | 11.6/7.3/.59 | 10.8/4.8/.57 | 10.4/3.6/.66 |
| `town pan fps=120`, 2 px | 4.1/2.3/.66 | 4.3/2.1/.59 | 3.8/1.6/.66 | 11.7/7.6/.58 | 11.5/6.7/.54 | 11.4/5.6/.56 |
| `forest pan fps=120`, 2 px | 8.3/5.1/.55 | 8.2/4.6/.47 | 7.3/3.0/.58 | 14.2/7.9/.51 | 14.0/7.5/.43 | 12.5/5.2/.51 |
| `town pan`, 8 px | 4.1/2.5/.66 | 4.1/2.1/.61 | 3.9/2.0/.65 | 11.3/8.0/.60 | 10.7/6.8/.60 | 10.5/6.2/.63 |
| `town walk` | 3.7/2.1/.66 | 3.9/2.0/.58 | 3.7/1.8/.62 | 8.8/5.0/.60 | 8.8/4.8/.57 | 8.9/4.7/.59 |
| `forest walk` | 6.7/4.2/.58 | 6.6/3.9/.54 | 6.5/3.7/.55 | 12.7/7.1/.52 | 12.4/6.8/.49 | 12.4/6.6/.48 |

Recorded games (`smear.py`, rms error / share of tiles with less detail than the spatial picture):

| Recording | Zero 05 | Now |
|---|---:|---:|
| Ace Combat 7, in a turn | 2.71 / 3.2 % | 2.62 / 2.2 % |
| Ace Combat 7, low over trees | 2.72 / 2.9 % | 2.64 / 2.7 % |
| Ace Combat 7, level | 2.80 / 1.4 % | 2.70 / 0.8 % |
| Skyrim, walking, two recordings | 7.11 / 0.3 %, 6.78 / 1.8 % | 6.99 / 0.2 %, 6.56 / 0.2 % |
| Skyrim, panning slowly, two recordings | 6.00 / 0 %, 6.90 / 1.4 % | 5.83 / 0 %, 6.88 / 1.2 % |
| Skyrim, panning | 6.39 / 0 % | 6.21 / 0 % |

*Slips* gain most from the finer motion. Frames shown under a wrong phase over 45 streams, with the label right / one / two / three frames too new: 18 / 81 / 185 / 71 before, 21 / 52 / 51 / 57 now. Two rules went with it: what the mean of all tiles says for a slip counts in full only if 40 %
of those that usually agree do so closely (`AGREE`), and the 15 % a tile's way may be longer or shorter (`PACE`) now hold for that mean as well.

*Ace Combat 7's displays*: the aerial is as steady as before. The running clock counts hundredths, so its last digits are new in every frame; they are up to .8 of 255 further from the game's own frame than in Zero 05. Every rule tried that took some of
it back cost more in flicker of walls, leaves or wires.

*The price*: .07 ms a frame, measured in one run with Zero 05. Leaves at rest are a little less exact (9.3 to 9.7), and a HUD before a moving scene flickers more (8.6 to 9.2), for the cells around it now follow the scene.

*What did not help* in the real chain: Catmull-Rom or a history that is not resampled, less forgetting (`LOSS`, `SPD`), and a choice for each cell among the motions of the tiles around it. With the
true motion of the scene fed in, walls are 2 to 5 % closer to the truth than now, leaves and wires up to 12 %.

## Recording a game

`dump_burst=1` with `dump_frames=N` (at most 64) and `dump_dir=` in `compositor.conf` keeps N consecutive inputs in
memory and writes `in.rgba` and `burst.txt` only after the last one, so the pacing is the game's own. The older dump
writes while the game runs and stalls it: a stream recorded that way has labels no game would give.

## Timing on the Thor

Close DroidDeck first. `chain_replay ... loops=12` fills the GPU. With DroidDeck open on the released DD-Turnip v1.8.0 that hung
it, whichever resolve ran: 20 hangs in 6 runs, none in 6 with DroidDeck closed (2026-12-22). DroidDeck now runs a
corrected copy of the driver: 0 hangs in 6 runs with its session open (log 00:28Z). Read the exit code, and compare
`/sys/class/kgsl/kgsl-3d0/snapshot/faultcount` before and after.

Read what a figure contains. `grid=lite` runs the network on the GPU as well; the Thor runs it on the NPU, so `grid=off` is what
ZeroSR costs the GPU there, but for the read of the network's answer. 720p to 1080p, `passes=1`:

| | GPU time a frame |
|---|---|
| Spatial only | 0.34 ms at 615 MHz |
| Accumulator, first version | 4.11 ms at 692 MHz |
| Accumulator at the end of 2026-12-21 | 1.05 ms at 615 MHz |
| Accumulator in Zero 05 | 1.15 ms at 615 MHz (1.13 in an earlier run) |
| Accumulator on 2026-12-22 | 1.22 ms at 615 MHz |
| Accumulator in Zero 08 (2026-12-23) | 1.30 ms at 615 MHz, 1.17 at 692 |

The 1.17 ms are: pyramid .17, motion .30, phase .03, per 2 x 2 source pixels .24, output size .42 ([chart](../TEMPORAL.md#what-it-costs)). Each is
the median over the frames from the twelfth on, and the total is their sum.

What the changes for Ace Combat 7 added was measured over 24 frames of it: 0.93 ms before, 1.01 ms with all of them, most of it the second search, and
1.04 ms with the test for what repeats with the jitter. Compare these three with each other only. They are means from the eighth frame on, and in so short a
stream one or two of those are still spatial, which makes them about .07 too low. `chain_replay` now reports the median frame.

What was learnt of this GPU (Adreno 740 under Turnip): the output-size pass costs by its reads (9 to 28 us each) and the bytes
of its targets, hardly by its arithmetic. A read with a constant offset is slower than one with the place worked out by hand. Small passes
cost by waiting for reads, so neighbours in the target should read neighbours in the source. A pass costs 7 to 16 us before it does
anything. Everything that can be said per 2 x 2 source pixels belongs in the half-size pass.

### Replaying an arbitrary-size scaler

Compare `any` and `zsr20` in `ratio.py` to check the two GPU entry points at
sharpness 20. The current cc7a51d overlay includes mode 9. For an older tree,
apply [`into_chain.py`](../spatial/into_chain.py) to a copy of its patched
`waylandcomp/src` directory. It also accepts a fully patched tree. Bare `zsr` requests 75. A build without mode 9 rejects
that request. The temporal runs must be locked on every scored picture and the
previous one. A short stream or a missing lock fails the run.

Use a fresh work folder for each render setup. `corpus.json` records the renderer
and texture hashes, frame count, `--seed`, output size and aspect adjustment.
Distinct `--tag` suffixes keep different builds side by side in `scores.json`.
Each score records the chain and scorer hashes and their filter arguments.
`detail` is the projection of the output's high frequencies onto the reference's.
Sharpening can increase it beyond 1. Compare it alongside error and motion.

[`phase.py`](../spatial/phase.py) probes individual pixel boundaries at fixed
1080p. A sweep of whole-frame averages alone can miss a seam.


### Qualifying spatial defaults

From the ZeroSR directory, point `cpp` at the patched Android project's
`app/src/main/cpp`. Use a build with the same effects chain for both models.
The optional historical build below uses the original any-ratio shaders.
Leave out its build line and `--previous` in a checkout without that commit.

```sh
work=$(mktemp -d)
sh temporal_bench/build_chain.sh "$cpp" "$work/chain"
sh temporal_bench/build_chain.sh "$cpp" "$work/old" 081230f5
g++ -std=c++17 -O2 temporal_bench/render.cpp -o "$work/render" -lEGL -lGL
g++ -std=c++17 -O3 -march=native temporal_bench/score.cpp -o "$work/score"
g++ -std=c++17 -O3 -march=native -ffp-contract=off spatial/knots_ref.cpp -o "$work/ref"
"$work/ref"
python3 spatial/phase.py "$work/chain" --check --sharp 0 10 20 75 100
python3 spatial/phase.py "$work/chain" --check --reference "$work/ref"
python3 spatial/edges.py "$work/chain" --reference "$work/ref" \
    --previous "$work/old" > "$work/edges.json"
python3 spatial/qualify.py "$work/chain" "$work/render" "$work/score" \
    --reference "$work/ref" --previous "$work/old" --jobs 2 --curves \
    --validation > "$work/full.json"
python3 spatial/comparison.py "$work/full.json" --save "$work/summary.json"
python3 spatial/comparison.py "$work/full.json" --against previous --region foliage
python3 spatial/qualify.py "$work/chain" "$work/render" "$work/score" \
    --reference "$work/ref" --previous "$work/old" --jobs 2 --validation \
    --accumulator > "$work/acc.json"
python3 spatial/comparison.py "$work/acc.json" --save "$work/acc-summary.json"
python3 spatial/neighbors.py "$work/chain" "$work/render" \
    --reference "$work/ref" --previous "$work/old" > "$work/steps.json"
```

Use a Vulkan and EGL host with NumPy. Each camera path has its own texture
seed. Omit `--validation` for the first comparison set. Both sets use the
same renderer. Each clip has 24 frames. Frames 14–23 contribute to the score,
with frame 13 as the previous frame for motion. The raw pass samples each
input pixel once. AA averages each 2 × 2 block of a double-resolution render.
The target is a separate 64-sample render. GPU, FSR 1 and GSR use the
compositor's Vulkan paths. `plain` uses `grid=off`. The separate `base`
uses the new spatial path with its learned correction multiplied by zero.
Each replay checks the number of network draws or matched responses. The NPU run injects the
quantized C++ responses at the normal one-source delay. It drops the first
warmup, drains the last correction and checks frame ownership before scoring.
It assumes complete coverage. Measure startup, actual reply coverage
and timing separately on the device.

To measure the **image cost of missing a reply**, pass `replies=101…`
with `knots=FILE` or `acc_knots=FILE`. Use one digit per input frame.
The first digit controls the first source, displayed on the next draw.
The last controls the drained picture. A zero gives the packet an old
source ID, leaving the timestamp and dimensions correct. The chain
checks the cumulative correction count after each source. Unlike
`drop=N`, every picture still reaches the output. The test does not
delay the compositor, repeat a picture or change the jitter ledger.

[replies.py](replies.py) exercises eleven schedules on one render.
In single-frame mode each displayed frame must match its counterpart
in either the full-coverage or the zero-coverage replay byte for byte.
History in jittered mode can carry the effect into later frames.
Use the same camera index for each input filter and both modes. See
[reply coverage](../measurements/COVERAGE.md) for the registered sweep.

```sh
python3 temporal_bench/replies.py "$chain" "$score" "$stream/in.rgba" \
    "$stream/labels.txt" "$knots" "$stream" --camera 0 --size 640x360 --output 1280x720
```

Add `--jitter` with a four-phase stream and its corresponding unsharpened
knots. The final directory holds the reference `truth.rgba`, `flow.bin`
and `id.bin` from the renderer.

Run `--accumulator` separately to check what the spatial model feeds to
the temporal stage. Each scene uses the same RGSS pattern, a common 20%
display sharpen and no learned sharpening in history. `acc_knots=FILE`
supplies the unsharpened NPU packets. The replay drains the last one with
the next ledger label. From frame 13 through the end, each result must
keep lock and show the expected phase. The `rgss` rows never enter the
unjittered averages.

For a readback of the actual history attachment add `history=FILE`
to a four-phase host replay. Supply a fresh path. Each draw with a
phase vote appends one full output-sized RGBA8 image from the newly
written bank, in draw order. This holds luma, two colour differences
and curvature. The normal output file still holds the display image.
Count the votes before comparing histories. A 40-frame uninterrupted
sequence locks after seven inputs and saves 33 history images. Compare
the traced and untraced display as a control. Discard timings from
either a history or a state trace. A plain single frame, loops, dropped
inputs, stock scalers and the live worker cannot use `history=`.

To compare the Lab 13 NPU path at general sizes, build
[grid_features.cpp](../spatial/grid_features.cpp) with the same compiler
flags as `knots_ref.cpp`. Feed the same BT.709 luma bytes, with arguments
`W H OW OH`. The output holds eight interleaved feature bytes per source
pixel. Use `features=FILE` for a single frame or `acc_features=FILE` for
four phases on a replay built with the release compositor and protocol.
The CPU model runs each quantized convolution and PReLU separately.
The original Vulkan path projects those features to the output size.
Integer rounding can differ on HTP. Keep archived hardware results
separate. Both tools reject the 960 × 540 and 1280 × 720 inputs when
the output is 1920 × 1080. Lab 13 used separate worker graphs for those
two pairs. Its GPU specialized at exact ratios for other targets too.

For the two Lab 13 **NPU specialists**, use the release's original
`plan.txt` and `quant.txt` under `integration/droiddeck-dev/htp_models`
at `dd-zero-13`. [specialist_ref.py](../spatial/specialist_ref.py)
checks both files by digest before calling the ZeroSR repository's
`networks/quantize.py` emulator. Repeating calibration on another host
can change the recorded scales even with identical floating weights.
The input is one BT.709 luma byte per pixel, in scanline order. Fold
each 2 × 2 block into four channels, repeat the edge at each of six
convolutions, and unfold the 9 or 16 residual channels into a 1080p
R8 image. Use NumPy and Pillow. Keep the release compositor and
protocol when building the replay with the current harness.

~~~sh
python3 spatial/specialist_ref.py "$models/zerosr20" < "$work/y540" > "$work/r8"
"$lab13" "$work/in.rgba" "$work/labels.txt" "$work/shown" \
    size=960x540 out=1920x1080 sharp=0.20 residuals="$work/r8"
~~~

Use `zerosr15` for 1280 × 720. For jitter, generate residuals from
the shifted source and change the last argument to `acc_residuals=`.
Both options check the specialist geometry and drain the last response.
No HTP timing is measured.

To retain the original 720p recording detail while exercising the 1080p
paths, [specialist_window.py](specialist_window.py) reflects the input
outside the registered region. Use the same padding and crop for each
model, and derive luma from the padded source. In this example, the
reference is the 1278 × 720 centre crop from `real.py`. For a full
1280 × 720 reference, replace 852x480 with 640x360.

~~~sh
python3 temporal_bench/specialist_window.py 852x480 < "$stream/in.rgba" > "$work/in.rgba"
# Run the 1280 x 720 to 1920 x 1080 chain here, writing "$work/shown".
python3 temporal_bench/specialist_window.py 852x480 --extract < "$work/shown" > "$work/region"
~~~

For a separate stress test at 1280 × 720, run
`python3 temporal_bench/slip.py --grid any ROOT CHAIN` or use
`--grid full` with the older GPU model. Both use 20% sharpening.
The default without `--grid` tests the accumulator alone as before.
The first column counts wrong votes from the first lock. Each other
column starts with the first changed label at frame 18. VOTES gives
the denominator for each column. The default search skips recordings
that end before the slip. Use `--at 12` or `--at 23` to move the change,
or `--initial` to start misaligned. A separate `--drop 7` run withholds
every nonzero multiple of seven in the original frame numbers, keeping
the correct phase on all the others. Its single column counts mistakes
from the first vote. The replay must report the expected frame and label
in order, even when the recording starts at a nonzero index.

Test for false repeats when only part of the image updates. This
keeps every label and picture in order. It counts from the first
phase vote, including any warm-up errors. Use NumPy and a 1280 × 720
stream. Allow temporary space for one clip per active replay.

```sh
for w in $(seq 1 10); do
    python3 temporal_bench/slip.py --grid any --window "$w" ROOT CHAIN -- seq/forest_pan
done
```

Windows 1–5 show a moving patch of increasing radius. Windows 6 and
7 expose horizontal or vertical strips. Window 8 shows a wide band in
the middle, 9 the left quarter, and 10 a lattice of strips. In these ten tests
an even number freezes the rest of the image on the first frame. An
odd number fills the surroundings with dark grey.

Combine a partial view with a known slip to check that suppressing
false corrections still permits recovery. Windows 11, 12 and 14 cover
increasing fractions of a frozen frame. Window 13 shows a central
rectangle on dark grey. The first four result columns start at the
slip. The last two give the number of votes and wrong phases before it.
Omit `--window-lead` to score every vote against an unchanged ledger.

```sh
python3 temporal_bench/slip.py --grid any --window 11 --window-lead 1 --at 18 ROOT CHAIN -- seq/forest_pan
```

To keep the original labels and change which picture arrives, use
`--pictures` on 1280 × 720 clips. This tests a change the detector
cannot see in the ledger. For example, at zero-based row 16,

```sh
python3 temporal_bench/slip.py --grid any --at 16 --pictures skip ROOT CHAIN
```

`repeat` delays pictures one frame from that point forward. `double`
holds the same picture twice, leaving a two-frame delay. `skip` and
`skip2` miss one or two pictures, shortening the stream. `hold` repeats
just once and catches up on the next frame. `catch` catches up after
six frames. `queue` delays pictures by one, two, one and finally zero
frames at offsets 0, 5, 10 and 13. These tests use one temporary copy
per job. Allow space for the longest clip per `THOR_JOBS` slot.

The expected correction is the phase of the selected picture minus the
phase of its submitted label, modulo four. The columns count votes and
errors from the event, errors remaining after the first six affected
inputs and streams ending on the wrong phase. The denominator can
change between events. Use the same streams and event for each chain.

Add `--grid-full` to either `qualify.py` run to include Grid Full.
Use `--against full` in `comparison.py` to see its differences from
the other methods. The [Grid Full check](../measurements/SPATIAL.md#grid-full-at-the-exact-ratios)
also ran `--validation --grid-full --sizes 959x540 961x540 1279x720 1281x720`
without the accumulator. Match the seed, frame count, executable hashes
and scores for the common methods before comparing separate runs.

For the 16 additional motion tests replace `--validation` with
`--motion-set`. Each path fixes its own texture seed, render size and camera
rate. Omit `--sizes`. The 32-frame clips score frames 14–31, including a
cut, stops and starts, and cases that scale only one axis. The rate
controls the camera step per frame. It is independent of replay speed.
Use `--motion-set --accumulator --grid-full` for four-phase jitter and a
second run without `--accumulator` for the raw and AA controls.

Use `--stress-set` in place of `--motion-set` for 24 independent clips
of 48 frames each. Each stop-and-go sequence has 16 stationary camera
frames, then resumes motion. The cases include cuts, odd dimensions,
one-pixel changes and enlargement around 4×. Frames 14–47 count.
Spatial tests now default to 0% sharpening on both processors. Pass
`--gpu 10` to repeat the earlier single-frame calibration. The default
for both single-frame routes is 0%. For earlier GPU captures made with
`stock=9:10`, also pass `--gpu 10` to `geometry.py` or `settling.py score`.

Add `--coverage` to the accumulator command for a separate `rgss_aa` run.
This pairs jitter with 2 × 2 coverage. The renderer doubles *both* axes
and the offset on each axis. Check the sequence and divide the offsets
by two when averaging each four samples into one. This keeps the same
phase in source pixels as the ordinary jittered input. Compare `rgss_aa`
with `aa` to isolate the effect of jitter on smoothed inputs. Mixing
the two jittered modes in one mean can hide regressions on either.

`neighbors.py` changes one input dimension by one pixel at a time,
holding the scene, camera, animation step and output fixed. Each five-size
sweep passes through 960 × 540 or 1280 × 720. The four pairs in each row
report RMS and 99th percentile of absolute change in eight-bit luma.
Compare the two middle steps, which touch the exact ratio, to the outer
steps. Changes in scene sampling affect all four. Run this separately
from the phase chart, which isolates decoder seams. The NPU numbers
describe fully prepared graphs at each size. Add `--grid-full` to include
the larger legacy GPU model. Add `--accumulator` for RGSS. By default that
renders 18 frames and compares frames 14 through 17, one complete cycle.
The replay checks the source order, actual phase and number of completed
corrections. Each size has its own history. Use the [resize test](#npu-recovery-after-resizing)
for live changes of size.

The separate `edges.py` chart keeps line and glyph sizes fixed in a 480 × 288
output. It compares one or 16 samples per input pixel against a 144-sample
target. The two gray levels leave room to detect ringing. For each of four
bands it reports RMS error, the largest excursion beyond either input level
and the 99th percentile of that excursion across all measured pixels.

Each scene and size carries equal weight in the report. A change of −5 in
error means 5% lower luma RMS against that baseline, averaged per case.
Motion uses the RMS change of blurred reconstruction error after aligning
the previous frame with reference motion and rejecting object-ID mismatches.
Detail is reported as 100 times the change in projection. The optional
sharpness curves compare error and motion at the other filter's detail
level. Only a unique crossing of adjacent slider samples counts. FSR 1
skips its sharpening pass at zero, so the comparison never interpolates
between zero and one. Read the number of crossings alongside each estimate.

Both `qualify.py` and `transfer.py` accept `--curves` for GPU and FSR 1.
With `--previous`, the same switch also samples the old GPU chain at the
same slider positions, including zero. Compare both at zero as well as
at their presets. The same slider number can produce different contrast.
Add `--npu-curves --reference "$work/ref"` to sample the NPU at 0, 5, 10,
20, 40, 60, 80 and 100. Each new NPU sharpness setting requires a fresh
integer inference pass because the worker folds the setting into its filters.
The reference measures the picture when the correct reply is available.
Measure delivery separately with the live worker and `cadence.py`.

For a separate check on already rendered pictures, pass raw RGBA8 streams to
`spatial/transfer.py`. Each stream contributes its first, middle and last
picture. The default target size is 1280 × 720. Use `--out` for other sizes.

```sh
python3 spatial/transfer.py "$work/chain" "$archive"/*/in.rgba \
    --reference "$work/ref" --previous "$work/old" --sizes 852x480 1024x576
python3 spatial/transfer.py "$work/chain" "$archive"/*/in.rgba \
    --reference "$work/ref" --previous "$work/old" --sizes 640x360 769x433 --point
```

This test integrates the exact area of each input pixel. With `--point` it
samples the centre using bilinear interpolation. It reports pooled RMS in
luma and RGB, high-frequency luma error and detail projection. The last
two use the same pair of binomial blurs as the motion scorer, excluding
the two-pixel border. These reductions test how the filters handle soft
or high-frequency source pictures. They cannot reproduce the game's
choice of mip levels, camera motion or antialiasing at a lower resolution.

#### Changes between captures and a known camera move

For ordered inputs, add `--changes`. Keep separate sequences in separate
files. The [archive comparison](../measurements/SPATIAL.md#archived-game-sequences)
uses eight 1280 × 720 RGBA8 streams in bytewise folder-name order.

```sh
export LC_ALL=C
python3 spatial/transfer.py "$work/chain" "$archive"/*/in.rgba \
    --reference "$work/ref" --previous "$work/old" --changes --curves --npu-curves \
    --sizes 640x360 853x480 1024x576 1152x648
python3 spatial/transfer.py "$work/chain" "$archive"/*/in.rgba \
    --reference "$work/ref" --previous "$work/old" --changes --curves --npu-curves \
    --point --sizes 769x433 853x480
```

Each input contributes one row per method and size. The first two
numbers measure the whole recorded clip. They give the luma error and
the RMS change in that error from one saved frame to the next. The
latter uses a separable 1:2:1 blur and compares the same screen pixels.
It includes any changes in the scene and does not estimate optical flow.

The last two numbers use seven copies of the middle frame, displaced
by zero to six output pixels in both axes **before** downsampling.
After reconstruction the scorer follows the same patch exactly.
The common crop excludes wrapping and filter edges. A constant error
on the patch scores zero change even as it moves. No measurement
crosses a clip boundary or mixes the recorded and shifted frames.

### Replaying with an explicit Vulkan driver

Set `REPLAY_DRIVER=1` when building to use the same driver selection as
[the GPU check](../app/gpu/README.md). The default build still links
Vulkan directly. The optional build dispatches all calls through one
loader, including timestamp queries and shutdown. It reports the driver
ID and GPU on stderr. An invalid profile request aborts before replay.

On Linux run `python3 temporal_bench/verify_driver.py "$cpp" "$clip"`
from the ZeroSR directory. Use a 720p RGSS clip of at least 16 frames
with `in.rgba` and `labels.txt`. The test compares the two 1080p outputs
byte for byte and checks that four invalid driver requests fail. Select
one Vulkan device for both runs.

On Android use matching arm64 adrenotools libraries and headers from
the patched build. For example, with an NDK compiler in `CC` and the
adrenotools build folder in `adreno`, run on the host

```sh
libs="$adreno/libadrenotools.a $adreno/lib/linkernsbypass/liblinkernsbypass.a"
LIVE_REPLAY=1 REPLAY_DRIVER=1 CC="$CC" \
VULKAN="$libs -ldl -lc++_static -lc++abi -lunwind -llog -landroid -latomic -Wl,--exclude-libs,ALL -DVKP_KNOT_IMPORT -DVKP_KNOT_TIMELINE" \
  sh temporal_bench/build_chain.sh "$cpp" "$work/chain"
```

Use paths without spaces in the linker flags. In an isolated test
directory, leave `ZPROFILE`, `ZLIBRARY` and `ZHOOKS` unset for the platform
driver. For Turnip set all three to the absolute profile directory, the
driver file name and the absolute native library directory. Verify the
profile hash, hook libraries and dependencies first. The two hooks from
an APK can depend on its `libc++_shared.so`. A Turnip run must report
driver ID 18. Check the worker and picture separately. A successful
loader test says nothing about the number of frames presented.

### Matching a physical readback to the source

Use `readback.py` for a fixed size with the live replay build. It checks the
frame numbers, correction counters, worker exit and the source of **each**
displayed NPU correction. For RGSS it also requires uninterrupted lock and
a matching phase rotation over the measured frames. Use the same seed,
camera, input, labels and 1920 × 1080 target for every method.

For a 24-frame stream run the GPU with the 24 original labels. For the
buffered NPU path append a 25th label numbered 24 with the first phase
and offset. The replay cycles back to the first input. That submission
drains source 23. Keep the original 24 labels with the reference files.

```sh
# On the test device, in the isolated replay directory
cp labels.txt drain.txt
awk 'NR == 1 {print 24, $2, $3, $4}' labels.txt >> drain.txt
./chain in.rgba labels.txt gpu.rgba size=1280x720 grid=any temporal=1 sharp=.20 >gpu.out 2>gpu.err
ZWORKER=./zsr_npud ./chain in.rgba drain.txt npu.rgba size=1280x720 grid=npu \
    npu_knots=1 npu_sync=0 temporal=1 sharp=.20 >npu.out 2>npu.err
# On the host, after copying the outputs and traces back
python3 temporal_bench/readback.py "$scene" gpu.rgba gpu.out gpu.err "$score" --temporal
python3 temporal_bench/readback.py "$scene" npu.rgba npu.out npu.err "$score" --temporal --npu
```

The scores cover sources 14–23 and use source 13 for the first motion
difference. To transfer only those 11 frames, skip 13 GPU outputs or 14
NPU outputs and add `--tail`. The reported hash covers the same 11 images
either way. For spatial tests use the unjittered renderer, `temporal=0`,
the appropriate sharpening and omit `--temporal`.

### Checking a recorded projection against later samples

An existing burst needs a 1280 × 720 `in.rgba` and the corresponding
`burst.txt` with at least 32 consecutive RGSS4 draws. Keep it private.
The screen looks for repeated, phase-sensitive tiles before any replay.
It can reject a whole clip. Use a host replay binary, a new directory
for each run and absolute paths for the binary and the archive.

```sh
work=$(mktemp -d)
python3 temporal_bench/camera_burst.py "$archive" --size 1136x639 --temporal --prepare "$work/input"
(cd "$work" && "$chain" input/in.rgba input/labels.txt shown.rgba size=1136x639 \
    out=1920x1080 grid=any temporal=1 sharp=0.20 >trace.txt 2>log.txt)
python3 temporal_bench/camera_burst.py "$archive" --size 1136x639 --temporal \
    --score "$work/shown.rgba" "$work/trace.txt" "$work/log.txt"
```

For the spatial control omit both `--temporal` flags, use `temporal=0`
and set the appropriate spatial sharpening. Both runs receive the same
original pixels, which already contain projection offsets. Only the
temporal run sees the offsets. The continuous NPU control uses a matched
packet stream for these 23 inputs and `--route knot`. The two Lab 13
worker formats take `--route residual` or `--route feature`.

The scorer checks the trace, the number of corrections, the packet
format and the output length. Match the printed source, mask and held
sample hashes across runs. These errors measure agreement with the
camera on selected tiles. Use a supersampled reference to judge actual
high-resolution image error.

#### Checking quiet regions and grid patterns

Pass `--surfaces` with `--score` above. This selects a second set of
regions from the last eight replay inputs alone. Require the same
`surfaces.source` and `surfaces.mask` for each candidate. Selection fits
a plane to the source samples in each 12 × 12 output tile and removes
the expected shift from its intercept. The three groups cover quiet
textures, repeatable brightness changes between phases and nearly
flat controls. They may overlap.

Each row starts with a tile count. For each remaining column, sum its
values across clips, divide by the pooled tile count and take the square
root. Skip empty groups. In order, these measure high-frequency luma,
the part aligned with the source grid, adjacent frame change,
high-frequency red minus blue and change across a four-frame cycle.
All use a 0–255 scale. Some real detail can also have the grid frequency.

Use the synthetic chart to distinguish removal of grain from loss of
detail. It needs only host replay tools. Run each command with and
without `--temporal`. Supply the matching Lab 13 host build for each mode.

```sh
python3 temporal_bench/surface_chart.py "$chain" --temporal
python3 temporal_bench/surface_chart.py "$chain" --worker "$reference" --temporal
python3 temporal_bench/surface_chart.py "$lab13" --full --temporal
```

Each size gives four rows of four patches. The rows test brightness shifts
between phases, independent noise, faint lines and stronger lines. For
each patch the fields are image RMS error, high-pass RMS error, frame
change, red minus blue high-pass amplitude, gain along true detail and
remaining high-pass RMS. Gain should approach one on the two detail
rows. It is unused on the others. The fixed reference integrates the
sinusoids over an output pixel. These tests do not time any hardware.

#### Projection stops while the phase record advances

Build the current `chain_replay` and pass the same executable to both
arms. This test enables `post_motion` only on the trial arm. It reads the
controller votes with `evidence=1`. Use a new result path each time.

```sh
python3 temporal_bench/projection_changes.py "$chain" "$run/projection.json"
python3 temporal_bench/projection_changes.py "$chain" "$run/odd.json" --size 454 255
```

The 44 draws cover a chart, two oppositely moving layers with fixed
UI, the same pan with a symmetric source filter, and a camera stop.
`present` and `absent` keep the projection on and off with identical
labels. `lost` and `restored` change it on picture 22. `late` advances
the record by one while keeping the picture sequence. `off` uses
centred pictures and zero offsets. It requires byte-identical displays
and zero motion-trial draws. No target, geometry or change flag goes
to the resolver.

The character strip covers pictures 14 through 43. A dot means the
trial was ineligible, `+` means ordinary trial processing and `c`
means the controller selected the centred fallback. A trial draw
alone does not establish whether a particular pixel used history.
The JSON retains every measured picture, including ineligible ones.
It gives RGB MAE and MSE in eight-bit codes and counts pixels with
at least one channel wrong by 64 or more. The twelve per-source
values are three RGBA16F texels. They hold the sharp-input weight,
axial and cross ratios and a valid bit, then the fallback, averaged
vote, consecutive age and current vote, then observed offset and
its difference from the last offset. The extra readback is for
diagnosis only. Use an uninstrumented run for timing.

#### Motion and light at the phase frequency

Run the paired motion chart on each temporal build, then repeat with
`--lights`. Use a Lab 13 Full control with the labelled four-phase order.

```sh
python3 temporal_bench/phase_motion.py "$chain"
python3 temporal_bench/phase_motion.py "$chain" --worker "$reference"
python3 temporal_bench/phase_motion.py "$lab13" --full
```

Each command reports four source sizes and 12 cells per size. The first
chart includes a wire, a reveal, a moving colour edge with unchanged
green, a fixed crosshair, a camera pan and weak texture. At 2× the
`bias` and `pulse` cells give the same local input pixels. Only the
pulse target actually changes brightness. Always read both errors.
The second chart gives genuine light changes at 12 periods in draws.
Textured borders outside the scoring area provide independent evidence
of the projection shift. Both runs reject incorrect phase rotation,
incomplete dispatch or missing worker responses.

Compare the last 30 of 44 draws with simultaneous targets sampled at
output pixel centres. Each row gives RMS error in luma, adjacent luma
change, high-pass luma and red minus blue, then luma error just after
drops of more than 12 levels (zero for an empty mask) and the largest
frame-pair RMS error in luma change. Units are 8-bit levels. The JSON
also binds input, labels, targets, worker replies when used, displayed
pixels and executables by SHA-256.

Use `--pulses` for a second set of sizes with an independent initial
phase per cell and size. Each row identifies the period in draws and
amplitude in 8-bit levels. Use `--drift` to add a fixed unwanted offset
at each phase and six levels of independent noise. Its last six cells
also have a true slow brightness change. Rows give the ramp flag and
the standard deviation of the noise before rounding. These tests use
a textured surround outside the scoring inset to separate camera
alignment from lighting. See the [R4 measurements](../measurements/PLACEMENT.md#keeping-real-light-changes).

The [point chart](point_chart.py) gives each bright or dark spot a known
position, width, motion and blink schedule. [R6](../measurements/EXTINCTION.md)
compares its peak after the light goes out and when it returns. To
check both the chart and the linked recordings, follow the
[verification steps](../measurements/EXTINCTION.md#verification).

Use [sparse_phase.py](sparse_phase.py) to remove the textured borders
and leave the phase detector in control. It also tests six kinds of
small moving or stationary objects at four sizes. Each object uses
correct labels first, then shifts of one, two and three starting on
zero-based draw 17. Every run has 44 draws, including seven to lock.
The report keeps each net CPU plus shader rotation. A wrong decision
after a shift counts even if the filter recovers later.

~~~sh
python3 temporal_bench/sparse_phase.py "$work/chain" > "$work/sparse-run.json"
python3 temporal_bench/sparse_phase.py --summary measurements/evidence/temporal/sparse-26.json
~~~

The second command recomputes the [paired results](../measurements/PHASE.md#light-without-a-textured-border).
It reports pre-shift mistakes separately and scores the unframed
charts against simultaneous targets, including alignment failures.

#### Calibrating the sample check

The renderer's `snapshot=1` holds scene time at frame zero. It adds
the input projection offset to each supersample of the world, leaving
the HUD alone. Use the projected reference for each spatial output.
The accumulated output instead aims at the centred `pattern=off`
reference. The auxiliary flow does not describe the projection shift.
Keep this option off for the ordinary motion benchmarks.

```sh
"$render" "$tex" "$work/phases" town rest 4 seed=58308 wind=0 snapshot=1 \
    in=1280x720 out=1920x1080 pattern=rgss spp=64
"$render" "$tex" "$work/centre" town rest 1 seed=58308 wind=0 snapshot=1 \
    in=1280x720 out=1920x1080 pattern=off spp=64
```

For a five-frame spatial replay concatenate the four phase inputs and
the centred input. Use five zero-offset labels. For a temporal replay
repeat the four inputs in phase order for 23 draws, starting at phase
zero. In both cases use `camera_samples.replay_labels(0, temporal)`
truncated to the replay length. Check the order, lock and matched count
before scoring. Feed the original four inputs to the scorer.

```sh
python3 temporal_bench/camera_truth.py "$work/phases/in.rgba" \
    "$work/phases/truth.rgba" "$work/centre/truth.rgba" "$output" --size 1280x720
```

Add `--temporal` for the 23-frame output. `image` compares four
reconstructed images to their high-resolution targets, `masked`
restricts this comparison to the selected tiles, and `plain` measures
the genuine unjittered single frame. The separate Lanczos and bilinear
columns measure agreement with low-resolution camera observations.

### Comparing the networks and the effect of jitter

From the ZeroSR directory, these commands read saved scores offline.

```sh
data=measurements/evidence/temporal
run=$data/continuous-26.json
python3 spatial/paired.py "$run" --host --groups core --against full
python3 spatial/paired.py "$run" --host --groups core --against single
python3 spatial/paired.py "$run" --host --groups core --routes gpu --against isolated_full
python3 spatial/paired.py "$run" --host --device-baseline "$data/lab13-device.json" --routes gpu npu full --each
```

The first two compare the whole pipeline to Lab 13 Grid Full and then
each jittered route to its own single-frame output. The coverage pairs
are separate. The third passes the old R8 correction and the new GPU
correction through a common reconstruction. Use `isolated_base` to
remove the correction. Only the core set has these controls.

The last command joins the **measured Lab 13 baseline** to the laptop
run. Each device sequence needs a unique host match at the same size,
with identical source pixels, labels, truth, motion, surface IDs and
scored frames. Group names and seed prefixes may differ. The report
uses the device groups. The Full vs Full row gives a cross-platform
check on the old shader. The new NPU column is an integer reference.
This comparison cannot measure HTP response time or delivery.

### Checking structure and colour independently

After the source and phase audit, use its **tail** hash and the SHA-256 of
the complete reference from the same run. With NumPy and OpenCV installed,
run this on the 11-frame capture, or use 1280 720 for a recorded clip.

```sh
python3 temporal_bench/structure.py "$scene/truth.rgba" tail.rgba 1920 1080 \
  --truth-sha256 "$reference_digest" --tail-sha256 "$audited_output_digest"
```

The command verifies both files, skips the predecessor and includes the
last source. SSIM averages full-resolution 11 × 11 Gaussian windows with
σ = 1.5 and population moments. It uses 0.299 R + 0.587 G + 0.114 B on
8-bit values, K1 = 0.01 and K2 = 0.03. Higher is better. Chroma RMS pools
the errors in (R − B) / 2 and (2 G − R − B) / 4 in code values. Lower is
better. Neither measure says how well a feature stays put between frames.

### Checking video scores

For a second opinion on the display output, run FFmpeg with libvmaf
and XPSNR on the same audited clips. Supply the actual projection rate
in frames per second. The example uses a complete 30 fps host replay.

```sh
python3 temporal_bench/video_scores.py "$scene/truth.rgba" shown.rgba 1920 1080 30 \
  --truth-sha256 "$reference_digest" --output-sha256 "$audited_output_digest"
```

Both digests cover the complete files passed to this command. For a
device readback containing only the predecessor and scored frames,
pass `--tail` and its audited digest. Leave the reference intact. In
both cases the first scored source is frame 14 unless `--first` changes
it. Allow at least two scored frames and use the same exposure window
for every route.

The check converts display RGB to limited-range BT.709 at full chroma
resolution. It reports mean VMAF with the standard and NEG v0.6.1
models and per-channel XPSNR in dB. Higher scores are better. The
script rejects missing frames and nonfinite scores, including infinite
XPSNR on an identical channel. Use these checks alongside the
motion-aligned error. A filter can improve a video score while adding
shimmer or losing fine detail. Check a moving edge and a still overlay
in the actual frames too.

### Checking for shimmer on identical input

Before accepting a new network or graph layout, run the unpaced spatial
test again using **one** detailed RGBA frame and the same 24 unjittered
labels. Live replay rewinds this frame at EOF. Use the drain label on the
NPU as above. Keep the one-frame input and the 24 original labels in
`$still` on the host. Use a fresh capture for each route.

```sh
python3 temporal_bench/readback.py "$still" gpu.rgba gpu.out gpu.err --steady 1280 720
python3 temporal_bench/readback.py "$still" npu.rgba npu.out npu.err --steady 1280 720 --npu
```

The check requires the correct source ID on the NPU, full correction
coverage and byte-identical output for sources 13–23. It reports the hash
of one frame for comparisons between runs of the same build and settings.
Repeat at an odd input size and near native. Check both a cold graph and
a restored one. A mean error against a moving reference can hide changes
at the same location in every small tile. The temporal path has its own
history and dither, so this test leaves it off.

Measure speed separately. For a 60 Hz test, repeat the 24 pairs of phase
and offset eight times, numbering the labels 0–191, and run each command
with `PACE=60` and these 192 labels. Use the same label count on both paths.
Check each timing trace in Python with
`readback.timing([0, 1, 2, 3], stdout, stderr, npu=uses_worker, count=192, warmup=72)`.
The lock transition can invalidate pending work and advance the source
counter during warmup. The next 120 submissions must each use a correction
for the right source. This is a full-coverage check. Measure missed replies
separately before drawing conclusions about a busy game.

For paced runs where a correction may miss its deadline, use
`readback.delivery([0, 1, 2, 3], stdout, stderr, temporal=True, npu=True,
count=600, warmup=120, overlap=True)`. Set each flag to match the run.
The report lists missing frame IDs. It rejects stale corrections, gaps
in the phase lock, failed timeline waits and missing worker progress.
The counts measure different events during the same interval. A request
can start early, complete later on the worker, and still miss the frame
that could have used it. Only `matched` counts applied corrections.
Keep the strict readback check for image quality.

### Paced offscreen spatial test

Set `LIVE_REPLAY=1` when invoking `build_chain.sh` for a separate bench
binary. The standard replay still runs on a simulated clock and needs no
worker. On the live build each label consumes one frame, repeating the
input file on a clean end. Use consecutive frame IDs starting at zero.
Present at least 160 labels. Keep the working directory isolated, the
driver and chain fixed, and DroidDeck and games closed. Use the Thor
ownership, startup and cDSP checks before any device run.

With the usual Turnip and worker library paths in that directory, these
are example commands for a 1280 × 720 input to a 1920 × 1080 target.

```sh
PACE=60 timeout 35 ./chain in.rgba labels out.rgba stock=9:0 >menu.out 2>menu.err
PACE=60 timeout 35 ./chain in.rgba labels out.rgba grid=any temporal=0 sharp=0 >gpu.out 2>gpu.err
PACE=60 ZWORKER=./zsr_npud timeout 35 ./chain in.rgba labels out.rgba \
    grid=npu npu_knots=1 temporal=0 sharp=0.00 log=1 >htp.out 2>htp.err
```

On a matched cc7a51d build, add `ZIMPORT=1` to either unpaired NPU
knot command (single frame or jittered) to require the private DMA-BUF
transfer used by supported devices. Without
that switch replay measures the host copy. Compare the output bytes of
both paths before timing them. The app selects a copy automatically if
it cannot import the worker's buffer.

The Thor's Turnip run accepted the import. For the same worker the
Qualcomm system driver returned `VK_ERROR_EXTENSION_NOT_PRESENT`
when the replay required import. Use the copy control there and record
the driver and transport with the timing. The zero-copy and copy timing
series must stay separate.

With the updated cc7a51d hooks, use `ZOVERLAP=1` for the direct, unpaired
NPU profile on a timeline-capable device. Keep it unset for a full-fence
control with the same build. Test both schedules with the same transport,
then compare `ZIMPORT=1` with the copy. The replay requires a worker and
at least one successful split when overlap is requested. It fails on a
worker wait error. `overlap frame value handed_off` records the latest
timeline value and whether the worker took this fold before the full
fence. Check `answer` against the displayed source and correction counter
separately. A signal does not guarantee useful work on the next frame.

The app uses one submit call with two batches. The first uploads the
previous reply, returns any imported packet to FOREIGN, and finishes
writing the worker's new input. The second reads the private image and
finishes the frame. The worker waits on the first signal only. The
presenter still owns the final fence. Unsupported devices, paired
generation and unavailable resources keep their original schedules.
If a worker wait fails, that readback is discarded and further direct
requests use the full fence for the rest of the device lifetime.

`PACE` sets the maximum input rate. Each submission starts a new interval.
No warmup sleeps, repeated submissions, simulated packets or catch-up
bursts are used. Keep stdout and stderr separate. The output file is
empty to avoid measuring storage throughput. For pixel checks, omit
`PACE`. With `ZWORKER` this allows 750 ms after the first submission and
16.5 ms after the rest. In that mode `ZLAST=19` saves just the first and
last of 20 frames and checks the label count.

Back on the host run `python3 spatial/cadence.py htp.out htp.err npu` or
use `gpu` for the compositor path and `scaler` for a menu filter. The
latter has no compositor dispatch counter. Check the actual menu output
pixels separately. The parser checks both the applied packet and the
displayed source against the previous submission. GPU timestamps bracket
the effects chain. CPU busy time includes upload, readback and fence
completion. Post-fence clocks are samples only. Neither series measures
presentation, gameplay throughput or end-to-end input latency.

### Odd sizes and single-axis enlargement

On the host, [geometry.py](../spatial/geometry.py) compares the two GPU
entry points and emits 16 input patterns. Use the standard host chain
and the integer reference built above.

```sh
python3 spatial/geometry.py "$work/chain" "$work/ref" --prepare "$work/patterns"
```

In the isolated live replay directory, use the generated `labels` file,
the named input, and that input's printed `size` and `out`. For example,
these commands test enlargement in the horizontal dimension alone.
Keep the standard library paths and the private worker from the paced test.

```sh
ZLAST=19 timeout 35 ./chain probe11 labels pair.rgba size=1919x1080 out=1920x1080 \
    ms=17 log=1 stock=9:0 >probe11_gpu.out 2>probe11_gpu.err
tail -c 8294400 pair.rgba >probe11_gpu.bin
ZLAST=19 ZIMPORT=1 ZWORKER=./zsr_npud timeout 35 ./chain probe11 labels pair.rgba \
    size=1919x1080 out=1920x1080 ms=17 log=1 grid=npu temporal=0 sharp=0 npu_knots=1 \
    >probe11_npu.out 2>probe11_npu.err
tail -c 8294400 pair.rgba >probe11_npu.bin
```

Check each command's exit status and require **two** full output frames in
`pair.rgba` before saving the last. Replace 8294400 with four times the
output pixel count. Collect the two logs and the last RGBA frame for
both routes at all sizes. Back on the host, use

```sh
python3 spatial/geometry.py "$work/chain" "$work/ref" --check "$work/readbacks"
```

The checker verifies the menu setting, both final NPU source IDs and the
worker exit. It reports RGB errors in byte levels against the matching
host implementation and the same base with correction disabled. This
checks geometry and numerical agreement. It has no native quality target.

### Changing the render size

For a live replay without a worker, `ZSIZES` cycles through up to 16
source sizes. Concatenate the tightly packed RGBA frames in that order.
A short input file can repeat at a cycle boundary. Each label consumes
one frame. Set `size=` to the maximum width and height in the list. The
replay allocates the input images up front so their creation is outside
the timed region. The scaler manages its own resources on every resize.

```sh
export ZSIZES=1280x720,1279x720,1280x719,1281x720,1280x721
PACE=120 timeout 35 ./chain cycle.rgba labels out.rgba size=1281x721 \
    out=1920x1080 stock=9:0 >sizes.out 2>sizes.err
python3 spatial/cadence.py sizes.out sizes.err scaler --sizes "$ZSIZES"
```

Run the Python command on the host with the same sequence. Use 160
zero-based labels or pass `--frames` with the actual count. The parser
checks the source extent and the recording interval for every label.
`record_us` measures wall time inside `vkp_effects_run`, including any
resource management. It overlaps the reported CPU busy time. Compare
with a one-size sequence and rerun without `PACE` for pixel checks.
The simple cycle excludes `ZWORKER`. Both resize tests exclude repeated
submissions via `loops=`.

### NPU recovery after resizing

`ZINDEX=1` uses the second column of a label as a zero-based index into
the input ring. Supply one complete RGBA image per size and use spatial
mode. This test holds A for two seconds, changes sizes for 0.8 seconds,
holds B for two seconds, changes sizes again and returns to A. Those are
target intervals. Inspect the recorded gaps for actual cadence.

On the host, use the 24-frame raw 1365 × 767 `mix_strafe` stream from
[the validation set](#qualifying-spatial-defaults). The full comparison
discards its intermediate images. With the same `$work/render`, reproduce
that input and prepare a fresh directory as follows.

```sh
PYTHONPATH=spatial python3 - "$work" <<'PY'
from pathlib import Path
from types import SimpleNamespace
import sys
import pairs, qualify

root = Path(sys.argv[1]).resolve()
folder = root / "input"
tex = folder / "tex"
tex.mkdir(parents=True)
key = "mix_strafe"
args = SimpleNamespace(render=root / "render", seeds=qualify.VALIDATION)
qualify.run([sys.executable, "-c", pairs.PATCH, str(args.seeds[key]), pairs.TEXTURES, tex], folder)
qualify.render(args, key, (1365, 767), folder)
PY
python3 spatial/settling.py prepare "$work/input/in.rgba" "$work/resize"
```

Use the same private offscreen setup as above. The input named `near`
changes one dimension by a pixel. The `far` input spans 540p to 767p.
Use the matching `ZSIZES` printed by the preparation command. For example,
with `near` and `labels60` in the test directory, run

```sh
export ZINDEX=1 PACE=60 ZSIZES=1280x720,1279x720,1281x720,1280x719,1280x721
ZWORKER=./zsr_npud ZIMPORT=1 timeout 35 ./chain near labels60 out.rgba \
    size=1365x767 out=1920x1080 grid=npu temporal=0 sharp=0 npu_knots=1 log=1 \
    >resize.out 2>resize.err
```

The NPU test spawns a local worker on demand. It fails if the previous
worker is still running at the next launch. For the GPU comparison use
`stock=9:0 log=1` without the worker or import flags. For 120 Hz use
`labels120` with `PACE=120`. To score the example, run on the host

```sh
python3 spatial/settling.py score resize.out resize.err near 60 npu
```

Use `menu` for the GPU. The scorer checks the label, dimensions and CPU
recording time on every frame. It expects three NPU workers in the order
A, B, A. Any correction on a different source or during a burst fails.
The results separate the cost of the first transition from the remaining
frames and include time to first correction in each steady stretch.

### Resize during a jittered camera turn

Use the same live replay build and render the same moving scene at each
size. Run the preparation and scoring commands on the host. The replay
needs the matching image bank and labels in its working directory.

```sh
python3 spatial/resize_cycle.py prepare "$work/cycle" "$work/render"
export ZINDEX=1 ZCYCLE=24 PACE=60 ZSIZES=1280x720,1279x720,1281x720,1280x719,1280x721
./chain near labels60 /dev/null size=1365x767 out=1920x1080 \
    grid=any temporal=1 sharp=.20 log=1 >turn.out 2>turn.err
python3 spatial/resize_cycle.py score turn.out turn.err near 60 gpu
```

For the NPU add `ZWORKER=./zsr_npud ZIMPORT=1 ZOVERLAP=1`, replace
`grid=any` with `grid=npu npu_knots=1 npu_sync=0`, and score with
`npu`. Use `far` with `ZSIZES=960x540,1365x767,1280x720,1152x648,961x540`
for the larger jumps. Test 30, 60 and 120 fps. To change sizes less
often during the burst, append `x2` through `x7` to the labels filename
and pass the corresponding `--hold` count to the scorer. Each burst
lasts 0.8 seconds. The last stay can be shorter.

With `ZCYCLE`, each size slot contains a whole clip. The first label
column indexes motion modulo the clip length and phase modulo four.
The second selects a size. The last two must match that phase's
projection. The scorer checks the size, correction and lock on each
frame, including the combined CPU and shader phase rotation on every
locked frame. Camera motion loops after 24 frames. Use the separate
readbacks below to score moving pictures without looping the camera.

Also run the seven-draw burst at a slower pace. With `labels30x7` and
`PACE=24`, keep the schedule argument at 30 with `--hold 7`. Report 24
as the requested rate. Seven draws span more than 100 ms, so a timer
alone would allow a worker to open mid-burst. The eighth draw at the
same size is also required after a resize. The initial size can start
immediately.

### Picture quality during a resize

Build the host chain with `LIVE_REPLAY=1` as for the paced tests. These
two commands use a simulated clock and render their own inputs. Allow
about 6 GiB of scratch per concurrent scene. Set `TMPDIR` to a disk with
space if the temporary filesystem is small.

```sh
python3 spatial/resize_quality.py "$work/chain" "$work/render" "$work/score" >resize.json
python3 spatial/resize_quality.py "$work/chain" "$work/render" "$work/score" --base >base.json
```

Each pair follows the same camera and changes the input size on the
same frames. One side always shifts the projection. The other renders
a centred sample whenever the jitter layer would suppress the shift on
a new swapchain. Those frames advance the frame number and publish an
inactive ledger entry. The replay checks the phase on every locked draw
and rejects a change to the lock schedule. The first 16 frames are for
warmup. Hold 0 makes just one change at frame 40. Holds 1–7 change
size that often in frames 16–39. The last stay is shorter when the
length does not divide 24. The recovery window starts at 40. The
settled window starts at 52 for holds 0–4 and 56 for holds 5–7,
allowing an extra phase cycle for fresh history. The SHA-256 pair
covers every frame from `settled_first` through 63. Keep recovery
scores for the two window lengths separate.

The first run includes the GPU model. The second sets its correction
strength to zero to isolate the common reconstruction while waiting for
a new response. Neither run starts a worker or measures latency. Use the
paced tests above to check worker launches, delivery and missed frames.

### Source age on short stays

For [the controlled timing comparison](../measurements/RESIZING.md#which-picture-reaches-the-output),
use the current replay harness with the two specified compositor revisions.
From the ZeroSR directory, with a patched DroidDeck tree in `$cpp`, run

```sh
LIVE_REPLAY=1 sh temporal_bench/build_chain.sh "$cpp" "$work/before" c2507e65
LIVE_REPLAY=1 sh temporal_bench/build_chain.sh "$cpp" "$work/after" a5e219c0
python3 spatial/resize_ownership.py "$work/before" "$work/render" "$work/score" \
    --observe --arms temporal npu >before.json
python3 spatial/resize_ownership.py "$work/after" "$work/render" "$work/score" \
    --arms temporal npu gpu >after.json
python3 spatial/ownership_pairs.py --before before.json --after after.json
```

Running `ownership_pairs.py` alone checks the archived results. The
indexed simulated replay accepts centred spatial inputs and logs the
current and displayed NPU tickets. The host refuses to start inference.
Frame zero primes the chain. A zero display ticket means the current
source bypassed the delay. A nonzero ticket must be current or one draw
old within the same geometry. Only use `--observe` to measure the old
failure. The normal run rejects any delayed image on these schedules.
