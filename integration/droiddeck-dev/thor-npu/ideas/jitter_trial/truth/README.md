# Judging a temporal resolve against a known-correct picture

Game captures cannot say whether a resolve is right: there is no reference, and the in-line dump breaks the
pacing the resolve depends on. This bench renders scenes whose correct output is known, feeds the compositor's
real chain exactly what a game would, and scores the result by class of content.

| File | Purpose |
|---|---|
| `textures.py` | Procedural leaf cards, surfaces and a glyph atlas (no game art) |
| `render.cpp` | `forest` and `town` scenes at rest, panning, turning, walking, stop-go and cut. Writes the jittered one-sample input, its labels, the supersampled truth, true motion and content classes |
| `chain_replay.c`, `build_chain.sh`, `run_chain.sh` | The compositor's own effects chain over such a stream, from the working tree or any commit. `lead=N` labels every picture N frames too new; `slip=AT:N` changes that lag at frame AT |
| `chain.sh`, `regen.sh` | Rebuild the accumulator shaders and the chain from the working tree and replay every sequence; `regen.sh` does the shaders alone |
| `baselines.sh` | The arms a candidate is held against. `spat` (jitter off, spatial only) is the floor |
| `score.cpp`, `score.py` | Error, flicker along the true motion, and in-phase detail, per class |
| `still.py` | Ten seconds of a still picture: does the resolve settle, and on the truth's texture? |
| `slip.py` | Labels that slip by 1, 2 or 3 frames, as a hitch makes them: how long is the wrong phase shown? The scores do not show this |
| `look.py` | The same crop from several arms beside the truth |
| `proto.cpp`, `proto/`, `try.sh` | A resolve tried in OpenGL before it is moved to the compositor, with true or estimated motion |

A replay must call `vkp_effects_input_submitted` after each submission. Without it the hook takes every recording
for a discarded one, never locks, and shows the spatial path under a temporal name.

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

**Which phase is shown.** With Grid on the NPU, the compositor labels a picture with the newest frame announced in the ledger,
while the picture shown is one or two frames older. Samples then land up to half a pixel off, which is most of the
foliage fizzle seen in Skyrim, whatever resolve follows. `jsr_acc_phase.frag` finds the lag from the pictures
themselves, from two kinds of evidence. In the frame of a slip, tiles agree with the jump one of the other labels would
leave. If too few did, no tile agrees with anything any more; then the search compares with the last frame alone, and the mean
of all tiles has to follow the pattern from frame to frame, which a walker's bob does not.

Weak spots: grass that moves by itself is softer than the spatial picture, walking through forest keeps less detail
than standing, and HUD error is above the spatial floor (8.8 against 7.4; V6 9.8).

**A display before a moving world.** What does not change against its own contrast from frame to frame, though the picture is
jittered, is drawn over the scene. `jsr_acc_half.frag` counts that for each source pixel (`moves`) and shows the frame as it is there.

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

`score.py` averages over the sequences every named arm has: compare means only between runs that cover the same ones.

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
| Accumulator now | 1.05 ms at 615 MHz |

The time of that: pyramid .19, motion .20, phase .03, per 2 x 2 source pixels .20, output size .42.

What was learnt of this GPU (Adreno 740 under Turnip): the output-size pass costs by its reads (9 to 28 us each) and the bytes
of its targets, hardly by its arithmetic. A read with a constant offset is slower than one with the place worked out by hand. Small passes
cost by waiting for reads, so neighbours in the target should read neighbours in the source. A pass costs 7 to 16 us before it does
anything. Everything that can be said per 2 x 2 source pixels belongs in the half-size pass.
