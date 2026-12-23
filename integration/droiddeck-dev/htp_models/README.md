# The spatial network for the NPU

ZeroSR15 (720p to 1080p) and ZeroSR20 (540p to 1080p) in 8 bits, as [`compile_sr.sh`](../zerosr/suite/compile_sr.sh) turns them into programs for the
NPU. [`build_candidate.sh`](../build_candidate.sh) does that for v73 and v81.

| File | What it is |
|---|---|
| `zerosr*/plan.txt`, `quant.txt` | The layers and their number ranges, made by [`quantize.py`](https://github.com/daniel-h-0/ZeroSR/blob/main/networks/quantize.py) in the ZeroSR repository |
| `zerosr*/model.json`, `NOTICE.txt` | Where the weights come from, and their credits |
| `selftest_model.cpp` | Builds a QNN model from a plan |

The third network, Grid Lite for other ratios, needs no plan: its worker builds it from [`grid_q8.h`](../zerosr/npu_sr/grid_q8.h).
