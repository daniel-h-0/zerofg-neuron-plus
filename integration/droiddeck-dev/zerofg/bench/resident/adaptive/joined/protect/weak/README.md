# When a motion vote changes a whole tile

**Keep mode 70 unchanged.** A check at the screen edge fixed a real
F1 failure in the recorded comparison. It did almost nothing on the
other scenes. More general rules could make the full image look better
by average error while damaging entire 32×32 patches. All experiments
here ran on the host. No worker, interface or rendering default changed.

## What reverses the outcome

In [`consensus.h`](../../../../../../../../../../bench/resident/adaptive/consensus.h)
(`bench/resident/adaptive/consensus.h` in the prepared engine), fewer than
seven identical displacements in a 5×5 window can send the decision to
a median of the center and four axial neighbors. At the boundary a missing neighbor
repeats the center. The larger 7×7 window only overrides this if it finds
two sufficiently supported motions. Its leading count alone is not
enough. X and Y have separate medians, so a result can combine different
surfaces.

The test uses the two recorded F1 SR versions, A (Original) and B (Bound).
All 22 replayable mode 70 midpoints matched the device bytes. There
are eleven distinct times. The first captured midpoint has no preceding
real readback. The experiment uses odd reference labels 25–45. The
withheld frame is for scoring only.

First swap just the main motion at each indicated tile for the value seen
in the other arm. Rerender with that arm's original images, corners,
other plans and normal refinement. The table shows the sum of RGB
differences between the two real frames at 64 fractional midpoint
samples, then the effect on severe errors versus the withheld frame.
Lower match cost would ordinarily be preferred. A severe error is an
absolute error of at least 64 in any RGB channel.

| Label and tile | Arm | Original → forced motion | Match cost | Severe fixed / new |
|---|---|---|---:|---:|
| 25 (28,3) | A | (11,24) → (10,0) | 1,799 → 2,406 | 470 / 0 |
| | B | (10,0) → (11,24) | 2,404 → 1,805 | 0 / 299 |
| 31 (29,0) | A | (10,−1) → (11,25) | 1,167 → 4,049 | 0 / 71 |
| | B | (11,25) → (10,−1) | 4,049 → 1,168 | 265 / 0 |
| 37 (28,0) | A | (3,25) → (5,0) | 6,247 → 8,482 | 355 / 0 |
| | B | (5,0) → (3,25) | 8,530 → 6,261 | 0 / 358 |

The lower-cost motion wins on label 31 and loses on both 25 and 37,
in both swap directions. Excluding samples whose filter footprints
extend off screen leaves the same choices. This explains why spending
more work on matching the same two images can reinforce a wrong tile.
The diagnostic swaps use both arms. The choices below run independently
on each pair.

## Seven tests of the weak median

[probe.cpp](probe.cpp) reuses the ordinary mode 70 path. It visits local,
unscreened single-motion tiles with no camera, line, overlay or bracket.
It checks that the final choice equals the weak adjusted median and that
the larger vote did not choose layers. Try replacing one coordinate
with its next lower or higher order statistic among the five votes,
only for gaps of at least eight pixels. The cheap score sums absolute
RGB differences at odd columns and rows 2, 10, 18 and 26, stopping at
the image edge. Each missing sample costs 64. These are exploratory
choices with no cost claim for Hexagon.

* **Cheap** chooses the lowest strictly improving score. **Strong**
  requires the new score plus two per sample to be below 75% of the old.
* **Border** adds a requirement that at least a quarter of the original
  taps miss the image and all replacement taps fit. **Cross** instead
  requires two of four displaced-grid corners within two pixels of the
  new vector by Manhattan distance. **Supported** requires both checks.
* **Clamp** adds a second test with the same strong margin, using the
  renderer's fractional, clamped samples on even columns and rows 6,
  14, 22 and 30. **Visible** also requires a lower cost on the subset
  where both competing trajectories have complete footprints in both
  images. At least half of these taps must be available.

A large A/B difference means the two versions differ by 64 or more
in any RGB channel. It need not be a mistake. The last columns use
the separate control set with real midpoint labels, comparing each
method to unmodified mode 70. Δ absolute and Δ squared are signed
sums over RGB, in millions. Positive means worse. The last column is
the worst increase in mean absolute RGB error over a 32×32 tile,
with a fixed denominator of 3,072 even on a partial bottom tile.

| Rule | F1 large A/B differences | Control plans changed | Δ absolute | Δ squared | Severe fixed / new | Worst tile |
|---|---:|---:|---:|---:|---:|---:|
| Original | 4,029 | 0 | 0 | 0 | 0 / 0 | 0 |
| Cheap | 4,943 | 20,817 | −4.857 | +543.308 | 78,037 / 96,795 | +75.36 |
| Strong | 4,614 | 6,358 | −4.258 | +453.104 | 42,921 / 59,057 | +63.31 |
| Border | 3,787 | 566 | +0.131 | +2.103 | 280 / 285 | +7.98 |
| Cross | 3,779 | 1,314 | −1.359 | +87.249 | 7,536 / 10,488 | +58.71 |
| Supported | 3,787 | 57 | +0.034 | +2.158 | 35 / 107 | +3.55 |
| Clamp | 3,787 | 5 | +0.011 | +1.613 | 33 / 94 | +3.55 |
| Visible | 3,787 | 3 | −0.000152 | −0.00556 | 0 / 0 | +0.115 |

### Where Visible helped

On label 31 the independent choice in B changed (11,25) to (11,0).
In tile (29,0) it removed 259 severe errors and added none. Large A/B
differences there fell from 304 to 59. All 245 disappearances
in the forward sequence came from here. Three new large differences appeared
elsewhere on label 29. The bad motions on labels 25 and 37 remained.
On 25, Cross alone reduced the split from 356 to 42 by making B worse
by 7.86 million squared RGB levels in that tile.

| F1 order | Arm | Plans changed | Pixels better / worse by absolute error | Severe fixed / new | Worst net tile increase |
|---|---|---:|---:|---:|---:|
| Forward | A | 3 | 2,152 / 704 | 274 / 0 | 0 |
| Forward | B | 4 | 3,099 / 769 | 537 / 0 | 0 |
| Reversed | A | 2 | 1,577 / 400 | 332 / 0 | 0 |
| Reversed | B | 2 | 1,586 / 395 | 331 / 0 | 0 |

The reversed test swaps endpoints at the same times. Its starting A/B
difference count was 6,457 and fell by just one. This is a check on
directional sensitivity using the same images.

### Where the improvement stopped

The 399 controls consist of 96 pairs from 12 filtered gameplay windows,
220 from 20 native OpenMW routes, 24 from two other F1 windows, 48
analytic side-scrolling pairs (±0.5 and ±4.25 pixels), and 11 plain
[fixed and moving HUD](../worker/sparse/HARDWARE.md) pairs. Of these,
165 entered the local path. The rest exercised bypass behavior. The
clips were used in prior studies. Some results informed the later
checks, so this is development evidence. Video timestamps have not
been verified as distinct game updates.

Visible rejected the single HUD plan that added 94 severe errors under
Clamp. It left the side scrolls alone and changed only two tiles on
gameplay window 11 and one in the OpenMW canton. Two of these three
slightly regressed. The 0.115 worst increase occurred on game 11.
The study rescored 46,066 eligible tiles across the controls to
retain three choices. This evidence does not justify the added work. Any further test
should reject interior tiles from displacement bounds first and use
new footage with actual motion leaving the screen.

## Reproduce from the workspace root

Use the original local `suite-bound/paired` and `zero-next/f1x32` files,
the balanced HUD control and the earlier [34 gameplay inputs](../worker/sparse/DETAIL.md).
Pass the owner's original F1 HEVC file as `$video`. Keep the data and
reports in ignored staging. [measure.py](measure.py) checks the captured
inputs and scores in memory. [check.py](check.py) checks the combined
input digest and comparisons. The resident headers matched `741bfeba`.

The diagnostic build compares each selective redraw to an independent
full redraw of the same plans in both time orders. The control build
redraws every changed group and the groups that could read its changed
motion at a junction. Each run uses one host process. This code measures
quality and the frequency of changes, not device timing.

```powershell
. .\scripts\workspace_runtime.ps1
$python = Resolve-WorkspacePython
$j = 'tools/thor-npu/zerofg/bench/resident/adaptive'
$w = "$j/joined/protect/weak"
$o = 'staging/zerofg-npu-20261212/paired-phase/weak-vote'
New-Item -ItemType Directory -Force -Path $o | Out-Null
$cc = 'C:/Program Files/LLVM/bin/clang++.exe'
$flags = @('-std=c++20','-O3','-march=x86-64-v3','-DRESIDENT_HEIGHT=1080',
           '-fno-fast-math','-ffp-contract=off','-I',$j,'-shared',"$w/probe.cpp")
& $cc @flags -DCHECK_REPLAY -o "$o/verify.dll"
& $cc @flags -o "$o/lab.dll"
foreach ($set in 'capture','reverse') {
    & $python -B "$w/measure.py" "$o/verify.dll" $set staging > "$o/verify-$set.json"
    if ($LASTEXITCODE) { throw $set }
}
& $python -B "$w/measure.py" "$o/lab.dll" holdout staging > "$o/lab-holdout.json"
& $python -B "$w/measure.py" "$o/lab.dll" extra staging --video $video > "$o/lab-extra.json"
& $python -B "$w/check.py" "$o/verify-capture.json" "$o/verify-reverse.json" "$o/lab-holdout.json" "$o/lab-extra.json"
```
