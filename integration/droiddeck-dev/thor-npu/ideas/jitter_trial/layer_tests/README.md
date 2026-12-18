# Jitter injection checks

The renderer submits an ordinary shadow pass, a depth prepass, a G-buffer,
deferred lighting and a HUD. `--reuse-vp` sets the scene viewport once and
keeps it through the HUD. The reference sets the same viewport in each pass.
For any one mode their pixels should match.

A draw contributes to the phase ledger when the queue accepts its command
buffer and the layer has evidence of an offset. A secondary using the
primary's shader uniform receives the primary's phase when executed.
A discarded recording, a failed submit, a stale phase or incompatible
target sizes cannot supply an active slot. With automatic Y detection the
first SPIR-V frame is unshifted. The renderer checks that frame against a
plain run and checks each subsequent slot against the four-phase sequence.

These counts describe submitted draw calls. A vertex shader can still
reject a vertex with the `w == 1` HUD guard. An indirect draw can have zero
instances on the GPU. Neither is visible to a CPU intercept. The tests use
a single graphics queue. They do not establish multi-queue ordering,
game-specific motion quality or display timing.

## Windows

From the workspace in PowerShell 7, use a fresh build and a Vulkan 1.3 GPU.
The matrix requires dynamic viewport counts, synchronization2 and buffer
device addresses. The regular harness still defaults to Vulkan 1.2.

```powershell
. .\scripts\workspace_runtime.ps1
$py = Resolve-WorkspacePython
$j = 'tools/thor-npu/ideas/jitter_trial'
$check = "$j/layer_tests"
$root = Join-Path (Resolve-Path staging) "jitter-check-$([guid]::NewGuid().ToString('N'))"
& "$j/build.ps1" -WorkRoot $root -TestSpv
& $py -X utf8 -B "$check/check_render.py" --gpu 0 --scratch $root `
    --harness "$root/build/jitter_harness.exe" --layers "$root/out/jitter-trial-windows-x64"
```

Each GPU runs 33 cases and 165 readbacks. Eight layouts exercise inline and
secondary draws, static viewport promotion, dynamic counts, retained state,
dynamic rendering and `vkQueueSubmit2`. Other scenes cover a 2D menu, a slow pan and a
fast turn. Temporary readbacks are removed after each launch.

## Linux host checks

Set `root` to the same build directory in the Linux filesystem namespace.
Run from the workspace with GCC, Python 3, a Vulkan loader, a suitable ICD
and the Khronos validation layer. For a private validation install, put its
manifest directory in `VK_LAYER_PATH` and its libraries in `LD_LIBRARY_PATH`.
The renderer test requires a loader trace proving validation loaded.

```bash
set -eu
j=tools/thor-npu/ideas/jitter_trial
b="$root/build"
x="$j/layer_tests"
o="$root/host"
mkdir "$o"
for test in patch_test state_test recording_test cadence_test; do
    cc -O1 -g -no-pie -pthread -I"$b/include" -I"$b/gen" -fsanitize=address,undefined \
       -fno-sanitize-recover=all -fno-omit-frame-pointer "$x/$test.c" -o "$o/$test"
done
"$o/patch_test" "$b/spv_tests/vk10_basic.vert.in.spv"
"$o/state_test"
"$o/recording_test"
"$o/cadence_test"
cc -O2 -I"$b/include" -I"$b/gen" "$j/harness/jitter_harness.c" -o "$o/render" -ldl -lm
cc -O2 -I"$b/include" -fPIC -fvisibility=hidden -shared -Wl,-Bsymbolic \
   "$j/jitter_trial_layer.c" -o "$o/libVkLayer_thor_jitter_trial.so"
cp "$root/out/jitter-trial-linux-aarch64/VkLayer_thor_jitter_trial.json" "$o/"
python3 -B "$x/check_render.py" --harness "$o/render" --layers "$o" --scratch "$o" --validation
```

`cadence_test.c` runs the present hook with a simulated clock, driver and
shared ledger. It checks pacing after an expired receipt deadline, including
a fixed frame cap, missing data and live setting changes. It measures no GPU
or display timings.

For data races compile `recording_test.c` separately with
`-fsanitize=thread`. For timing use `-O3` without sanitizers and run with
`--bench`. It reports elapsed wall time divided by the total draw count
across the recording threads. A mock driver counts vertices. GPU time
and the cost of a real driver are outside this measurement.

## Private Turnip replay

Use an existing private suite kit for `$kit`. This build uses DroidDeck's
Vulkan loader and adrenotools. The single-instance test adapter links the
layer only inside the renderer process. It verifies the Turnip driver ID.
It does not exercise Android layer discovery or the game launcher.

```powershell
& "$check/build_turnip.ps1" -Kit $kit -LayerBuild $root -Output "$root/turnip"
```

Use the contents of `turnip/bundle` in a fresh executable test directory.
Supply the verified private driver copy at `driver/libvulkan_freedreno.so`.
Keep the renderer and libraries executable. From that directory run
`sh ./mini.sh 960`. Add `dynamic` after the width to use Vulkan 1.3 dynamic
rendering, dynamic viewport counts and `vkQueueSubmit2` together.
A 960×540 run writes about 104 MB under `result/`.
Use `480` for a 26 MB check. Each run writes ten five-frame streams and
eight ledgers. Keep the launch log with the two binary hashes. Score the
copied result directory on the host.

To test viewport storage, run `sh ./mini.sh 960 static` in a fresh bundle.
This arms both modes. Each explicit stream uses pipeline-defined viewports
and a secondary command buffer. The comparison stream reuses one dynamic
viewport. The CPU tests also overwrite the application's viewport array
and destroy the linked pipeline library before the first bind. They check
every viewport count from one through sixteen.

```powershell
& $py -X utf8 -B "$check/report_mini.py" $resultDirectory
```

The scorer compares every RGBA pixel in each explicit/reused pair,
counts black pixels including the interior, and checks the ledger against
each frame's difference from the plain reference. This fixture has no
intentional black pixels.

## CPU and memory costs

`build_turnip.ps1` writes an independent Android executable to
`turnip/cost`. Run it with execute permission in an empty working directory
without game or layer environment overrides. It creates `cost.conf`,
`cost.skip` and `cost.ledger` and refuses to overwrite them. This test
uses mock driver calls and local files. It needs no services or GPU.
On Linux use `cc -std=gnu11 -O3 -I"$b/include" "$x/cost_test.c" -o "$o/cost"`.
Avoid timing file operations through a remote or WSL-mounted filesystem.

Each time is the median of 15 batches. The synthetic frame has 25 passes,
500 graphics pipeline binds and 1,000 draws. Its checks require exactly
12 shifted passes, 480 shifted draws, three uniform updates and six
barriers. The receipt test starts with the matching acknowledgement
already written. It excludes real queue delays, GPU execution and
presentation.

With dynamic viewports the layer now requests 12 bytes per graphics
pipeline, down from 424. A promoted static pipeline adds 24 bytes for
each viewport it actually uses. Each 64-bit command buffer record drops
from 1,016 to 600 bytes. These are payload sizes before allocator overhead.
The handle table and locking rules are unchanged.

## Results on 2026-12-17 and 2026-12-18 UTC

| AYN Thor, Adreno 740 | Mesa revision | Size | Layer SHA-256 prefix |
|---|---|---|---|
| DD-Turnip 1.2.0-thor | `8f10654105` | 960×540 | `a6945c9ec8d6` |
| DD-Turnip 1.6.0 | `dbfb907dbf` | 960×540 | `a6945c9ec8d6` |
| DD-Turnip 1.7.0 | `d3833b65ac` | 480×270, 960×540 | `a6945c9ec8d6` |
| DD-Turnip 1.7.0 with dispatch cache | `d3833b65ac` | 960×540 | `3f66b1047389` |
| DD-Turnip 1.7.0 with attachment checks | `d3833b65ac` | 960×540 | `a31bebd0bdbb` |
| DD-Turnip 1.7.0 with Vulkan 1.3 dynamic rendering | `d3833b65ac` | 960×540 | `a31bebd0bdbb` |
| DD-Turnip 1.7.0 with compact records and static viewports | `d3833b65ac` | 960×540 | `cb943ee862fe` |

All eight runs passed, including both Y conventions and 64 phase ledgers.
Across 400 readbacks there were no black pixels and zero differences in
75,168,000 explicit/reused pixel comparisons. Each of the ten 960×540
streams had the same SHA-256 across these driver and layer builds.
The older negative-height black tiles on 1.6.0 did not reproduce
in this isolated path. A game using another loader or command sequence
still needs a live check.

The RTX 5080 and AMD Radeon on Windows and Lavapipe on Linux passed 99 runs
and 495 readbacks combined. Lavapipe used synchronization validation.
Before viewport restoration, changing only how often the viewport was
set changed 64,946 of 648,000 positions on NVIDIA and 70,233 on AMD.
The corrected paths match on both GPUs.

A Linux host timing comparison against the previous lookup implementation
used 20 samples per thread count, alternating build order. Median aggregate
nanoseconds per draw fell from 11.56 to 4.42 for one thread, 29.39 to 3.01
for two, and 75.82 to 2.08 for four. The fixed 4 KiB cache per 64-bit
device leaves collisions to the full handle map. The threaded test also
cycles 24,576 short-lived handles through allocation and pool destruction.

The Android CPU check on Thor gave the following median times. Each build
ran once, so the small timing differences do not establish a speedup.

| Operation | Previous records | Compact records |
|---|---:|---:|
| Record one synthetic frame | 19.39 µs | 19.02 µs |
| Bind one graphics pipeline | 13.08 ns | 13.26 ns |
| Reload settings and skip list | 4.30 µs | 4.08 µs |
| Publish one ledger entry | 0.79 µs | 0.74 µs |
| Read a ready receipt | 1.68 µs | 1.69 µs |
| Read through an already open descriptor | 0.18 µs | 0.19 µs |

Settings reload every 500 ms. Reading a ready receipt through a persistent
descriptor could save about 1.5 µs per frame here. The layer keeps its
existing open/read/close behavior to avoid coordination with the ledger
writer when a descriptor is closed or a file is replaced.
