# ZeroFG Neuron+

An experimental Qualcomm Hexagon backend for [ZeroFG’s portable presenter](https://github.com/hy300leosquizz-ctrl/ZeroFG/tree/2d15f6e935aae056fabb57a8fde196475fb92a77/host/portable). The goal is to leave more GPU time for the game while delivering ×2, ×3 or ×4 frame generation.

**Both motion estimation and image synthesis run on Hexagon.** The current implementation uses integer image processing on the v73 HVX vector units. Vulkan still handles input capture, synchronization, postprocessing and presentation. The estimator is independent of ReallyZero, which serves as the GPU baseline.

## Start here

**[Try the visual example](examples/README.md)** to see where a thin stationary overlay breaks up against a moving skyline. You can also supply two of your own frames. The viewer runs locally.

On Linux or WSL with Bash and a C++17 compiler, run the host tests from this checkout.

```sh
bash check.sh
```

These exercise motion, occlusion, scene cuts, the rolling 1080p window, output ordering and worker disconnects using generated inputs. No phone or Qualcomm SDK is needed.

| To review | Start with |
| --- | --- |
| The boundary with ZeroFG | [Four callbacks and buffer lifetimes](bench/resident/present/link/APP.md) · [public header](bench/resident/present/link/consumer.hpp) |
| A required presenter change | [Readiness patch](bench/resident/present/host-poll.patch) · [why polling matters](BUILD.md#presenter) |
| How an image gets made | [Pair pipeline](bench/resident/adaptive/pipeline.h) · [coarse search](bench/resident/adaptive/pyramid.h) · [layer selection](bench/resident/adaptive/consensus.h) · [warp](bench/resident/adaptive/warp.h) |
| How the DSP fits the work in memory | [Worker](bench/resident/worker.cpp) · [band processing](bench/resident/adaptive/bands.h) · [buffer owner](bench/resident/present/link/owner.cpp) |
| What we have measured | [Throughput, error and open questions](RESULTS.md) |
| Building for Android | [Build the client, worker or full harness](BUILD.md) |

## One frame pair

1. The app borrows ZeroFG’s Vulkan Device B. A separate process owns FastRPC and shares its linear image buffers with the app at setup.
2. Once the two source images are ready, the worker estimates their motion. It reuses the pyramid and trajectory decisions across the requested timestamps. A ×4 request produces three different intermediate images.
3. The worker writes directly into the leased output buffers. A completed poll lets the presenter acquire them for sampling. The last reader releases each slot before reuse.

For a first comparison, try **mode 38** at 720p. Mode 29 is a lighter option, mode 37 is the measured offload baseline and mode 43 tests a more specialized two-surface model. The [client](bench/resident/present/link/consumer.hpp) defaults to 37. These numbers identify experiments and can change.

## Where feedback would help

* Is there a cleaner way for the presenter to express completion without a GPU timeline signal, including during drain?
* Which clips best expose a failure when a thin HUD stroke sits over two independently moving surfaces? A pair of real frames and a withheld middle frame are particularly useful.
* How should the host choose between extra filtering and a shorter frame budget?

This is a private working tree for collaboration. It contains source and tests. Device setup, drivers, SDKs, recordings and prebuilt libraries are external. See [upstream credit and licensing](NOTICE.md).
