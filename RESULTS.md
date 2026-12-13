# Where the offload helps

These are prior AYN Thor experiments with the ZeroFG portable presenter. The two tables answer different questions using different modes. They do not establish a single configuration that achieves both results at once.

## How much GPU capacity is available to a second task?

A second process continuously ran 720p ReallyZero while the presenter played a driving clip at a 120 Hz target. Moving generation to Hexagon **mode 37** let that second process finish more work in all 36 matched comparisons.

| Presenter | Second task with GPU generation, jobs/s | With Neuron+ 37, jobs/s | Median paired gain |
| --- | ---: | ---: | ---: |
| 720p ×2 | 361 | 407 | 12.9% |
| 720p ×3 | 356 | 407 | 14.3% |
| 720p ×4 | 351 | 408 | 16.2% |
| 1080p ×2 | 321 | 401 | 24.8% |
| 1080p ×3 | 297 | 401 | 34.9% |
| 1080p ×4 | 277 | 398 | 43.7% |

Each row covers DD-Turnip 1.2.0, 1.4.2 and 1.5.0 in both orders. Each nine-second run contributed the middle six seconds. Gains use paired measurements before taking medians. The 1080p input was enlarged from the same recording. Mode 37 delivered 23,758 of 23,760 expected generated images after qualification. One 1080p ×4 run shortened two pairs. These numbers measure competing GPU throughput. We still need game FPS, power, sustained thermal behavior and end-to-end latency.

## How close are the intermediate frames?

We held out real frames in 45 short clips from two recordings and tested each at ×2, ×3 and ×4. The table averages all 135 cases equally, with 2,700 withheld images per algorithm. Smaller values are better.

| Metric | ReallyZero | Retained layers (37) | Filtered (38) |
| --- | ---: | ---: | ---: |
| Mean absolute RGB error on a 0–255 scale | 2.615 | 2.625 | 2.613 |
| Pixels off by ≥32 in at least one channel | 1.349% | 1.259% | 1.258% |
| Full 32×32 tiles with ≥256 such pixels | 1.605% | 1.401% | 1.400% |

The mean errors are very close. Mode 38 won 69 of 135 cases against ReallyZero. At ×2 the GPU kept a small lead. Errors along the original grid and frame-to-frame changes in error were a little stronger on Hexagon. Compression and uneven source timestamps limit the comparison.

**A remaining question is why some misses form squares.** A 32×32 motion decision can be wrong for part of its support, particularly when two surfaces cross. Mode 43 tests whether an opaque moving pattern and a second translation explain the pair. It falls back to local motion on weak evidence. The tables above do not score mode 43.

For new results, please record the source cadence, extent, multiplier, mode, driver, measurement window and comparator. Report missing frames and failure cases alongside averages. Keep any unshareable recordings local.
