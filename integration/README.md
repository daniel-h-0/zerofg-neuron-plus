# ZeroSR and Neuron+ in DroidDeck

DroidDeck runs PC games on Android and has its own compositor, the part that takes finished game pictures and brings them to the screen. This folder puts two
things into it: **ZeroSR**, which makes each real frame larger and steadier, and **Neuron+**, which makes the frames between.

![Diagram. The game, the GPU and the NPU are three lanes. The jitter layer in the game shifts each frame. On the GPU the compositor upscales it with a network from the NPU, accumulates frames and sharpens the result. Neuron+ on the NPU makes the frames between two results.](droiddeck-dev/zerosr/figures/overview.svg)

| Folder | What it is |
|---|---|
| **[`droiddeck-dev/`](droiddeck-dev/README.md)** | **The current source**, which Zero 13 is built from. Start here |

Each release has a tag with the source it was built from. The oldest is Zero 02, [`dd-zero-02`](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/dd-zero-02/integration/droiddeck). Nothing here needs it.

## Three processes and what passes between them

| Process | Runs | Gets | Gives |
|---|---|---|---|
| The game | ZeroSR's jitter layer | Its settings from a file | Frames, and the *phase ledger*: which shift each frame was drawn with |
| DroidDeck's compositor | ZeroSR on the GPU, pacing, the client of both NPU workers | Frames and ledger | Finished pictures to Neuron+, everything in order to the screen |
| Two private NPU workers | ZeroSR's spatial network; Neuron+ | Pictures in shared memory, requests over a socket | A brightness correction; generated pictures |

The two workers take turns on the NPU's fast memory and otherwise don't know of each other. Neuron+ finds its own motion in the finished pictures: nothing of
ZeroSR's motion search reaches it. Any of them can miss a frame without stopping the others ([what happens then](droiddeck-dev/zerosr/README.md#the-four-stages)).

## Where the code comes from

| Part | Source |
|---|---|
| ZeroSR: layer, compositor, workers, app | [`droiddeck-dev/zerosr/`](droiddeck-dev/zerosr/README.md) |
| ZeroSR's networks and their training | The [ZeroSR repository](https://github.com/daniel-h-0/ZeroSR/tree/main/networks). The weights in use are copied into [`compositor/`](droiddeck-dev/zerosr/compositor), [`npu_sr/`](droiddeck-dev/zerosr/npu_sr) and [`htp_models/`](droiddeck-dev/htp_models/README.md) |
| Neuron+ in the app: mode 70 | **Not** the [`bench/`](../bench/resident) of this checkout. [`prepare_engine.py`](droiddeck-dev/prepare_engine.py) rebuilds the pinned engine from an older commit, two patches and the files in [`droiddeck-dev/zerofg/`](droiddeck-dev/zerofg) |
| ReallyZero, the generator on the GPU | A [ZeroFG](https://github.com/ZeroFGLabs/ZeroFG) checkout, with a [patch](droiddeck-dev/zerosr/app/gpu/README.md) |
| DroidDeck | Its own repository at a fixed commit, with [our patch](droiddeck-dev/zerosr/compositor/droiddeck-cc7a51d-jitter-sr.patch) |

Everything under `droiddeck-dev/zerosr` and `droiddeck-dev/zerofg` is exported from the development workspace; [`EXPORT.json`](droiddeck-dev/EXPORT.json) has the
revision and the hash of every file, and the build refuses files that don't match.
