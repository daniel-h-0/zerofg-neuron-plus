# License

Copyright 2026 the ZeroFG Neuron+ contributors.

The original source code and documentation of ZeroFG Neuron+ in this repository are licensed under either of these, at your option:

- the Apache License, Version 2.0: [LICENSES/Apache-2.0.txt](LICENSES/Apache-2.0.txt)
- the GNU General Public License, version 2 or any later version: [LICENSES/GPL-2.0-or-later.txt](LICENSES/GPL-2.0-or-later.txt)

As an SPDX expression: `Apache-2.0 OR GPL-2.0-or-later`. This is the dual license that ZeroFG uses. The two texts are the ones in [third_party/ZeroFG](third_party/ZeroFG), with Unix line ends.

Chosen on 19 December 2026. The ZeroFG lab suggested it in its notes and the repository owner agreed.

## What it covers

Source files, build and test scripts, and the text and SVG figures of the documentation, as far as the contributors wrote them. That includes the worker, the owner programs, the client (`libzfn`), the motion record producer under [bench/resident/adaptive/stack](bench/resident/adaptive/stack) and the integration source under [integration](integration).

The source of the Zero 02 app was in `integration/droiddeck-zero-02` under this license until 25 December 2026. The same source is at the tag [`dd-zero-02`](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/dd-zero-02/integration/droiddeck), which is older than this file. This license covers it there too, with the same exceptions.

## What it does not cover

| Material | Where | Terms |
|---|---|---|
| Upstream files | [third_party](third_party) | Each upstream's own license, kept beside it. See [NOTICE.md](NOTICE.md). |
| Lines that a patch file quotes from ZeroFG | The presenter patches under [bench/resident/present](bench/resident/present) and the two `zerofg-*-clean-sync.patch` files | ZeroFG's license, which is the same dual license. The lines these patches add are ours and are covered above. |
| Lines that a patch file quotes from DroidDeck | The `droiddeck-*.patch` and `order_integrated.patch` files under [integration/droiddeck-dev/zerosr](integration/droiddeck-dev/zerosr), and `android.patch` and `compositor.patch` at the tag `dd-zero-02` | DroidDeck's license, GPL-3.0. The lines these patches add are ours and are covered above. Either license above lets them be combined with DroidDeck under GPL-3.0. |
| Model weights, and any table or file made from them | Wherever they are. Known examples: `grid_weights.h` and the files under [integration/droiddeck-dev/htp_models](integration/droiddeck-dev/htp_models) | Not licensed by this file. Each set keeps the notice beside it. Their terms are still to be settled. |
| Pictures | Every `*.png` and `*.gif`: under [docs/progress](docs/progress) and [integration/droiddeck-dev/zerosr/figures](integration/droiddeck-dev/zerosr/figures) | Not licensed by this file. |
| Release downloads | The Releases page of this repository | Not licensed by this file. |
| Anything else taken or adapted from another project | Wherever it is | That project's terms. This file licenses only what the contributors wrote. |
| Binaries | None are in this repository | SDKs, drivers and vendor libraries are external and under their own terms. This file grants nothing in them and says nothing about a binary built with them. |
