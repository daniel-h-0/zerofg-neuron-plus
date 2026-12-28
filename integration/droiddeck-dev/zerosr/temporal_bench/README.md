# Judging a temporal resolve against a known-correct picture

This page is the record of the bench and of what it decided. For how the accumulator works, with drawings, read
[How ZeroSR adds up frames](../TEMPORAL.md) first.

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

The Thor's Turnip run accepted the import. For the same worker the
Qualcomm system driver returned `VK_ERROR_EXTENSION_NOT_PRESENT`
when the replay required import. Use the copy control there and record
the driver and transport with the timing. The zero-copy and copy timing
series must stay separate.

Game captures cannot say whether a resolve is right: there is no reference, and the in-line dump breaks the
pacing the resolve depends on. This bench renders scenes whose correct output is known, feeds the compositor's
real chain exactly what a game would, and scores the result by class of content.

| File | Purpose |
|---|---|
| `textures.py` | Procedural leaf cards, surfaces and a glyph atlas (no game art) |
| `render.cpp` | `forest` and `town` scenes at rest, panning, turning, walking, stop-go and cut. Writes the jittered one-sample input, its labels, the supersampled truth, true motion and content classes |
| `chain_replay.c`, `build_chain.sh`, `run_chain.sh` | The compositor's own effects chain over such a stream, from the working tree or any commit from Zero 07 on. `lead=N` labels every picture N frames too new; `slip=AT:N` changes that lag at frame AT |
| `chain.sh`, `regen.sh` | Rebuild the accumulator shaders and the chain from the working tree and replay every sequence; `regen.sh` does the shaders alone |
| `baselines.sh` | The arms a candidate is held against. `spat` (jitter off, spatial only) is the floor |
| `score.cpp`, `score.py` | Error, flicker along the true motion, and in-phase detail, per class |
| `still.py` | Ten seconds of a still picture: does the resolve settle, and on the truth's texture? |
| `slip.py` | Labels that slip by 1, 2 or 3 frames, as a hitch makes them: how long is the wrong phase shown? The scores do not show this |
| `tint.py` | Whether a picture that stands still keeps its colour |
| `real.py`, `smear.py` | Real footage with a known answer: recorded frames sampled again at 852 x 480 with a jitter of their own, and what motion then costs, tile by tile |
| `look.py` | The same crop from several arms beside the truth |
| `proto.cpp`, `proto/`, `try.sh` | A resolve tried in OpenGL before it is moved to the compositor, with true or estimated motion |

A replay must call `vkp_effects_input_submitted` after each submission. Without it the hook takes every recording
for a discarded one, never locks, and shows the spatial path under a temporal name.

## Training and reference data

[Training and testing the controller](TRAINING.md) covers the stationary
and moving models, shader parity and full-chain checks. The current
renderer stores an instance ID and fractional screen coverage for each
reference pixel alongside class and motion. Keep `instance.u32` and
`coverage.r8` together with `truth.rgba`, `id.bin` and `flow.bin`.
A normal score accepts previous colour only from bilinear taps on the
same surface. Older captures without either extra file can still be
scored by class. Compare like with like. `match=class` explicitly runs the
old method on a newer capture.

`python3 verify_render.py RENDER TEXTURES` checks four overlay modes,
motion, coverage, cuts and the independent layers used in training.
The `inputs=1` exports are for reference comparisons. ZeroSR receives
colour and the phase ledger.

## Replaying with an explicit Vulkan driver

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
