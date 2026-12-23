# Tests

Checks of single parts, on a Linux PC unless a page says otherwise. The checks of the whole compositor chain are in
[`suite/`](../suite/README.md), the accumulator's picture quality is judged by the [temporal bench](../temporal_bench/README.md).

| Folder | Checks | Run |
|---|---|---|
| [`layer/`](layer/README.md) | The game layer: ledger, settings parser, recording from several threads, frame cap, the shader rewriter | `bash tests/layer/check.sh BUILD` |
| [`native/`](native/README.md) | The NPU workers' protocol and ownership, the Neuron+ queue, starting workers from the app, unpacking the correction | The commands in the page; `bash tests/native/droiddeck_routes.sh DROIDDECK` for the routes |
| [`resolve/`](resolve/README.md) | The compiled shaders against their sources (`check.py`, all of them), and the older four-phase resolve | `python3 -B tests/resolve/check.py OUT --tools NDK_SHADER_TOOLS` |

Run the commands from the `zerosr` folder. `check.py` needs the `glslc` of Android NDK 28.2.13676358: another version makes other words from the same source.
