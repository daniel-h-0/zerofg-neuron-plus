# Tests

Checks of single parts, on a Linux PC unless a page says otherwise. The checks of the whole compositor chain are in
[`suite/`](../suite/README.md), the accumulator's picture quality is judged by the [temporal bench](../temporal_bench/README.md).

| Folder | Checks | Run |
|---|---|---|
| [`layer/`](layer/README.md) | The game layer: ledger, settings parser, recording from several threads, frame cap, the shader rewriter | `bash tests/layer/check.sh BUILD` |
| [`native/`](native/README.md) | The NPU workers' protocol and ownership, the Neuron+ queue, starting workers from the app, unpacking the correction | The commands in the page; `bash tests/native/droiddeck_routes.sh DROIDDECK` for the routes |
| [`resolve/`](resolve/README.md) | The compiled shaders against their sources (`check.py`, all of them), and the older four-phase resolve | `python3 -B tests/resolve/check.py OUT --tools NDK_SHADER_TOOLS` |

Run the commands from the `zerosr` folder. What to put in:

- `BUILD`: the finished output of `layer/build.ps1`, with its Vulkan headers and shader samples; the tests are compiled in a temporary folder. `OUT`: a new
  folder for the compiled shaders
- `DROIDDECK`: DroidDeck's source, unpacked and unpatched, as in [the build guide](https://github.com/daniel-h-0/zerofg-neuron-plus/blob/main/integration/droiddeck-dev/BUILDING.md#cross-repository-checks)
- `NDK_SHADER_TOOLS`: `shader-tools/linux-x86_64` in the Android NDK

`check.py` needs the `glslc` of Android NDK 28.2.13676358: another version makes other words from the same source.

## Quality and replay

Use sibling checkouts named `zerofg-neuron-plus` and [`ZeroSR`](https://github.com/daniel-h-0/ZeroSR).
For a different layout set `ZEROSR_ROOT` to the absolute path of the ZeroSR checkout.
From `integration/droiddeck-dev/zerosr`, use Python 3 with NumPy, PyTorch,
Pillow and OpenCV, plus Node.js and a C/C++ toolchain.

~~~sh
export THOR_JOBS=1
python3 -B -m unittest discover -s tests/quality
python3 -B -m unittest discover -s suite/panel
python3 -B -m unittest discover -s temporal_bench/motion
python3 -B -m unittest discover -s temporal_bench/screen
~~~

These checks use fixtures and saved measurements. Repeating a game capture
requires a separate recording. For a cross-check against the reference networks
and the patched compositor, see [Sizes](../README.md#sizes).
