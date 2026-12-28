# Distinguishing screen content from jittered detail

This experiment estimates where content was drawn at screen coordinates.
Putting the same caption into a projection shifts it with the world.
Changing a numeral or removing the caption can erase one or more stable
features while leaving nearby strokes in place.

Each example contains four original green-channel patches ending at the
current frame. Its label uses the coverage of the drawn overlay on the
current and previous frames. Coverage, painting mode and the identity of
the scene never reach the model. The renderer supplies the phases in RGSS4
order. The directional feature uses the actual change in pixel offset.
No depth, game motion, mask or reference picture is needed at inference.

The first stage looks at four 2 × 2 groups per 4 × 4 cell. It measures
contrast, repeatability at three thresholds and the ability of the local
brightness gradient to explain each of the three consecutive changes.
An edge with little change on one jitter step can still move with the
projection on the other two. A separate feature compares current contrast
against the strongest contrast on the same taps in the preceding three
frames. This preserves the sign when text appears or vanishes.

The next stage sees
the 12 measurements at the centre, their mean across four neighbouring
cells and a wider mean of 16 corner cells. It maps 36 inputs through two
hidden layers of 24 and 8 units to a single logit. A large positive value
supports centring the displayed sample. A moving cell beside a fixed
glyph loses up to two logit points unless its own taps support a repeated
edge or a strong newly appearing stroke. The CPU check mirrors that
penalty before the later spatial and temporal decisions in the compositor.

The pair directions in `jsr_pin.frag` use the jitter and phase errors
already in the push constants. They require the existing consecutive
four-phase source check. Keep the feature extractor, weights and decision
shader together when porting the change. No extra texture reads, passes
or input buffers are required.

## Rebuild the fit

Use a fresh work directory. From this directory on a Linux host with EGL,
OpenGL, NumPy, Pillow, OpenCV and CPU PyTorch, run the following under one
host slot. The training images, checkpoints and generated shader stay in the
work directory. Example generation accepts repeated `--index` arguments for
partial runs. It refuses to replace completed feature blocks.

```sh
work=$(mktemp -d)
g++ -std=c++17 -O2 ../render.cpp -o "$work/render" -lEGL -lGL
python3 examples.py "$work/data" "$work/render"
python3 train.py "$work/data" "$work/model.npz"
python3 weights.py "$work/model.npz" "$work/screen.glsl"
python3 -m unittest test_screen
```

There are 42 independently seeded scrub and mix sequences and 34
procedural thin-line sequences for fitting. The gaps in seed numbers
exclude the forest and town families used in review. Four additional
procedural sequences check the fit. The script prints threshold-crossing
rates during training for five overlapping groups on those four sequences.
These are development checks, separate from end-to-end replay results.
The three input treatments keep world motion and drawn content matched.
They show the world alone, overlays fixed to the screen and overlays
following the current projection. Random timing, occlusion, thickness,
blur, contrast and coverage vary independently of that choice.

The network uses CPU AdamW for 22,500 batches of 1,024 examples with
a cosine learning-rate schedule and seed 7019. Byte equality depends on
the renderer, driver and numerical libraries. Compare exported coefficients
and replay output before adopting a fit from another environment.

## Development fit

The training weights give extra emphasis to changing glyphs and their
counterexamples in uncovered, projected and recently vacated cells. The
80 blocks regenerated with matching features and labels. Repeat fits on
1,219,150 training samples produced the same GLSL with NumPy 2.5.5,
OpenCV 5.1.0 and PyTorch 2.16.0 on CPU. The SHA-256 of the generated
`ui_weights.glsl` is
`246066ae64538d5873f335aada683412b93d74efd6faf933dbae2f45e1361673`.

The four check sequences give these rates above a score of 2. The
original classifier used a single directional comparison and no border
penalty. The rows overlap.

| Sample | Original | New raw | With border penalty |
|---|---:|---:|---:|
| High-contrast fixed | 50.30% | 60.15% | 54.09% |
| Large change | 12.35% | 23.43% | 16.07% |
| Recently vacated | 1.38% | 12.56% | 4.75% |
| Projection-following | 0.07% | 0.27% | 0.10% |
| Uncovered world | 0.44% | 0.41% | 0.30% |

The extra votes on vacated cells are a risk even with the penalty.
Evaluate those regions and the nearby background after reconstruction.
The default post-motion setting is independent of this fit.

## Replay small counters

`numerals.py` overlays 72 counters on a hidden-HUD RGSS4 sequence.
The two halves contain white ink over dim detail and dark ink over bright
detail. Each half has six examples each of fixed, counting, stepping,
blinking, projected static and projected counting numerals. Stroke
widths range from 0.72 to 2.16 source pixels. Source and native reference
coverage are integrated separately. Only the two projected modes take
the jitter at the source. The compositor receives ordinary RGBA and
the source ledger.

Build two host chain executables with the same registration and motion
code. Set `before` and `after` to their paths. Both runs explicitly enable
`post_motion=1` at 1280 × 720 to 1920 × 1080 with `sharp=.2` and
`ms=33`. The test requires 24 consecutive inputs, 17 locked frames and
14 complete registered frames. Starting in this directory, with the
renderer built above, reproduce the reserved counter layout as follows.

```sh
mkdir "$work/tex"
PYTHONPATH=../../spatial python3 - "$work/tex" <<'PYTHON'
import subprocess, sys
import pairs
subprocess.run([sys.executable, "-c", pairs.PATCH, "2394", pairs.TEXTURES, sys.argv[1]], check=True)
PYTHON
"$work/render" "$work/tex" "$work/base" forest rest 24 seed=2394 fps=30 \
  pattern=rgss spp=64 hud=hidden witness=1
python3 numerals.py "$work/base" "$before" "$after" --seed 271828 > "$work/numerals.json"
```

The JSON stores sums over frames 14–23 inclusive, indexed from zero.
Divide `rgb_abs` and `rgb_change_abs` by three times `pixels` for mean
absolute RGB error and mean absolute change in RGB error. Frame 13
provides the first temporal comparison. A severe pixel has absolute
error of at least 64 in any channel. `on` means coverage above 25%,
`fresh` requires zero previous coverage as well, and `vacated` is the
reverse. `ring` counts the full uncovered remainder of each panel with
zero coverage on both frames.

The development layout used forest walk seed 2041 and counter seed
314159. These results use the reserved layout above on a host Vulkan
replay, with only the screen classifier changed. Pool the first four
modes by pixel count for each ink.

| Region | Pixels | RGB error before → after | Change error before → after | Severe before → after |
|---|---:|---:|---:|---:|
| Light ink | 111,928 | 22.791 → 22.140 | 16.693 → 15.598 | 8,904 → 8,344 |
| Dark ink | 115,309 | 16.726 → 16.400 | 11.166 → 10.596 | 2,037 → 1,901 |
| Vacated light | 20,622 | 8.506 → 8.287 | 33.303 → 30.874 | 446 → 414 |
| Vacated dark | 18,264 | 9.903 → 9.487 | 28.974 → 27.889 | 179 → 153 |

The steady-only groups cost 0.010 and 0.023 more RGB error for light
and dark ink. Both projected controls kept the same covered scores on
this layout. On a separate forest blink replay, covered luma errors of
at least 32 fell from 6,548 to 4,724 and vacated errors from 619 to 482.
Two fixed HUD replays (town pan and mix strafe) reduced covered errors
from 2,261 to 2,174 while whole-frame errors rose from 218,040 to
218,191. Keep checking nearby foliage and thin projected detail. These
synthetic cases measure reconstruction and do not establish game-wide
quality, presentation timing or generated-frame behaviour.
