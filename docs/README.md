# Documents

About Neuron+, the frame generator. ZeroSR has [its own pages](../integration/droiddeck-dev/zerosr/README.md).

## Guides

| Page | What it explains |
|---|---|
| [Algorithm](algorithm.md) | How motion is found and pictures are drawn, step by step, with the [guide to the modes](algorithm.md#mode-guide) and the [memory schedule for 1080p](algorithm.md#1080p-memory-schedule) |
| [Validation and troubleshooting](validation.md) | What to check before trusting a build, and what to do when a run fails |
| [Build](../BUILD.md) | Worker, client and presenter for Android |
| [Presenter](../bench/resident/present/link/APP.md), [inline client](../bench/resident/present/link/INLINE.md) | The two ways a host can use the engine |
| [Examples](../examples/README.md) | One pair, whole clips and scores on a PC |

## Records

Measured on their day, with the mode of their day. They explain why a mode exists. For what to use now, see [which mode](../README.md#which-mode).

| Page | What was measured |
|---|---|
| [Results](../RESULTS.md) | GPU time saved on the Thor, and image error by mode |
| [Cost on the Thor, January 2027](../integration/droiddeck-dev/zerosr/measurements/HARDWARE_PARETO_20270101.md) | The newest times, alone and in games |
| [Mode 71](progress/scroll/README.md), removed | Scrolling games |
| [Mode 70](progress/substep/README.md) | The midpoint at ×2 |
| [Mode 69](progress/clock/README.md) | Camera acceleration, from the times of the source frames |
| [Modes 67 to 69](progress/camera-study/README.md), [turns](progress/turns/README.md) | Camera turns and what the search costs |
| [Modes 65 and 66](progress/grid/README.md), [seams](progress/seams/README.md) | Errors by tile, and seams between the two grids |
| [Mode 64](progress/mode-64-study.md), [mode 63](progress/mode-63-study.md) | Projection, HUD and wide turns |
| [Midpoints](progress/midpoints/README.md), [by pixel](progress/changes/README.md), [F1 at 120 fps](progress/reference/README.md) | Error against frames that were held back |
| [The whole series](progress/README.md) | All of the above in order, and [modes that later ones contain](progress/README.md#modes-that-later-ones-contain) |
