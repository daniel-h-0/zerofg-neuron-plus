# Mode 66 local motion on OpenMW

[Offline comparison](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-66-gallery/Neuron-Mode-66.html) · [Measurements and hashes](measurements.json) · [Blend weights](../../algorithm.md#mode-66-local-motion) · [Earlier modes](../README.md)

Mode 66 changed the generated frames on Wheel ×4 and Heel ×4. All nine changed frames improved on average. Parts of those same frames regressed. The other 77 frames matched mode 65 exactly.

For measurements inside a 32 × 32 square, see the [patch study](../grid/README.md) and [offline viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/grid-66-replay/Neuron-Patches-66.html). The larger crops on this page use different coordinates and can give a different result.

## Wheel, frame 18

The input frames were 16 and 20. At their midpoint, mode 66 reduced the error in this 192 × 96 region. The reference is the original game frame.

Mode 65 · 32.4017 | Mode 66 · 32.1022 | Withheld frame
:---:|:---:|:---:
![Mode 65](wheel4-gain-18-65.png) | ![Mode 66](wheel4-gain-18-66.png) | ![Game reference](wheel4-gain-18-truth.png)

## Wheel, frame 2

Here the inputs were 0 and 4. The local error increased even though the full image scored better. Select **4× zoom** in the viewer to inspect the marked pixel.

Mode 65 · 57.6787 | Mode 66 · 57.9685 | Withheld frame
:---:|:---:|:---:
![Mode 65](wheel4-loss-2-65.png) | ![Mode 66](wheel4-loss-2-66.png) | ![Game reference](wheel4-loss-2-truth.png)

## Heel, frames 2 and 3

The first crop improved. The second crop shows a nearby loss one frame later.

Mode 65 · 14.9310 | Mode 66 · 14.7171 | Withheld frame
:---:|:---:|:---:
![Mode 65](heel4-gain-2-65.png) | ![Mode 66](heel4-gain-2-66.png) | ![Game reference](heel4-gain-2-truth.png)

Mode 65 · 14.9356 | Mode 66 · 15.0146 | Withheld frame
:---:|:---:|:---:
![Mode 65](heel4-loss-3-65.png) | ![Mode 66](heel4-loss-3-66.png) | ![Game reference](heel4-loss-3-truth.png)

## Full frames

Both modes used the same 24 consecutive 1280 × 720 RGBA images per replay. The desktop C++ renderer received every second or fourth image. We scored only generated frames between complete endpoint pairs. RGB error is the mean absolute channel difference on a 0–255 scale. A large error means at least one channel differs by 64 or more.

Replay | Mode 65 | Mode 66 | Lower error, frames | Identical frames | Fewer large errors, pixels
---|---:|---:|---:|---:|---:
| Dive ×4 | 4.31465 | 4.31465 | 0 | 15 | 0 |
| Drum ×4 | 1.31691 | 1.31691 | 0 | 15 | 0 |
| Heel ×4 | 13.52826 | 13.52615 | 3 | 12 | 216 |
| Skiff ×4 | 0.94242 | 0.94242 | 0 | 15 | 0 |
| Wheel ×2 | 2.62290 | 2.62290 | 0 | 11 | 0 |
| Wheel ×4 | 26.67386 | 26.66762 | 6 | 9 | 810 |

There were 1,026 fewer large errors in 79,257,600 pixel positions. Wheel ×4 had three cut decisions in both runs. Mode 65 reproduced its [earlier output hashes](../measurements.json). The comparison checked the frame totals against the independently emitted RGBA data. These desktop measurements give no device speed estimate.

For the viewer we searched for the largest decreases and increases in crop error at eight-pixel intervals, keeping one generated frame on each side of the selected frame. All three views use the same coordinates. The marker identifies the largest channel change in the middle image. The difference view magnifies absolute differences between the outputs by eight. Only the withheld image tells you which version is closer.

## Reproduction

Build [footage.cpp](../../../examples/footage.cpp) at 720p and supply your own raw RGBA sequence. The score file records both modes and checks that differences remain on the local path. Replace `4` with `2` for a two-frame interval.

```sh
g++ -O3 -std=c++17 -pthread -DRESIDENT_HEIGHT=720 examples/footage.cpp -o footage
./footage score 1 1 4 65 66 < input.rgba > frames.csv
python3 docs/progress/pack.py --seams Neuron-Mode-66.html
```

The last command needs only the checked-in PNGs, index and [measurements](measurements.json). Use a new file name. The earlier [mode 65 viewer](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-65-gallery/Neuron-Mode-65.html) retains the wider camera and overlay comparisons.

## Verify a single pair

The [clip tool](../../../examples/clip_quality.md) records the renderer hash, input hash and per-frame errors. The second command regenerates the images and verifies those numbers. Use five consecutive frames and an unused receipt name.

```sh
python3 -B examples/clip_quality.py record ./footage five.rgba pair.json --candidate 66 --gap 4 --frames 5
python3 -B examples/clip_quality.py verify ./footage five.rgba pair.json --candidate 66 --gap 4 --frames 5
```

On Wheel frames 0–4 the two modes differed at 485,604 pixel positions across all three intermediate frames. Mean RGB error on those three frames fell from 18.76007 to 18.74504. The two original frames stayed intact. The full Wheel row above includes four additional pairs.

## Hexagon simulation

The [v73 simulator](../../validation.md#optional-hvx-simulator) and scalar C++ code produced identical test logs for Wheel frames 0–4 at 720p, including the seam fixture and the mode sweep through 66. The last three output hashes in each row cover the quarter, half and three-quarter frames.

Mode | ¼ | ½ | ¾
---|---|---|---
65 | `a6835243` | `6642eaef` | `ceba505a`
66 | `b74b59ae` | `6a1232a7` | `d1822982`

The [test harness](../../../bench/resident/adaptive/test.cpp) checks the vector weights against the scalar rule. Matching output hashes establish agreement on this input. The device and its timing remain untested for this build.
