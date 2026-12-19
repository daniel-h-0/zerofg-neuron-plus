# ZeroFG Neuron+ acknowledgments

ZeroFG — frame generation for mobile GPUs

https://github.com/hy300leosquizz-ctrl/ZeroFG

Copyright 2026 hy300leosquizz and the ZeroFG contributors

Version 1.3.0, commit `2d15f6e935aae056fabb57a8fde196475fb92a77`

Used under [Apache-2.0](third_party/ZeroFG/LICENSE).

The [presenter patches](bench/resident/present) adapt completion polling and optionally change startup buffering and queue depth. The [separate timing experiments](bench/resident/present/link/sustain/vanilla.md) adjust clock recovery and adjacent synthetic display requests. They include context from the ZeroFG presenter. This repository does not vendor the complete host or engine.

See ZeroFG’s [attribution guidance](third_party/ZeroFG/ATTRIBUTION.md), [alternative license](third_party/ZeroFG/LICENSE-GPL-2.0) and [Xenia notice](third_party/ZeroFG/host/xendroid/LICENSE-Xenia) for the portable host dependencies. These notices cover the respective upstream materials. The original Neuron+ code is under `Apache-2.0 OR GPL-2.0-or-later`, the same dual license. [LICENSE.md](LICENSE.md) says what that covers and what it leaves out.
