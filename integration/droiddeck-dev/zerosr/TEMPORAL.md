# How ZeroSR adds up frames

ZeroSR turns a 1280 × 720 game picture into 1920 × 1080. Its spatial part does that from one frame.
This page explains the temporal part, the **accumulator**: how it combines many frames into one steadier and
finer picture, what it does when that goes wrong, and which other ways were tried.

It describes the code in [`compositor/`](compositor/jsr_acc.h) as of 22 December 2026 (`tsr=1`, the default).
Zero 06, 07 and 08 are the releases with it as described here. Zero 05 has its first version, which keeps less in motion (*Zero 05* against *Now* in [the scores](#how-good-it-is)). For settings see [the reference](SETTINGS.md), for the measurements
[the bench](temporal_bench/README.md), and for words you don't know the [glossary](#glossary).

- [The idea in one minute](#the-idea-in-one-minute)
- [From the game to the panel](#from-the-game-to-the-panel)
- [Present and draw identity](#present-and-draw-identity)
- [Why the picture is jittered](#why-the-picture-is-jittered)
- [What happens in each frame](#what-happens-in-each-frame): [search](#1-find-the-motion), [phase](#2-find-out-which-phase-is-shown), [trust](#3-decide-what-to-trust), [accumulate](#4-add-the-samples)
- [Special cases](#special-cases): [things thinner than a pixel](#things-thinner-than-a-pixel), [HUD and menus](#hud-and-menus), [a still camera](#a-still-camera), [the game's own TAA](#games-with-their-own-taa)
- [How good it is](#how-good-it-is), [what it costs](#what-it-costs), [what it cannot do](#what-it-cannot-do)
- [What was tried before](#what-was-tried-before)
- [Looking at it yourself](#looking-at-it-yourself)

## The idea in one minute

A game that draws without anti-aliasing asks one question per pixel: what is exactly at this point? A leaf, a wire or a
fence post that is thinner than a pixel is hit in one frame and missed in the next. No upscaler that sees one frame can know what
lies between the points.

So ZeroSR asks at a slightly different point in every frame, and remembers the answers. After four frames it knows
four points in every pixel, and the average of many frames gives a smooth edge at its true place.

![The same railing three times. Jittered without accumulating, its bars break and flicker. Accumulated, they are smooth and steady, close to the true picture.](figures/flicker.gif)

That works as long as the remembered picture still fits. Most of the work, and most of this page, is about knowing where it does.
Where it does not, ZeroSR shows the *spatial picture*, made from the current frame alone. That frame is still drawn with the shift, so in such places
the picture can shimmer a little more than with the whole temporal part switched off.

## From the game to the panel

![Diagram. The jitter layer shifts what the game draws and writes the shift into the phase ledger. The compositor checks the label. The accumulator joins the frame, the network's correction and the label. Neuron+ then makes the frames between.](figures/frame.svg)

ZeroSR is not built into the game. Two pieces make it work from outside:

- A **Vulkan layer** in the game's process ([`jitter_trial_layer.c`](layer/jitter_trial_layer.c)) shifts where 3D draws land on the screen by a part of a
  pixel. It finds the scene by where the game draws solid geometry and leaves out the HUD, full-screen effects and off-screen pictures of other
  sizes ([the rules](SETTINGS.md#which-parts-of-a-frame-are-jittered)). There are four shifts, taken in turn; which one a frame has is its
  *phase*. The layer writes it into a small shared file, the *phase ledger*. That entry is the frame's *label*.
- The **compositor** ([`jitter_sr_hook.h`](compositor/jitter_sr_hook.h), inside DroidDeck) receives finished pictures. It has no depth
  buffer, no motion vectors and no list of objects. Everything below is worked out from the pictures and the ledger.

In the usual setup two things run on the NPU, the phone chip's processor for neural networks: the network that corrects the spatial picture, and Neuron+, which
makes the frames between two real ones. The accumulator runs on the GPU, which the game needs too. That is why its cost matters so much.

## Present and draw identity

The game layer publishes an unconfirmed record on entry to Present.
Only success or suboptimal on the single swapchain, including its own
result when supplied, can complete that same record. A rejected or
overtaken call leaves a sequence mismatch. The compositor can keep
the previous attachment as an anchor but draws a spatial frame.
The following publication drops the intervening samples. A successful
Vulkan queue submission is still needed for the compositor receipt.
Neither event establishes that a particular display refresh showed it.

For a stricter native test, set `image_tags=1` in the game layer and
`commit_phase=1` in the compositor, with present stepping and zero phase
lag. Both keys default off. Feedback already supplies the image tags.
The extra tags alone do not change the producer cap, queue policy or
requested interval. Republishing an app profile replaces both files.

The guarded path requires a topmost, opaque, full-frame DMA-BUF draw,
its swapchain dimensions, a matching producer and a unique publication.
Gamescope must also report a recent frame with the matching game in
focus, Steam unfocused and matching dimensions. A cropped source,
composited pointer, repeat or unknown owner cannot earn a receipt.
Only consecutive identified inputs can form a Neuron+ pair. A failed
recording rolls back the attachment and display sequence along with
the temporal history. See the [host validation](suite/host_chain.c).

After a stall of at least 100 ms, the old buffer associations and picture
history must start over. A fresh, unacknowledged head can still be identified
if the proven producer and surface remain bound and the old timestamp is
still in the same chain. The limit is half a second from the publication.
A first-use pipeline build can itself block recording longer than this.
For a matched, submitted command that spent at least 100 ms on that path,
the boundary can also be used for less than 100 ms from the end of
recording. A discarded recording rolls back the boundary. The old frame
cannot itself earn a late receipt or supply a temporal sample. Every intervening
publication needs a valid image tag and a strictly increasing timestamp.
Attachment and publication counts must advance by the same positive amount.
Conflicting learned buffer evidence blocks recovery. A hole in an
unacknowledged chain cannot turn the last publication into a singleton.
Only the new head can earn a receipt on submission. The intervening
pictures stay unacknowledged.

Matching by time and a learned buffer association can withhold valid
frames. Measure admission and stalls along with phase error before
enabling this on a new route. The default continues to use the existing
attachment matcher for the adaptive 720p Grid Lite path.

## Why the picture is jittered

![Diagram. Left: one frame has one sample in each source pixel, nine for 20.25 output pixels. Right: four frames have four samples in each source pixel, 36 in all.](figures/jitter.svg)

The four positions form a rotated grid (RGSS 4): every row and every column of a 4 × 4 raster is used once, so near-vertical and
near-horizontal edges both gain four steps. In sixteenths of a source pixel the picture is shifted by (−2, −6), (6, −2), (−6, 2) and (2, 6).

At 1.5 × there are 2.25 output pixels to a source pixel. One frame cannot fill them, four frames can. The accumulator doesn't need all
four in a row: a dropped frame only means that one position is seen a little later.

What has been added up so far is called the *history* from here on.

### First-picture placement trial

The native option `recenter=1` is off by default. The continuous filter can
translate the spatial reconstruction and its prediction together during
the first unbroken run of high-draw labels. The option only affects the
current source during an unverified hold in normal verification mode.
It requires an available probe and automatic phase detection. A contrary
vote, low draw count, delayed source or skipped jitter rules it out.
It never adds samples to the history or changes the lock decision.

Six 24-frame Vulkan comparisons at 1280×720 to 1920×1080 showed why this
is still a trial. With the option off, all 18 Zero outputs matched the
earlier build byte for byte. With it on, average RGB error over the
whole clips fell from 3.318 to 3.042, with 263,203 fewer pixels wrong by
at least 64 in a channel. The settled scores were identical. The three
fixed or blinking HUDs got worse by 0.63 to 1.02 levels. The HUD that
followed the projection improved by 0.91. A full-screen shift cannot
distinguish these cases before seeing a second frame.

The paired size-step test deliberately shifts the first frame after a
reset. In its 14 unlocked frames the count fell from 52,931 to 22,182.
This is a stress test. The layer can already omit jitter during a resize.
Reproduce with the PC comparison suite and step runner, first with the
ordinary chain, then with `--previous` and `--recenter`.

## What happens in each frame

![Diagram of four steps, with what each compares this frame with. The search: the last frame. The fit: the accumulated picture. Trust: the accumulated picture and the frame four back. Accumulate blends and writes the picture that is shown and kept.](figures/flow.svg)

### 1. Find the motion

If the camera moved, the history has to be moved along. The compositor gets no motion vectors, so it searches for them, for every tile of
16 × 16 source pixels.

![Diagram. A tile is searched for within 64 source pixels at one sixteenth of the size and within 32 at one eighth. Two rings and one ring refine that. Eight candidates are compared: standing still, last frame's motion, that of four neighbours, and the two searches.](figures/search.svg)

- **Coarse to fine** ([`jsr_acc_coarse.frag`](compositor/jsr_acc_coarse.frag)). On a small copy of the picture every move within reach is tried, then the answer is refined on
  larger copies. The second search starts at 1/8 because tree crowns seen from above have no contrast left at 1/16.
- **Candidates** ([`cost`](compositor/jsr_acc_cost.frag), [`pick`](compositor/jsr_acc_pick.frag)). Standing still, what this tile and its
  neighbours did last time, and both searches compete.
- **Against the last frame as it came.** Not against the accumulated picture: in haze that one goes soft once a motion is missed, a soft
  picture fits "it did not move" best, and so it stays soft.
- **The last fraction of a pixel** ([`slope`](compositor/jsr_acc_slope.frag), [`solve`](compositor/jsr_acc_solve.frag)) comes from two least-squares steps against
  the accumulated picture, on a copy of 640 × 360. That one has smooth edges and does not drift. Both pictures are softened a little first, for the slope of a jagged edge
  says little about where the edge is, and a tile asks the eight around it as well. In a pan the motion found is then typically off by a twentieth to a tenth of an output pixel.
  Everything that adds up in motion hangs on that figure.
- **Neighbours agree** ([`smooth`](compositor/jsr_acc_smooth.frag)). The vector median of 3 × 3 tiles removes strays. The mean of the similar ones among
  5 × 5, and a pull towards the last frame's motion, steady the rest.

### 2. Find out which phase is shown

A sample is only useful if it is put where it was taken. The ledger says where, but it names the newest frame the game has announced, and the picture on hand
may be one or two frames older, rarely three. The number changes whenever the game hitches.

![Diagram. The ledger runs one frame ahead of the pictures. A sample is then put 0.79 of a source pixel away from where it was taken.](figures/slip.svg)

A wrong label moves the whole scene by one of the pattern's own steps, on top of its real motion.
[`jsr_acc_phase.frag`](compositor/jsr_acc_phase.frag) looks for that: tiles whose motion jumped by such a step vote for the label that would explain it. A step on uneven ground looks alike, so one frame decides only if
nearly the whole picture says so. Otherwise the evidence is added up over several. Then the label is corrected. If the wrong one had been in use for a while, the history is moved back, too.
In most of 45 test streams the wrong phase is never shown, whether the slip is by one, two or three frames; in nine of ten it is gone after two frames.
A frame that took up to 15 % longer or shorter than the last is not taken for a slip.

Before this step existed, much of the fizzle in foliage came from here, whatever was done with the samples afterwards.

### 3. Decide what to trust

[`jsr_acc_half.frag`](compositor/jsr_acc_half.frag) works on cells of 2 × 2 source pixels. The most important number it keeps for each is **how many samples the
history here stands for**. A frame adds about 0.73, up to 16. Whatever lowers trust lowers that number:

- **The motion does not explain the cell.** The more this frame differs from the moved history, measured against the local contrast, the fewer samples are kept. Where something new
  comes out from behind an edge, the history counts for nothing. In motion a second test asks **which way** it is off. A jagged edge is off to one side in this frame and to the other in the
  next, and that is just what is to be averaged. A tree put down a little off its place is off to the same side every time, and that is a smear. So the first test may be generous
  and the second strict, more so the faster it goes.
- **It seems to stand still while most of the picture moves.** A cell is only taken for that if it fits more than twice as well as the motion found there, and its history then has to fit closely.
- **The history had to be resampled.** Moving a picture by a fraction of a pixel blurs it a little, every time. The count goes down for that, so that the blur cannot pile up.
- **It moved.** Each pixel of motion costs a little, even without resampling.
- **The motion around was not found at all**, as in a whip turn, or it leads off the screen.

![Two charts. After a cut, the newest frame's share falls from 100 to about 5 percent within 20 frames, and the plain spatial picture is gone after 5. In motion, the settled count falls from 16 at rest to 2 or fewer at a few output pixels a frame.](figures/trust.svg)

The right-hand chart explains a lot of what one sees. **At rest up to 16 samples add up. In motion the count is one or two, this frame's own included**, since nearly every
frame moves by some fraction of a pixel. That goes for slow motion as well. The maps below show it: green has eight samples or more, red few.

![Six maps of the sample count. Standing still, trees and ground are green. Walking and turning, nearly everything is red apart from the held item. After a cut all but the held item is red, and nine frames later the ground and the trunks are green again.](figures/map.png)

The held item stays green while walking and turning, for it doesn't move on the screen. The plain sky and the HUD are always red; they are shown
as they come, and there is nothing to gain there.

### 4. Add the samples

[`jsr_acc.frag`](compositor/jsr_acc.frag) is the only step that runs for every output pixel.

- It moves the history here and limits it to the colours this place has had lately. Where that changes it much, it counts for less.
- It asks what the history predicts at the points this frame has sampled. **Only the difference is news.** Without that, edges would lean
  towards whichever sample is nearest.
- The more samples the history stands for, the smaller the share of the new frame. Samples close to the output pixel weigh more.
- Below three samples the spatial picture, with the network's correction, takes over by degrees.
- While the history is short, a new frame weighs up to nearly twice as much in motion as at rest. And the picture shown is sharpened a little more in motion, against the softness of resampling.
- What is kept for the next frame is not sharpened. Only the picture shown is.

## Special cases

### Things thinner than a pixel

An aerial on a jet, seen from behind, is narrower than a source pixel. Each jitter phase hits another part of it: dark, light, light and in between, over and
over. No single frame looks like the average, so the test "does the history fit?" always said no. The history was thrown away in every frame, and
the aerial flashed at a quarter of the frame rate.

![Chart of one pixel over 16 frames. In the game's frames it goes 88, 146, 139, 130 and repeats. Before the change the picture shown followed it. Now it stays at 116 to 118.](figures/thin.svg)

What gives such a thing away is that it **repeats with the jitter**: each frame looks like the one four before it, which had the same phase. After four
such frames in a row the average is trusted. That holds where nothing moves on the screen, as on a jet the camera follows, or where the repetition explains the
spot far better than any motion does. A tree that passes by does not come back four frames later, so it is not taken in.

One thing had to be kept out: at 40 frames a second the hundredths of a clock repeat every four frames as well. But a display carries no jitter. Measured by its label, its tile seems to move
by the jitter's own step, and such tiles are left out. A display that repeats every four frames in front of a moving, textured world could still be taken in.

### HUD and menus

A HUD is drawn over the scene without jitter. Treating it as jittered would smear it. The layer knows what it has shifted, but the compositor sees only the finished
picture. So `jsr_acc_half.frag` counts, for every source pixel, how long ago it last changed against the contrast around it. In a jittered picture every edge changes within
four frames. A cell in which nothing has changed for about seven is shown just as the frame has it.

### A still camera

Three things only show after a second or more of standing still. They have one cause: at rest a pixel is read and written again some twenty times
before a sample has faded, so whatever is a little off each time adds up.

- Correcting the history only at the samples makes it a little sharper each time, without end. After ten seconds the finest texture stood 1.5 times as strong as it should, seen as a mesh. A 15 %
  share of a plain average (`CALM`) ends that.
- The history has eight bits, so it is rounded with noise. When the noise repeated with the jitter, it left a faint lattice. It now differs in every frame.
- **Colour.** The history is kept as luma and two colour differences. All three sank a little in every frame, because the GPU's own conversion to eight bits lands about
  a sixteenth of a step low, and because the noise always ran through its range the same way. Less of all three is less green and more blue: Skyrim turned bluer when the
  camera stopped and greener when it moved. The shader now rounds by itself, the noise turns round every 21 frames, and "no colour" is a number the eight bits can hold.

### Games with their own TAA

A game that already anti-aliases over time takes out most of the jitter before ZeroSR sees the picture. The *probe* in the compositor measures how far the picture really moves with
the labels. If it moves much less, the compositor tells the layer to stop jittering, and ZeroSR goes on with the spatial picture. If it does not move at all, the temporal part
just waits, and the jitter stays on: in the [one game measured](measurements/JITTER_REACH.md#is-it-harmful-where-a-games-own-taa-takes-the-shift-in) the game's own TAA used it as more samples. Some games turn their picture upside down at the end; then the shift goes the wrong way vertically, and the compositor turns the label round. Details and settings are under
[verifying the jitter](SETTINGS.md#verifying-the-jitter).

## How good it is

The [bench](temporal_bench/README.md) renders scenes whose correct picture is known. At rest the accumulator restores what the single frame has lost:

![Crops of a railing and of spruce needles at rest: the game's frame, spatial only, the accumulator and the true picture. The accumulator joins the bars and the needles that the spatial picture breaks.](figures/still.png)

While the camera pans, few samples add up, but they are put in the right place. Edges are smoother than in the spatial picture. The thinnest wires still show steps. The rows are pans of half an output pixel, 2 and 8 pixels a frame, top to bottom.

![Crops from three pans, slow, medium and fast. Fence bars and needles are stepped and speckled in the spatial picture; the accumulator's bars are smoother and its needles are lines. Wires in the fast pan are broken into steps in the spatial picture, less so in the accumulator's, and straight in the true picture.](figures/moving.png)

![Bar charts of error and flicker by content for spatial only, the older two stages and the accumulator. The numbers are in the table below.](figures/scores.svg)

*Error* is the distance from the true picture. *Flicker* is how much that error changes from frame to frame at the same spot of the scene. Both go from 0 to 255, and lower is better.

| Mean of nine sequences, error / flicker | Spatial only | Older: two stages | Accumulator |
|---|---:|---:|---:|
| All | 7.8 / 6.2 | 8.0 / 7.7 | **7.3 / 5.6** |
| Foliage | 13.0 / 10.4 | 13.0 / 12.4 | **12.1 / 9.1** |
| Wires | 14.8 / **11.8** | 15.7 / 17.8 | **12.4 / 11.8** |
| People | **4.4** / 4.6 | 4.7 / 5.0 | 4.7 / **4.5** |
| Held items | 3.9 / **1.2** | 3.8 / 4.1 | **2.9** / 2.3 |
| HUD | **7.4 / 6.3** | 9.8 / 12.4 | 8.4 / 9.2 |

The sequences are a forest and a town, at rest and in different motion. Averaged like that, the scores understate the gain at rest and hide what depends on speed.
**Not everything is better than the spatial picture:** the HUD flickers nearly half as much again, people come out a little less exact, and held items flicker more although their
error is lower. "Spatial only" is with the jitter off, as one would then play.

What is left of the gain in motion, for walls and ground at the app's own sharpness of 0.20. The three numbers are error, flicker and detail, where 1 is all of it.
Flicker here is measured after a small blur, closer to what an eye at the panel sees, so it cannot be compared with the table above:

| Camera | Spatial only | Zero 05 | Now |
|---|---:|---:|---:|
| Town, at rest | 4.0 / 0.4 / .67 | 3.4 / 0.9 / .74 | 3.4 / 0.9 / .74 |
| Town, slow pan, half an output pixel a frame | 4.0 / 2.1 / .67 | 3.8 / 1.6 / .64 | **3.5 / 1.3 / .73** |
| Town, pan, 2 pixels a frame | 4.1 / 2.3 / .66 | 4.3 / 2.1 / .59 | **3.8 / 1.6 / .66** |
| Forest, pan, 2 pixels a frame | 8.3 / 5.1 / .55 | 8.2 / 4.6 / .47 | **7.3 / 3.0 / .58** |
| Town, pan, 8 pixels a frame | 4.1 / 2.5 / .66 | 4.1 / 2.1 / .61 | **3.9 / 2.0** / .65 |
| Town, walking | 3.7 / 2.1 / .66 | 3.9 / 2.0 / .58 | 3.7 / **1.8** / .62 |

A slow pan now has nearly all the detail of a picture at rest. The faster it goes, the less remains. While walking the picture is calmer than the spatial one, but has slightly less detail.

## What it costs

![Bar chart of the GPU time by step in microseconds: pyramid 166, search 146, fit 136, phase 33, smooth 17, half size 243, accumulate 424.](figures/cost.svg)

About **1.2 ms** of GPU time a frame on the Thor at 692 MHz. Without the temporal part it is 0.30 ms. The first version of the accumulator took
4.1 ms at the same clock. What made the difference on this GPU is in
[Timing on the Thor](temporal_bench/README.md#timing-on-the-thor). In short: reads cost and arithmetic hardly does, so everything
that can be decided for 2 × 2 source pixels at once is decided there.

## What it cannot do

- **Edges as smooth in motion as at rest.** One or two samples are too few for that. Fed the exact motion from outside, the accumulator would be 2 to 5 % closer to the true
  picture on walls and ground, and up to 12 % on leaves and wires in front of other things. That much is left to win by a better search, not more.
- **Haze and heat.** Where the game bends the picture anew in every frame, nothing repeats and nothing adds up.
- **Grass that moves by itself** is a little softer than in the spatial picture.
- **Motion over 76 source pixels a frame** is only followed if it was steady before. Otherwise the picture is spatial until it slows down.
- **A sudden delay of two frames in a very fast turn.** That the labels are off is then noticed only after the turn.

## What was tried before

| Approach | What it did | Why it was dropped |
|---|---|---|
| Four-phase resolve (still there, `tsr=0`) | Joins the last four frames, one of each phase | Good at rest. It needs all four phases, and it notices motion without following it: what moves falls back to one frame |
| Four-phase resolve, then a TSR (V1 to V6) | A second stage added up what the first had resolved, along a motion found on 80 × 45 tiles | Each stage solved half of the problem and blurred what the other had won. In the bench the result was behind the spatial picture |
| Accumulator, searching in the accumulated picture | One stage, motion found against its own history | Trees in haze smeared in flight: a soft history fits "it did not move" best |
| Trust by the colours of the last frames, in motion too | A generous limit for what counts as fitting | In dark woods the limit was several times the contrast, so wrong matches kept their weight |
| Fitting the motion on the raw pictures (up to Zero 05) | Least-squares steps on one-sample frames, each tile for itself | The motion was .16 to .6 of an output pixel off. In slow and medium pans what was added up did not match, and the result was softer than the spatial picture |
| A better filter for moving the history; choosing the motion for each cell among all the tiles around | Less loss for each move; finer borders of motion | In the real chain neither gained anything that could be measured |
| Trusting the ledger's label | No check which phase is shown | Samples were put in the wrong place whenever the picture lagged behind |
| A vote that took any jump in motion for a slip | Few agreeing tiles were enough | Turning jets and layers of clouds looked like slips, and each gave a soft flash. The vote now expects a turn to go on, leaves out what moves like something without jitter, and asks for more where few tiles agree |

The numbers and dates are in [the bench's record](temporal_bench/README.md#what-this-bench-decided-2026-12-21).

## Looking at it yourself

In `compositor.conf`, which needs root ([where it is](SETTINGS.md#compositor-settings)). A change shows at once while the game runs. The app writes the file anew when a game
starts or a setting changes.

| Setting | Shows |
|---|---|
| `mode=2` | Left half this frame alone, right half accumulated |
| `mode=3` | The sample count as in the maps above: green many, red few |
| `temporal=0` | The spatial picture alone. The game is still jittered, so it shakes and shimmers. To judge the spatial picture fairly, switch the jitter off as well |
| `tsr=0` | The older four-phase resolve |

To draw the figures of this page again:

```sh
python3 figures/make.py                               # drawings and charts
CHAIN=chain python3 figures/make.py pictures BENCH    # crops, maps and the animation
```

`BENCH` is a folder with the made scenes in `seq/` and the replay program as `bin/chain`; [the bench](temporal_bench/README.md) says how to make both.
The charts of the sample count read most of their constants from the shaders. Measured numbers stand at the top of [`make.py`](figures/make.py).

## Glossary

These words also appear on the neighbouring pages.

| Word | Meaning here |
|---|---|
| **Accumulator** | The temporal part described here: one picture at output size that every frame adds to |
| **Compositor** | The part of DroidDeck that takes finished game pictures and brings them to the display. ZeroSR runs in it |
| **Four-phase resolve** | The older temporal part, which joins the last four frames |
| **Grid Lite, Grid Full** | The two sizes of ZeroSR's spatial network on the GPU. The NPU runs Grid Lite too, except from 720p or 540p to 1080p: there it runs the older ZeroSR15 or ZeroSR20. The answer of all of them is a small correction for each output pixel, also called the residual |
| **History** | The accumulated picture as it was after the last frame |
| **HTP, HVX** | Two units of the NPU, Qualcomm's Hexagon processor. HTP runs the network, HVX runs Neuron+ |
| **Jitter** | Shifting what the game draws by a part of a pixel, differently in each frame |
| **Label** | The ledger's note of which shift a frame was drawn with |
| **Lock** | The labels are trusted and the temporal part is running |
| **Neuron+** | Frame generation on the NPU. ReallyZero does the same on the GPU |
| **Phase** | Which of the four shifts a frame was drawn with, 0 to 3 |
| **Phase ledger** | A small shared file in which the layer notes each frame's phase |
| **Probe** | The check in the compositor whether the picture really moves as the labels say |
| **Receipt** | The compositor's notice to the layer that it has submitted a frame. Used for pacing |
| **RGSS 4** | Rotated grid with four samples: the default pattern of shifts |
| **Spatial picture** | What ZeroSR makes of one frame alone |
| **Tile, cell** | 16 × 16 source pixels, for motion; 2 × 2 source pixels, for trust |
| **TAA, TSR** | Temporal anti-aliasing, temporal super-resolution: names for methods that add up frames |
