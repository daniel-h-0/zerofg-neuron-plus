# Native worker checks

Run from the `zerosr` folder on Linux. Use a separate output directory. The
checks exercise the app protocol and worker logic without contacting Android.

The Android paired diagnostic checks 13,299 interior samples in each of six
frames. It marks the two output buffers before reuse, checks the midpoint
against the known moving texture and rejects a constant or stale SR residual.
The thresholds allow for arithmetic variation between devices. Run the CPU
fixtures for 540p and 720p inputs with

```sh
out=$(mktemp -d)
c++ -std=c++17 -O2 -Wall -Wextra -Werror tests/native/pair_check_test.cpp -o "$out/pixels"
"$out/pixels"
```

This check is specific to the moving pattern. For the actual app and
workers, open **Checks → Test NPU SR + Neuron+** with the game closed.
The separate file-based replay still uses unmodified source clips.

## Worker protocol

```sh
out=$(mktemp -d)
c++ -std=c++17 -pthread -Wall -Wextra -Werror suite/protocol_test.cpp -o "$out/protocol"
"$out/protocol"
```

The socket cases include odd-sized feature planes, invalid side or layout,
short buffers, truncated files, extra descriptors, legacy
linear output, unexpected layouts and a signal during a pending completion.
The descriptor count must return to its initial value after each session.
After a timeout, the client stops using its mappings and the connection
cannot carry another request. The compositor has one additional duty. A
missing reply after RUN does not mean the DSP has finished. It shuts down
the sending half of that socket and retains the descriptor until the worker
disconnects. New HTP work, Neuron+ generation and exclusive session opens
stay off the DSP during that interval. Real frames continue. The compositor
checks for hangup without waiting or spinning. A late reply is insufficient.

The queue test below covers 32 retirements with and without a late packet.
It checks that an early lease fails, a disconnect releases the lease and the
descriptor closes. Each Grid session ends with an unconfirmed completion.
These tests model communication faults. They do not exercise a DSP crash.

With `QA` set to an installed QAIRT 2.52.0.261104 SDK, check the daemon
against its own tensor and packet validation code.

```sh
clang++ -std=c++17 -O2 -I"$QA/include/QNN" -I"$QA/share/QNN/converter/jni" \
  -Wno-c99-designator -Wno-reorder-init-list tests/native/sr_service_test.cpp \
  -ldl -o "$out/sr-service"
timeout 8 "$out/sr-service"
```

The service test checks both fixed geometries, fractional requests and
invalid combinations of geometry and layout. It rejects swapped dimensions
even at identical byte counts. A client that stops reading must release the
server promptly when its reply queue fills. These checks do not execute a
model or exercise the phone's DMA-BUF driver. Use the paired app check on
each target to test both.

### Continuous Grid compilation

On a Linux x86_64 QAIRT host, exercise the Android graph builder and
inspect the serialized graph using the SDK. This validates both target
architectures, seven source geometries and the activation format consumed
by the Vulkan decoder. No Android runtime or attached device is involved.
If the host needs a separate LLVM runtime, set `QNN_HOST_LIBS` to its
directory. Scope it to the linker and the two test processes.

```sh
lib="$QA/lib/x86_64-linux-clang"
clang++ -std=c++17 -O2 -I"$QA/include/QNN" -I"$QA/share/QNN/converter/jni" \
  -Wno-c99-designator -Wno-reorder-init-list tests/native/grid_graph_test.cpp \
  -L"$lib" -Wl,-rpath-link="${QNN_HOST_LIBS:-$lib}" -lQnnHtp -lQnnSystem -ldl -o "$out/grid-graph"
for arch in 73 81; do
    LD_LIBRARY_PATH="${QNN_HOST_LIBS:+$QNN_HOST_LIBS:}$lib" "$out/grid-graph" "$arch" || exit 1
done
```

### Shared output layout

The fixed models use one byte per destination pixel. The compositor
unfolds the HTP cells while Neuron+ starts generating the midpoint.
It requests a mapping without a second, linear residual in the HELLO
packet. A worker that accepts replies with `READY.pad = ZSR_CELLS`
and `lin_out_off = 0`. The client then requires cells on every completion
and rejects a linear request before sending it. A legacy worker can still
return both planes and answer with linear rows. Callers that request
linear data, including the standalone pair probe, retain both planes.

| Input | Both output planes | Cells only |
| --- | ---: | ---: |
| 1280×720 | 5,074,944 B | 2,998,272 B |
| 960×540 | 4,673,536 B | 2,596,864 B |

These are the allocation sizes requested from rpcmem for 1920×1080 output.
Both layouts keep the same QNN input and output offsets.

Other supported geometries use `ZSR_FEATURES`. The client must set both
`HELLO.side = ZSR_FEATURES` and `HELLO.pad = ZSR_CELLS`. The input has one
luma byte per source pixel, with contiguous rows even for odd widths.
The response has eight interleaved activation bytes per source pixel.
The worker, client and Vulkan staging buffers all use `zsr_raw_bytes`.
No linear residual exists for this layout. The ordinary worker test changes
from 720p to 1079×607 → 1440×900 and back to the 540p model. It checks
all feature bytes in both paired and standalone operation.

## Request ownership

With Vulkan headers on the host, build the real worker against two host
buffers and a socket pair. No Vulkan library is linked. If only Android
NDK headers are available, add `-idirafter path/to/ndk/sysroot/usr/include`.

```sh
cc -std=gnu11 -O2 -pthread -I. -Icompositor -Inpu_sr \
  tests/native/grid_worker_test.c -o "$out/grid"
timeout 8 "$out/grid"
```

The test holds back the READY response, injects a failed fence, failed
readback invalidation and an exclusive FG lease, then alternates 13 paired
and standalone completions at each geometry. It checks for early reuse of
a claimed input, unexpected RUN messages, mismatched tickets and stale
output after shutdown. The direct cases include unrelated, duplicated
and abandoned command-buffer completions and a callback after shutdown.
Only a submitted paired pass can claim a paired ticket.
The last request never receives a completion. The
service must close and be ready to start on another geometry immediately.

The old client slept for up to 20 × 2 ms per input under the DSP lock
while waiting for READY. The new client opens the connection as the first
fold begins and polls once per input. With READY withheld for 17 inputs
in a Linux socket test, median time inside `jsr_pair_complete` fell from
41.69 ms to 0.05 ms. This measures a startup fault on the host. It does
not estimate steady-state frame time on Android.

### Direct HTP cells

`suite/build_turnip.ps1 -DirectCells` enables the experiment on a replay
build (it calls Windows NDK tools, so it does not build on the laptop). Ordinary replays and app builds keep the image path. A direct
worker copies folded cells to one of two coherent R8 buffers. The shader
reads the buffer using the original HTP layout, avoiding the CPU shuffle
and one image upload. Linear replies and unsupported Vulkan resources
use the existing image upload from the same HTP result.

```sh
cc -std=gnu11 -O2 -pthread -DZERO_HTP_DIRECT_R8=1 -I. -Icompositor -Inpu_sr \
  tests/native/grid_worker_test.c -o "$out/grid-cells"
timeout 8 "$out/grid-cells"
```

Run both worker variants. The tests mark the second row of a cell to
detect accidental layout changes for both scale factors. The direct
variant also refuses an equal or older completion before reading input
or writing an output still visible to a repeat. The render and worker
use the same ordered queue. Reusing this logic across separate queues
would require explicit retirement of every reading submission.

#### Replay measurements

The [Turnip comparison](../../measurements/evidence/turnip/direct-cells.json) covers
an earlier prototype on Thor (Adreno 740 and Hexagon v73), before asynchronous
startup. Each performance run used 96 timed inputs and 1080p output. Separate
window checks used 32 timed inputs. The first 32 sources match the
[F1 window](../../measurements/evidence/turnip/f1-window.json) at both scales.
The 1.2 and 1.6 runs used 128 source frames. The 1.7 runs repeated 32 frames.

For standalone ZeroSR, the median time from queue submission through
offscreen readback fell by 38–67 µs. All 576 corrections applied in each
variant. Each cell shows the image path followed by direct reads, in ms.

| DD-Turnip | 540p input | 720p input |
| --- | ---: | ---: |
| 1.2.0-thor | 1.115 → 1.077 | 1.240 → 1.198 |
| 1.6.0 | 1.129 → 1.062 | 1.212 → 1.174 |
| 1.7.0 | 1.126 → 1.080 | 1.239 → 1.186 |

With Neuron+ active, the image path applied 1,140 of 1,152 corrections
and direct reads applied 1,146. Total time varied in both directions.
At 720p the plain 1.2 median rose from 19.17 to 21.07 ms. The 1.6 median
with simulated jitter fell from 23.30 to 20.08 ms. Time between input
submission and worker result changed by +1.32 and −2.57 ms respectively.
One run per configuration cannot isolate the cause. These tests did
not measure display timing.

All 72 retained window images and 30 single samples matched by SHA-256,
including the generated frames. For a new comparison, point the tool at
two completed replay directories with the same profiles and inputs.

```sh
python suite/check_cells.py IMAGE_RUN CELL_RUN
python tests/native/direct_cells_test.py
```

The tool reports any difference in the saved pixels. It rejects mismatched
drivers or payloads, incorrect source IDs and direct reader conflicts.
`common_sha256` covers the sorted payload manifest except the two different
replay executables. Direct draw counts include warm-up. Correction counts
only cover timed frames. Use `--verify measurements/evidence/turnip/direct-cells.json`
to recheck the archived measurements, since fresh runs have different timings.

## Neuron+ Vulkan queue

Run on Linux with a single lavapipe ICD and a Vulkan loader. Set
`VK_DRIVER_FILES` to the installed lavapipe JSON path on your machine.
The two headers under `tests/native/include` belong only on this test's
include path. The Android app uses DroidDeck and NDK headers.

```sh
export VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json
c++ -std=c++20 -O2 -pthread -Itests/native/include \
  -I../zerofg/bench/resident/present/link tests/native/neuron_queue_test.cpp \
  -l:libvulkan.so.1 -ldl -o "$out/queue"
timeout 30 "$out/queue"
TEST_FAIL_TAIL=1 timeout 30 "$out/queue"
```

The fixture runs the compositor worker and Vulkan commands. It checks 38
source-frame tags and 60 output-slot tags after FIFO reuse at ×2, ×3 and ×4. It
injects a skipped SR source, a refused submission, a fence timeout, a failed
generation and a live cache policy change. An unconfirmed idle must keep
the session and imported buffers alive for DroidDeck's device recovery.

The fixture replaces the DD submit callback, models the DSP response and
uses local Vulkan images in place of shared Android buffers. It follows
foreign ownership transfers but cannot verify a driver's own, Turnip
synchronization or display timing.

### Native Android planes

The worker's nine planes are Android hardware buffers. DMA-BUF import
with an explicit linear modifier needs three extensions that Qualcomm's
own Adreno driver lacks. That driver, and others, can import the same
planes as Android images. Every build probes both. `auto` takes DMA-BUF
where it works and the Android import elsewhere. Set `neuron_import=dmabuf`
or `ahb` in `compositor.conf` to allow only one. There is no list of GPUs
or driver versions.

The Android import passes three gates, in this order:

1. **Probe**, once per device: the Android and foreign-queue extensions,
   their entry points, and an RGBA8 image that the driver says it can
   import, at 1920×1080, for transfers. Blits and fitting also need the
   format's blit and linear-filter features.
2. **Import**, for each plane: one layer, RGBA8, the usage flags that keep
   gralloc's compression off, a stride equal to the width, and a memory
   type both sides allow. The allocation size is the driver's answer.
3. **Layout check**, once per session. Vulkan does not say how an Android
   image is stored. The CPU writes a pattern into the mapped planes, the
   GPU moves three windows by odd distances from each plane to the next,
   and the CPU looks for them where tight rows would put them. Tiling,
   padding, an offset or a hidden copy all miss.

A refusal leaves the real pictures alone and generates nothing. The
reason is in the log, for example `no plane import for neuron_import=dmabuf`.
A failed layout check is final for that device. The ready line ends in
`(9 Android hardware buffer slots, async queued)`.

Overlay receipts record `neuronPlaneImport`, and packaging holds the linked
compositor to it.

On the PC, `tests/native/startup_test.py` simulates tiled, swapped, padded,
offset and hidden storage. `suite/fit_host_checks.sh` runs the backend on
Lavapipe with imports backed by real files. With `ZEROFG_DIR` set to a
ZeroFG checkout it also runs [the portable kit](../../../../../bench/resident/present/link/APP.md#importing-the-planes).

Two programs run on a device. Both use the system driver, or Turnip when
`ZEROFG_TURNIP` names a build beside its loader files. Neither opens a window.

| Program | Needs | Checks |
|---|---|---|
| `neuron_ahb_copy.cpp` | nothing else, any Android device | Probe, import, layout, whole pictures, GPU copy times |
| `neuron_device_test.cpp` | both workers | This backend with the NPU: native, direct blit, scaled and padded sizes |

Build them with the NDK, a ZeroFG checkout, adrenotools and its loader library.
`$ENGINE` is the [prepared engine](../../../BUILDING.md#commands). Its client has the cached
session that the compositor opens:

```sh
ndk="$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin"
link=$ENGINE/bench/resident/present/link
kit=../../../bench
bash "$link/build_inline.sh" "$OUT"
flags=(-std=c++20 -O2 -fPIE -pie -static-libstdc++ -DRESIDENT_HOST_ONLY
    -DVK_USE_PLATFORM_ANDROID_KHR -DZEROFG_ADRENOTOOLS -Icompositor -I"$link"
    -I"$kit/resident/present/link" -I"$kit" -I"$ZEROFG/include" -I"$ADRENOTOOLS/include" -idirafter tests/native/include)
libs=("$LOADER/libadrenotools.a" "$LOADER/lib/linkernsbypass/liblinkernsbypass.a" -landroid -ldl -llog)
"$ndk/aarch64-linux-android33-clang++" "${flags[@]}" tests/native/neuron_ahb_copy.cpp \
    "${libs[@]}" -o "$OUT/neuron_ahb_copy"
"$ndk/aarch64-linux-android33-clang++" "${flags[@]}" tests/native/neuron_device_test.cpp \
    "$OUT/libzfn.a" "${libs[@]}" -o "$OUT/neuron_device_test"
```

On the device, put each [worker](../../../BUILDING.md#commands) in its own
folder with its `libresident_skel.so` and run

```sh
LD_LIBRARY_PATH=/vendor/lib64 ./neuron_device_test "$PWD/720/owner" "$PWD/1080/owner" auto
```

[The Adreno 740 results](../../measurements/NEURON_PLANES.md) cover both drivers.

### Native Neuron+ blits

The regular queued presenter at `5e3228a` can skip the intermediate
output copy with `fg=neuron` and `neuron_blit=1`. Keep the default
`0` as the control. The NPU still generates all phases. The GPU blits
each accepted phase from its completed linear plane to the same display
destination. The real frame keeps its own image.

This requires a native RGBA8 canvas, linear-filter and blit support on
the linear DRM modifier and no fit timing pool. Fitted canvases,
possible per-phase effects, earlier presenters and direct-output passes
retain the ring copies. A fallback changes the transfer path only.

Two output banks cover the two pending jobs. A regular pass borrows
its planes for one recording, acquires only the phases that have
destinations and returns them to foreign ownership in that same
command buffer. A discarded pass never takes a plane. The next writer
of that bank waits on a later input fence on the same queue. Keep that
ordering if the queue depth, display submission or bank count changes.

At 1920×1080 and ×3 the omitted two RGBA8 copies account for 31.6 MiB
of logical reads plus writes per pair. This is a byte count. Actual
traffic and timings depend on the driver. The Vulkan queue test checks
the tags after native blits, rejected offers and ordinary copies. The
DroidDeck host tests exercise slot trimming, the real endpoint, effects,
abort and failed submission against the patched presenter. Neither test
emulates the hardware cost of foreign memory.

### Native SR target exchange

The `5e3228a` queued Neuron+ presenter can retain a native 720p or
1080p RGBA8 ZeroSR result directly. Set `fg=neuron` and start the
session with `neuron_exchange=ready` to allocate compatible real
pictures while keeping the ordinary input copies. Switch to `1`
to enable the trial on the next settings reload. Both `0` and
`ready` keep the control copies. The default `0` at session open
keeps the original allocation. A live change cannot add attachment
support to existing images.

On a successful submission the renderer takes a free tiled image and
leaves the resolved image with the queue. The previous real picture
remains readable until it is consumed or discarded. Both history banks
keep a framebuffer for each of the three rotating display views so a
target change does not require a device-wide wait. The separate DSP
input copy always remains. A rejected submit leaves both owners unchanged.
This is independent of `neuron_blit`, which addresses generated output.

Other presenters, fitted canvases, non-SR inputs, additional effects and
unavailable spare views all keep the input copy. Holding a native 1080p
result avoids one logical copy of 8,294,400 bytes. Compression, cache
traffic and real-frame latency need a device measurement.

The Vulkan queue test in `suite/fit_host_checks.sh` keeps two requests
outstanding, alternates control transfers with exchanges, rejects
submissions, drops accepted jobs and verifies pixels in the real frame,
640×360 and 160×90 blits, DSP input and
generated outputs. It emulates the display owner and the DSP.

### Early HTP submission

The paired 720p and 540p paths accept `early_fold=1` in `compositor.conf`.
It defaults to zero. On an eligible frame, the presenter finishes one
command buffer after folding the new source into the HTP input. A second
command buffer resolves the previous source and records the usual Neuron+
copies. Both go to the same queue. The HTP worker can read the folded bytes
after the first fence. The FG worker waits for the full input fence before
touching the copied image. Each job retains both fences across live changes.
The first accepted split per activation logs `ZeroSR early_fold active`.

If a flight is busy or the extra command buffer cannot be allocated, the
presenter records the ordinary single submission. If Neuron+ declines a
split after recording, the presenter can submit the two buffers together
for the real frame. A failure after only the first submit requires queue
settlement. Neither case permits a GPU-generated replacement.

```sh
cc -std=c11 -O2 tests/native/zero_fold_test.c -o "$out/fold"
"$out/fold"
```

The fold test injects failures at allocation, recording, reset and both
submissions. The queue fixture alternates policies with two inputs in flight.
Its normal run fails the first fence, and `TEST_FAIL_TAIL=1` fails the
second. Both must suppress the midpoint. The effects test in
`suite/host_chain.py` blocks the second command buffer with a Vulkan event,
checks every folded byte after the first fence, then releases the resolve
and checks the displayed source and correction across live changes.

The [scheduling measurements](../../measurements/SCHEDULING.md) distinguish the
instrumented worker estimate from paced readback. Separate spatial
sequence runs of the prototype matched both real and generated images
across 12 pairs at each size. The tracked replay reports
`early_fold requested=… submitted=…` including warm-up submissions.
`python tests/native/scheduling_test.py` checks the archived evidence.

### Neuron+ startup

The presenter starts a request and keeps showing real frames. The existing
worker connects, negotiates all nine buffers and offers them back for
Vulkan import on the presenter. Input geometry, FG mode, worker count,
corner settings and VTCM policy must still match. A change cancels the
offer. Stop interrupts a pending read through a duplicate socket handle.
If the game never sends a frame, the worker closes an unclaimed offer
after two seconds. Successful transport alone never counts as generation.

The queue test stalls both negotiation and cleanup. It checks 400 prepares
and empty output reads, cancellation on stop and unsupported dimensions,
an unsupported format, changed policy, retry cooldown, and expiry without
a single frame. It also verifies that HTP can start while HVX negotiates
a per-pair lease, and cannot run during an exclusive session lease.

A cold-start offscreen test ran private workers on Adreno 740 with
720p input and 1080p output. It compared the original blocking handshake
with the asynchronous prototype. Frame times are milliseconds from the start
of recording the first input to completion of each offscreen copy.
The prepare measurement covers one call. Display latency was not measured.

| Metric | Spatial before | Spatial after | Jitter before | Jitter after |
| --- | ---: | ---: | ---: | ---: |
| Longest prepare call | 176.4 | 3.5 | 182.8 | 4.5 |
| First real frame | 221.0 | 47.6 | 229.0 | 52.7 |
| First generated frame | 274.4 | 283.5 | 281.7 | 306.4 |

Real frames continued during startup. The first generated frame arrived
9 to 25 ms later. All four retained real and generated samples matched.
The steady-state Turnip harness waits for readiness before the measured
loop. It cannot measure this startup tradeoff.

### Real-frame image allocation

DroidDeck submits or aborts the queued read before it begins the next
input on the same Vulkan queue. Its effects cache keeps views by image
handle. The display uses a separate layer buffer after the blit. The
private real images therefore need one slot per pending job. The two-slot
limit leaves DD's six flight fences and both DSP output banks intact.
The input barrier waits for previous shader and transfer reads of that
slot before the next copy.

On lavapipe the six-image and two-image versions produced all 98 expected
tags. The allocation totals below use `vkGetImageMemoryRequirements`.
The barrier counts cover Neuron+ recording for an input and its generated
outputs. Each copy still has the same access and ownership dependencies.

| Resource or call | Six images | Two images and grouped barriers |
| --- | ---: | ---: |
| Real 720p images | 22,118,400 B | 7,372,800 B |
| Real 1080p images | 49,766,400 B | 16,588,800 B |
| Pipeline barrier calls at ×2 | 9 | 4 |
| Pipeline barrier calls at ×3 | 13 | 4 |
| Pipeline barrier calls at ×4 | 17 | 4 |

Allocation alignment depends on the driver. Call counts measure recording
work only. Recheck these assumptions if a future DD path retains the real
image for another queue or presents it directly.

## Private worker startup

Use a fresh directory under the test output. Each copy of the test program
plays one of the worker roles. It checks argument and library paths, sends
its process ID through the inherited socket and exits.

`zero_child.h` includes `zero_app_config.h`, which only a build writes
(`app/native.py` and `app/lab/build_lab.py`). Write
the same one-line header into the output first:

```sh
mkdir "$out/launch" "$out/cfg"
printf '#pragma once\n#define ZERO_ROOT "/data/user/0/com.droiddeck.launcher.zero/files/jitter-trial/"\n' \
  > "$out/cfg/zero_app_config.h"
c++ -std=c++20 -O2 -pthread -I"$out/cfg" tests/native/child_test.cpp -ldl -o "$out/launch/child-test"
(
  cd "$out/launch" || exit 1
  for worker in owner720 owner1080 zsr_npud libzero720.so libzero1080.so libzerosr.so
  do
    cp child-test "$worker"
  done
  timeout 12 ./child-test
)
```

The app waits for a worker directly in the probe or assigns a detached
waiter in the compositor. A failed waiter must leave no child running.
The fixture forces that error and checks that the DSP program never
started. It also verifies the isolated replay's inherited environment,
the app's private environment, missing programs and process cleanup.

### Worker dependencies on Android

The app's Neuron+ workers (`libzero720.so`, `libzero1080.so`) get
`LD_LIBRARY_PATH` with their own folder only. They have no direct
dependency on `libcdsprpc.so`:
[cdsprpc_dl.c](../../../../../bench/resident/present/link/cdsprpc_dl.c)
opens it on first use, through Android's exported `sphal` namespace when
the app's own namespace hides it. No system or vendor folder is named, so
two versions of one library, such as `libbase.so`, cannot mix.

The QNN worker (`libzerosr.so`) keeps `/system/lib64` and then
`/vendor/lib64` behind its folder. Qualcomm's closed `libQnnHtpV73Stub.so`
still failed to open `libcdsprpc.so` without the vendor folder on Android 13.
The standalone launcher uses this order for every worker. Both apply only
to the spawned process. The DSP skeleton path is unchanged.

`build_workers.sh` refuses an owner that links `libcdsprpc.so` directly.
The phone and Lab packaging checks also look for both search paths in the
linked compositor and paired probe. A stale binary in either position
blocks packaging, even with a fresh file digest. Run
`python3 -B tests/native/startup_test.py` to exercise both checks.
This test covers how the environment is built. The Android linker
still chooses the dependencies available in its namespace.

DroidDeck 0.9.2 and later also run `OrphanReaper`, which ends app child
processes it does not know when a session starts. An integration must
add the worker executables to its list.

For a startup failure such as [issue 18](https://github.com/daniel-h-0/zerofg-neuron-plus/issues/18),
first separate dynamic linking from a refused DSP start or an unsupported
canvas. On a device with bionic `--list`, use a private shell directory
containing the exact signed APK's extracted arm64 libraries and run
`sh worker_links.sh DIRECTORY`. Verify the APK and extracted hashes first.
The script asks the linker for the resolution graph of each executable
and available QNN library separately under the three search orders.
It makes no persistent changes. Retain the exit codes and compare
`libbase.so`, `libandroidfw.so` and `libcdsprpc.so` locations. A missing
control dependency is useful evidence. A failure on the system-first
path sets a nonzero script status.

The shell can see different linker namespaces from an app. A dependency
list alone does not prove that all symbols resolve or that a worker can
open a DSP session. Confirm actual startup separately under the app UID
on the affected system. Do not change the device-wide search path.

## Residual unpacking

ZeroSR15 returns nine bytes per cell. The compositor reads sixteen cells
as nine contiguous vectors and looks up each output row in three segments.
ZeroSR20 keeps its existing deinterleave. Byte-array stores let it handle
an unaligned destination without requiring word alignment.

```sh
cc -std=gnu11 -O2 -Icompositor -fsanitize=address,undefined \
  tests/native/unfold_test.c -o "$out/unfold"
"$out/unfold"
aarch64-linux-gnu-gcc -std=gnu11 -O3 -static -Icompositor \
  tests/native/unfold_test.c -o "$out/unfold-arm"
qemu-aarch64-static "$out/unfold-arm"
```

The test checks every byte against the cell coordinates for 1,666 layouts.
It covers both full-resolution outputs, vector tails, guard pages and
16 byte offsets. QEMU runs the ARM instructions for correctness only.

### Thor CPU timing

For a 1280×720 input and a 1920×1080 residual, the table shows the median
and 90th percentile in microseconds per frame. Each CPU ran 31 rounds
of 16 calls per implementation, rotating their order and alternating
between two pairs of 4 KiB-aligned buffers. The benchmark checked every
output byte before timing. All four runs reported zero migrations between
block boundaries. The binary used NDK 28.2.13676358 and `-O3`.

| Logical CPU | Before, median | After, median | Before, p90 | After, p90 |
| --- | ---: | ---: | ---: | ---: |
| 3 | 143.20 | 88.17 | 146.46 | 91.82 |
| 4 | 145.08 | 90.98 | 150.03 | 94.59 |
| 5 | 136.38 | 104.82 | 144.57 | 125.04 |
| 7 | 84.89 | 54.89 | 87.05 | 56.57 |

This isolates the CPU unpack. Its work can overlap Neuron+ dispatch, so
the measured savings of 30–55 µs may be hidden in a full game frame.
The 2× code produced the same ARM64 instructions as before at `-O3` for
both dynamic dimensions and the 960×540 input.

To compare the two implementations independently, copy the older header to
`$out/unfold_before.h`. In this workspace it is available at revision
`75eaa069`. Point `CC` at the target C compiler.

```sh
git show 75eaa069:tools/thor-npu/ideas/jitter_trial/compositor/zsr_unfold.h > "$out/unfold_before.h"
"$CC" -std=gnu11 -O3 -I"$out" -Icompositor tests/native/unfold_compare.c -o "$out/unfold_compare"
```

Run `unfold_compare` on the target CPU. The comparison alternates the
reference and current code. The original four-way run also timed two
experimental layouts. Repeat on the same logical CPU and report the
number of migrations alongside the timings.

## DroidDeck route regression suite

Run `bash tests/native/droiddeck_routes.sh /path/to/clean/DroidDeck` on Linux
with GCC, Python, Git and Vulkan headers. The source tree must be a pristine
DroidDeck cc7a51d, 2943af0, 0525a46 or 8283f43; the runner picks the hook
and test patches to match and prints the hook patch it chose.
The runner patches a disposable copy of the compositor and upstream tests.
The attachment harness compiles the patched commit and scene selection
blocks with stand-in buffers. It checks repeats, replacements, hidden
surfaces and streaming. The other adapters model inactive async work
and a successful source drain.
The route tests exercise the real bridge with stub engine calls, including a
failed configuration followed by retry, a rejected Tier 2 check, and a stopped
Neuron session with an allocated ring. The extracted engine checks use
asymmetric GPU and NPU capabilities.

The P2 tests use fake Vulkan and SurfaceControl calls. They check both Zero
engines, failed submissions, queue cuts and a real frame sent separately
from its extras. A group counts only when the compositor applies all its
buffer transactions or every Vulkan present returns success or suboptimal.
Run the [counter test](../../app/test/metrics_test.c) separately
to check interval and reset behavior. Device performance and display timing
require separate measurements.

## Neuron+ sizes

Fitting is opt-in. Set `neuron_fit=auto` for the staged GPU resize and
edge fill. The default is `off`. Native 720p and 1080p keep their original
transfer path. The NPU generates the extra pictures. Unsupported fits
pass the real pictures through. The experimental `pad` and `scale` modes
and `neuron_fit_canvas=720|1080` override the automatic geometry.
Only `neuron_fit_route=direct` requests partial writes to linear planes.

For a diagnostic run use `neuron_fit_check=1`. At fenced inputs 1, 2, 3,
30, 120 and 300 it counts nonblack RGB, opaque pixels and border mismatches
on the imported plane. Changing this setting on a fitted input reopens
the session. Alpha is only a clue. Compare against a known nonblack source
and reverse route order across launches before attributing black pixels
to a copy. Measure `neuron_fit_time=1` separately with CPU checks disabled.

Run `bash suite/fit_host_checks.sh` with GCC, Clang, Vulkan development
headers, Lavapipe and Khronos validation installed. Set FIT_ICD for a
different Lavapipe manifest and FIT_VK_VALIDATION for a local layer prefix.
The synthetic Vulkan round trip repeats with optimal and linear local images in place of DMA-BUF
imports, and through the Android import. Only [a device test](#native-android-planes) can verify
a driver's foreign ownership and linear writes.
