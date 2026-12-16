# Camera turns in OpenMW

[**Download the offline viewer**](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-68-gallery/Neuron-Turns-68.html) · [Frame scores and hashes](measurements.json) · [Controlled rotations](../../../bench/resident/adaptive/stack/README.md#camera-rolls-at-720p) · [Scoring commands](../../../examples/clip_quality.md#midpoint-baselines) · [ZeroSR results](https://github.com/daniel-h-0/ZeroSR/blob/70adffdccdafbe4a72a6a3db39e9bf0c3f5519b1/tools/diagnostics/HISTORY.md#modes-66-to-68)

Mode 67 changed 22 of 130 generated images compared with mode 66. Ten improved and twelve got worse. Mode 68 reproduced every mode 67 image byte for byte. The new camera search helped much more on controlled rolls than on these five game sequences. The clearest regression was on Drum at ×4.

The viewer contains twelve crops, including the largest local gains and losses against a half blend. Select **Split view** to compare with the withheld image. **Error ×3** shows absolute RGB differences from that reference. **Difference ×5** compares the selected output with mode 68, or mode 68 with the second tile. Only the display multiplies the errors.

## Midpoints at ×2

On each of 55 full frames, modes 67 and 68 beat both holding the first frame and using the next one. They also beat a half blend on every full frame. Mode 66 already did this. These sequences contain camera motion and leave open how the methods compare on quiet scenes.

| 720p frame | Hold first | Use next | Half blend | Mode 66 | Modes 67 and 68 |
|---|---:|---:|---:|---:|---:|
| Dive ×2 | 7.77615 | 7.64829 | 6.36597 | 1.75146 | 1.75146 |
| Drum ×2 | 19.45912 | 19.48070 | 15.01845 | 1.10475 | 1.10475 |
| Heel ×2 | 21.06221 | 21.55807 | 17.02878 | 5.32890 | 5.32890 |
| Skiff ×2 | 8.39588 | 8.36484 | 6.96281 | 0.84868 | 0.84868 |
| Wheel ×2 | 25.27747 | 24.92216 | 21.17345 | 2.62290 | 2.62301 |
| **All 55** | **16.39417** | **16.39481** | **13.30989** | **2.33134** | **2.33136** |

Values are mean absolute RGB errors on a 0–255 scale. Each hidden image counts once. The half blend averages the two endpoints per channel and rounds up. The tracking step found 14 fast and 11 moderate pairs. The remaining 30 had too few reliable tracks or too little screen coverage for a speed estimate. Their scores are included. The tracker never guides the interpolation.

### Heel frame 13

The two endpoints put the railing on opposite sides of the crop. A half blend keeps both positions. The interpolated railing is in roughly the right place but loses detail.

Half blend · 105.1364 | Modes 67 and 68 · 6.9635 | Original frame
:---:|:---:|:---:
![Double railing](heel2-blendwin-blend.png) | ![Interpolated railing](heel2-blendwin-68.png) | ![Heel reference](heel2-blendwin-ref.png)

### Wheel frame 13

The projected image replaces blue sky with a bright patch. The blend has lower error in this region. Across the full frame, the interpolated result scores 4.712 against 27.574 for the blend. Mode 66 has the same error here.

Half blend · 13.8830 | Modes 67 and 68 · 50.4626 | Original frame
:---:|:---:|:---:
![Blended sky](wheel2-blendloss-blend.png) | ![Bright patch](wheel2-blendloss-68.png) | ![Wheel reference](wheel2-blendloss-ref.png)

## Drum at ×4

At frame 18 between inputs 16 and 20, the two ropes near the top of the crop soften. Both estimators chose a camera projection. The [trace for mode 67](drum4-67-trace.json) records a horizontal offset of zero, compared with −0.0078125 in mode 66. The trace alone cannot isolate the cause of the regression. Across the full frame, 479,465 pixels changed and mean error increased by 0.2872. The number of pixels with at least one channel off by 64 or more rose from 1,848 to 2,707.

Mode 66 · 3.6077 | Modes 67 and 68 · 5.3634 | Original frame
:---:|:---:|:---:
![Mode 66 ropes](drum4-modeloss-66.png) | ![Mode 68 ropes](drum4-modeloss-68.png) | ![Drum reference](drum4-modeloss-ref.png)

| 720p sequence | Mode 66 | Modes 67 and 68 | Improved | Identical | Worse |
|---|---:|---:|---:|---:|---:|
| Dive ×4 | 4.31465 | 4.31465 | 0 | 15 | 0 |
| Drum ×4 | 1.31691 | 1.36274 | 7 | 0 | 8 |
| Heel ×4 | 13.52615 | 13.52615 | 0 | 15 | 0 |
| Skiff ×4 | 0.94242 | 0.94242 | 0 | 15 | 0 |
| Wheel ×4 | 26.66762 | 26.66762 | 0 | 15 | 0 |
| **All 75** | **9.35355** | **9.36272** | **7** | **60** | **8** |

## Desktop replay

The Linux x86-64 build of [footage.cpp](../../../examples/footage.cpp) at `mode-68-gallery` used GCC 13.3.0, C++17, `-O3 -pthread -DRESIDENT_HEIGHT=720`. The [measurement file](measurements.json) identifies the executable, the input prefixes, every generated stream and each PNG by SHA-256. Mode 66 reproduced all six [previously recorded streams](../seams/measurements.json). The additional ×2 runs use the same source recordings.

Each input contains 24 consecutive RGBA8 frames. For ×2, frames 0–22 supply eleven pairs. For ×4, frames 0–20 supply five pairs with three generated images each. Only the endpoints enter the renderer. The scorer checks generated images against the omitted originals and includes cut decisions. Frame numbers start at zero. The 192 × 96 crops are selected at 8-pixel intervals to show extremes. A crop score and a whole-frame score can move in opposite directions.

From the repository root, verify the adjacent mode traces for the two sequences that changed. The commands compare the shared mode 67 rows and the trace checksums without any recordings. Use [the verification tool](../../../examples/clip_quality.md) with a matching local recording and executable to reproduce the actual pixels.

```sh
python3 -B examples/clip_chain.py docs/progress/turns/wheel2-67-trace.json docs/progress/turns/wheel2-68-trace.json
python3 -B examples/clip_chain.py docs/progress/turns/drum4-67-trace.json docs/progress/turns/drum4-68-trace.json
python3 -B docs/progress/pack.py --turns Neuron-Turns-68.html
```

## Hexagon v73 simulation

The [v73 simulator](../../validation.md#optional-hvx-simulator) reproduced the scalar host hashes on Wheel frames 0–4 at 720p. The first run completed modes 10–56 before a host restart interrupted the log. We reran modes 56–68 with the test loop starting at 56. The two segments overlap at mode 56 and match the full host log through mode 68. Modes 66, 67 and 68 gave the same output hashes at the quarter, half and three-quarter positions, `b74b59ae`, `6a1232a7` and `d1822982`. This one pair does not exercise the Drum regression. No device measurements were taken.
