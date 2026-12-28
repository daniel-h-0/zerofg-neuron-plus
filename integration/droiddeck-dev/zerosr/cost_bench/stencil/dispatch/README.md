# ReallyZero command recording and shader trials

These private trials keep the ordinary GPU ZeroFG export as the control.
Each one aims to save work while producing identical output. None changes
the app, the default export, the optional foreground repair or the Neuron+
runtime. Dropping the scratch directory removes the trial. The suite archives
carry this guide and its scrubbed software receipt. The replay sources and
full timing summaries remain in the Thor checkout.

## Results on software Vulkan, 27 December 2026

**The descriptor change removes redundant updates.** It leaves the shaders
alone. Only the first pyramid level sees external images. The active pyramid
pipeline needs those two images only on the first phase of a pair. Later
levels have immutable, valid placeholders pointing to their read-only finer
inputs. Later phases also skip rebinding the crop pass they never execute.
The replay counts calls to `vkUpdateDescriptorSets` and writes during the
requested interpolation calls, excluding setup and any abandoned recording.
In the measured direct RGBA8 configuration every call writes one descriptor.

| Output | ×2 | ×3 | ×4 |
|---|---:|---:|---:|
| 720p | 32 → 10 | 64 → 18 | 96 → 26 |
| 1080p | 36 → 10 | 72 → 18 | 108 → 26 |

Each resolution covers the [paired stencil cases](../README.md) with
53 pairs and 105 withheld phases. The two independent engines returned
identical RGBA bytes in all 210 comparisons.

Two supplemental checks used the archive with this change. On twenty
original 720p recordings all 1,786 generated RGB digests matched the
ordinary archive. The cut and overlay screen matched all 896 rows,
including 448 after discarding an unsubmitted command buffer. For audit,
the ordered registered rows without the runner column hash to
`99cec0feac228de4b599f9f17a794b71525a5eb5be0630087b7bdc97831828d1`.
The overlay rows without pair time hash to
`7c9c65e2bfeb30472c3ce3362d410bb294bd1bdda40edc72219c51ef5669c137`.
Both use tab-separated values without a header, ending each row in LF.
These two larger screens used separately retained workspace fixtures.

**All five shader variants preserved every RGBA byte.** At 720p the
[twenty recordings](../witness/README.md) contribute 160 pairs and 280
phases. At 1080p the 53 stencil pairs contribute 105 phases. That makes
1,925 comparisons against the ordinary modules. All used ReallyZero Auto,
direct RGBA8 and the local Lavapipe driver with synchronization validation.
Additional small checks of Compat, packed output and forced output transfer
covered 14 phases at 720p and eight at 1080p per route.

* `agree` skips the second motion check once the first endpoint meets
  the agreement threshold. The doubt test uses the smaller error.
* `drop` also skips both checks when luma disagreement alone sets doubt.
  The placement test can still clear doubt by clearing both errors and
  the disagreement together.
* `scalar` accumulates the 9×9 cleanup votes as integers.
* `packed` stores four overlapping horizontal vote counts in one word.
  One row needs twelve distinct bits. A vertical sum cannot exceed 81
  per byte. In the 16×16 configuration this reduces the intermediate row
  array from 1,536 to 384 bytes.
* `combo` combines `agree` with `packed`.

The shortcuts are limited to the exact pinned specialization. Its final
pass can set motion agreement bit 64 and never sets alternate-motion bit
128. Avoid transplanting them to a build that can set both. The packed
row implementation requires a tile width divisible by four.

The shader replay uses one ordinary library and separate engine instances.
A local module selector verifies the original SPIR-V bytes before replacing
a shader at creation. The linked table contains 18 distinct modules across
six configurations. The ordinary rebuild matches all six shipped modules.
The descriptor replay links separate ordinary and trial libraries.

[Software receipts](software.json) cover the four direct Auto schedules.
The digest includes all ordered CSV fields except timings, without a header,
using commas and a trailing LF per row. The checker also verifies timing
consistency across phases and the original input CRCs. These checks establish
the sampled output and update counts. Hardware results below cover two
drivers. Paced presentation requires separate measurements.

## Thor measurements, 27 December 2026

The combined agreement check and packed cleanup reduced GPU time in
**848 of 852** timed comparisons. The shader replay compared 15,400
generated pictures across five options and four rounds, including warmup
and retry. Each matched the ordinary RGBA bytes. The independently recorded
ordinary CRCs also matched both drivers. Below are median paired changes
in milliseconds. A negative value means the option finished sooner.

| Driver and height | agree | drop | scalar | packed | combo | combo ×2 | combo ×3 | combo ×4 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| System 720p | −0.065 | −0.013 | +0.0001 | −0.033 | −0.110 | −0.078 | −0.140 | −0.220 |
| Turnip 720p | −0.084 | −0.008 | +0.0001 | −0.025 | −0.118 | −0.095 | −0.139 | −0.229 |
| System 1080p | −0.149 | −0.025 | +0.004 | −0.245 | −0.431 | −0.255 | −0.461 | −0.729 |
| Turnip 1080p | −0.179 | −0.001 | +0.006 | −0.186 | −0.366 | −0.246 | −0.393 | −0.656 |

Both order-specific medians favored `combo` in every row. The 90th
percentile of the paired changes ranged from −0.227 to −0.060 ms.
720p uses recordings and 1080p uses constructed scenes, so the difference
between heights also includes a content change.

The separate descriptor study used the same 53 constructed pairs at each
height. All 2,520 comparisons were identical and all update counts matched
the table above. Its median paired CPU changes in microseconds were −7.11
and −7.60 on the system driver at 720p and 1080p, and −1.90 and −2.94 on
Turnip. At 1080p the CPU medians reversed sign with the ordinary engine
first (+18.93 and +1.35 µs). Across configurations, median GPU changes
ranged from −0.0004 to +0.0087 ms. Count the reduction in descriptor
updates as proven. Treat elapsed CPU savings as sensitive to order.

The workspace file `hardware.json` contains summaries for all options,
multipliers and both orders, together with the packet and original CSV
digests. Add `--recorded` to the score command below to check the exact
historical measurements. The ordinary command also admits a fresh timing
sample from the same verified packet.

## Reproduction

Read [the parent build notes](../README.md) for the tools and absolute
scratch paths. Begin in this directory. `WORK/plain` must be a clean ordinary
export. Keep scratch outside the input trees. On the shared host use
`scripts/host_slots.py run --want N --` around long builds and replays.
The builds use the granted `THOR_JOBS` limit. The tests require no driver.

```bash
python3 -B test_dispatch.py
python3 -B dispatch_option.py "$WORK/plain" "$WORK/one-option" descriptor
```

The last argument also accepts `ref` or any shader name above. The tool
copies the approved tree, applies only its selected change and validates
all resulting hashes. Each destination must be new.

```bash
python3 -B ../packet.py "$PACE" "$WORK/scenes"
python3 -B ../witness/pack.py pack "$CAPTURES" \
    ../../../measurements/evidence/temporal/recordings-26.json "$WORK/clips"
export VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json
export LP_NUM_THREADS="${THOR_JOBS:-1}"
for mode in descriptor shaders
do
    out="$WORK/host-$mode"
    python3 -B rebuild.py "$mode" "$WORK/plain" "$DD" "$out" || exit 1
    for h in 720 1080
    do
        src="$WORK/scenes"
        if [ "$h" = 720 ] && [ "$mode" = shaders ]; then src="$WORK/clips"; fi
        (cd "$src" && GPU_SMOKE=1 "$out/replay/fg-$h") > "$out/host-fg-$h.csv" || exit 1
    done
    python3 -B scores.py "$mode" "$out" --host || exit 1
done
```

For Android append `--ndk "$ANDROID_SDK_ROOT/ndk/28.2.13676358"` to
`rebuild.py` using a new destination. Both arm64 builds were checked at
720p and 1080p. CMake embeds debug paths before stripping. In a new
directory only the 20-byte GNU build ID differed. The verifier reports
the actual file digest and checks every other byte by substituting the
original note value in memory. Device receipts require the original,
unmodified executable and packet SHA-256 digests. The scripts never
deploy or open a device connection.

## Interpreting a hardware receipt

Run `python3 -B scores.py MODE RECEIPT_DIRECTORY` for the corresponding
private capture. The checker requires the original packet manifest, both
drivers, both heights, complete schedules and the ordinary direct output
CRCs recorded by the earlier comparisons. The first round warms the engines.
The final round deliberately abandons a recording before retrying. The
shader kit rotates and reverses the order over two scored rounds. The
descriptor kit alternates the first engine over four scored rounds.

The score counts each pair once per measured round, regardless of how
many phases the pair produces. GPU timestamps cover interpolation,
excluding input upload and readback. Descriptor CPU time covers the
interpolation calls, including the common counter hook, excluding queue
submission and waiting. The paired change is the median of trial minus
ordinary on identical inputs. P90 uses nearest rank. Both engine orders
are reported separately. Neither counter measures scanout, source cadence
or the cost of an entire frame.

## Combining the two changes

A second Thor replay used the same 53 constructed pairs for each driver
and height. This time both engines were linked separately. The trial used
the exact combined shaders and reduced descriptor writes together. The
paired control retained all original shaders and bindings. Each of the
2,520 output pictures matched its control, including retry after abandoning
a recording. The measured rounds favored the trial for **841 of 848**
pair timings on the GPU.

| Driver and height | Faster GPU pairs | GPU median Δ (ms) | GPU P90 Δ (ms) | CPU median Δ (µs) |
|---|---:|---:|---:|---:|
| System 720p | 210/212 | −0.205 | −0.088 | −8.52 |
| Turnip 720p | 210/212 | −0.159 | −0.096 | −3.20 |
| System 1080p | 211/212 | −0.416 | −0.207 | −9.92 |
| Turnip 1080p | 210/212 | −0.387 | −0.223 | −4.30 |

CPU recording on the system driver at 1080p still depended on order
(+15.63 µs ordinary first, −38.07 µs trial first). The timing excludes
submission, so don't add CPU and GPU savings together. The two 720p
timing tables use different content.

After each measured run, two fresh engine pairs covered 56 additional
comparisons in total. Each order had fresh construction, a continuation,
a held picture, missing identities, rejection of aliased output and zero
phase followed by abandon and retry, a declared cut and nearest mode.
Both versions agreed exactly. Separate software checks covered these
seven cases in both orders plus nine generated phases per height on
Compat, packed output and transfer output. All 896 software cut and
retry rows agreed with their controls excluding fills and time.

With no application pipeline cache in this replay, creating and resizing
a fresh engine took 277–287 ms on the system driver. After a 250 ms pause,
the first ×2 recording still took 56–66 ms. The first ×4 recording after
another pause took 41–46 ms. Both engines incurred that startup cost.
Turnip in the same test took 1.4–2.1 ms for creation and resize and under
0.4 ms for each first recording. The process and driver had already run
the timing comparisons. These numbers cannot establish cold app startup
or an idle power state.

The private checkout includes `joined-results.json` with all timing
summaries, extra samples and CSV hashes. The build checks the six
different shader arrays in both linked variants. They need unique
symbols because some prebuilt arrays have global scope. Reproduce
from this directory in an external scratch tree.

```bash
python3 -B joined.py option "$WORK/plain" "$WORK/joined"
python3 -B joined.py replay "$WORK/plain" "$DD" "$WORK/joined-host"
for h in 720 1080
do
    path="$WORK/joined-host/host-fg-$h"
    (cd "$WORK/scenes" && GPU_SMOKE=1 "$WORK/joined-host/replay/fg-$h") \
        > "$path.csv" 2> "$path.err" || exit 1
done
python3 -B joined.py score "$WORK/joined-host" --host
```

Append `--ndk "$ANDROID_NDK_HOME"` to the replay build for arm64 in a
new directory. For a hardware capture omit `--host` when scoring. The
`option` command makes the standalone comparison tree for the tested
device. Select a compatible driver before running it.

## First-use and cache controls

The production Auto export builds two implementations with a private
selector. The six alternative arrays have internal linkage. Android's
stock ABI gate still runs. An additional dynamic-symbol check refuses
private data and C++ helper names, including those the stock comparison
ignores. We relinked an ordinary and a dual library against the same
Android objects on 5e3228a. All 1,472 defined dynamic symbol names and
types were identical. This comparison covers linking. Launch and gameplay remain
separate tests.

The independent startup study uses that export. All device jobs open
a fresh renderer for each comparison. They leave the process and driver
alive between cases. No timing here is whole-app startup, scanout or a
power measurement.

### Cache

The first executable exercises the real private compositor cache helper
in a disposable folder with the current driver. It makes a bootstrap
cache on clean teardown, then rotates five conditions through every
position in five rounds. Each fresh-cache trial owns a different empty
folder. Restores read the original file without updating it.

* Leave the callback unset.
* Use an empty application cache, then save it.
* Restore the bootstrap cache.
* With caching off, record all ×4 phases and abandon the batch without
  submission before the first real record.
* Repeat the abandoned preparation with a restored cache.

Every arm waits 250 ms after setup and any preparation, then generates
a ×2 picture and the three phases of a fresh ×4 pair. Output is compared
in full to the bootstrap results. The wrapper counts compute pipelines
and measures their creation time as a subset of the stage containing
them. The combined CPU figure sums creation, resize, optional preparation
and the two recordings. It excludes the voluntary wait, uploads, queue
submission, readback and teardown. A shorter first recording that merely
moves the same work into preparation should not be called a speedup.

The callback borrows a Vulkan handle for each pipeline creation. A cache
file can be empty except for its header, and a successful load alone
says nothing about avoided compilation. Measure the timings and file size
together.

### Output format

The second executable compares the current Auto route with a separate
copy containing only `first-use.patch`. Both engines have the same
shaders and descriptor schedule. The ordinary initialization makes the
packed middle and cleanup pipelines before the output format is used.
A direct RGBA8 middle then compiles a second pair. The experiment builds
the direct pair first when supported, reserves the packed variants for
an actual packed or transfer destination and leaves the phase variant
lazy. A crop is only accepted for packed real inputs, so the experiment
also skips that pipeline on RGBA8 inputs.

Both runs allocate RGBA8 targets with storage and transfer support.
The caller alternately declares storage or a transfer-only subset.
Each iteration covers direct ×2 and ×4 followed by transfer ×2 and ×4,
then reverses that route order on a fresh object. There are six rounds,
swapping which engine runs first. Every picture must match in full. The
control is specifically sensitive to the cost of moving missing pipelines
into the first transfer or the first route switch. The hardware jobs
run without an application cache so the cache experiment cannot hide
that cost.

The host also covers physical transfer-only allocations, packed targets,
packed source crops, both measured driver identities, one older version,
another model, native llvmpipe and explicit Compat, Modern and Qcom
backends. Host-only injection changes the identity used by the selector.
Feature and format queries still reach llvmpipe. The Android binary
contains no injected identity. These tests prove branch selection,
pipeline counts and output agreement on software Vulkan. They provide
no vendor timing data.

### Reproduce in an isolated folder

Use the approved Auto source export, the same DroidDeck checkout and
the slot wrapper for long parallel builds and runs. The helpers accept
either measured tree and can reconstruct the earlier control in a fresh
copy. The commands below have no device access.

```bash
python3 -B test_cache.py
python3 -B cache_probe.py "$AUTO" "$DD" "$WORK/store"
python3 -B first_use.py "$AUTO" "$DD" "$WORK/steps"
export VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json
export VK_ICD_FILENAMES="$VK_DRIVER_FILES" LP_NUM_THREADS="${THOR_JOBS:-1}"
python3 -B first_matrix.py "$WORK/matrix" --run "$WORK/steps"
mkdir "$WORK/host"
for h in 720 1080; do
    (cd "$WORK/host" && "$WORK/store/replay/fg-$h" > "host-fg-$h.csv")
    cp "$WORK/matrix/base-$h.csv" "$WORK/host/host-step-$h.csv"
done
python3 -B cache_report.py "$WORK/host" --host
python3 -B first_report.py "$WORK/host" --host
```

For Android append `--ndk "$ANDROID_NDK_HOME"` to both build commands
using fresh output directories. Then run the following offline checks
on the rebuilt pair and the owner-retained hardware capture.

```bash
python3 -B check_startup.py "$WORK/store-arm" "$WORK/steps-arm" "$ANDROID_NDK_HOME"
python3 -B cache_report.py "$CAPTURE"
python3 -B first_report.py "$CAPTURE"
```

The packet manifest is pinned in `cache.sha256`. The two cache probe
executables retain their `fg-` names. The two separate first-use
comparisons have a `step-` prefix in the packet. The ELF check prints the
actual digest and admits only the 20-byte GNU build ID if a rebuild used
a different directory. No program, cache data, or app file is rewritten
by that check.

### Thor, 27 December 2026

Results are in `cache-results.json`, `first-results.json` and
`first-matrix.json`. The owner ran both Android executables at each
resolution on the same two measured drivers. No readback differed.
The cache test produced 416 pictures on 104 fresh engines. The format
test compared 384 pictures from 48 paired starts, 96 engines in all.
The host format controls added 352 paired pictures across 22 cases.
The host cache check also repeated the five modes and bootstrap at
both resolutions. Both host builds used Vulkan synchronization
validation on llvmpipe.

Combined CPU milliseconds through first ×2 and ×4, per-condition medians

| Driver | Height | Off | Empty | Restored | Prepare | Restored and prepare |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| System | 720 | 378.574 | 354.264 | 4.505 | 371.150 | 5.422 |
| System | 1080 | 380.623 | 356.830 | 5.167 | 370.541 | 4.923 |
| Turnip | 720 | 1.838 | 322.090 | 2.092 | 2.028 | 2.187 |
| Turnip | 1080 | 2.295 | 320.846 | 2.561 | 2.230 | 2.542 |

* Each system cache was 252,148 bytes including the wrapper. Fresh
  saves took a median 0.474 ms. Restores removed most of the observed
  system construction and first-record costs. Pre-recording all
  phases alone still costs about 90 ms before the real submissions.
* Turnip produced a 175,149-byte file. This driver was already fast
  with the callback unset within the same process. Supplying a fresh
  empty application cache made it much slower. Leave the existing
  explicit choice alone. A system-only setting must exclude Turnip.
* Through the first direct middle, building RGBA8 first saved a
  paired median 56.836 and 57.013 ms on the system driver at 720 and
  1080. It cost 52.102 and 53.849 ms when transfer came first. All
  six fresh pairs at each resolution agreed on each direction.
  Through the switch, all four median deltas were within 2.2 ms of
  zero. Turnip deltas through the first middle or switch were within
  0.1 ms of zero. Keep this alternate as a lab control.
* Process recreation, durable app saves, mixed SR and FG workloads,
  steady-state frame costs and the signed app need separate controls.
  A cache hit in this study only proves reuse with a fresh engine,
  the same binary and the same live Vulkan device.

### Fresh-process and steady-state check

The historical system-only and all-effects probes below use their exact
measured callback, pinned as `system-provider.h`. It stays in this lab
directory. The current private renderer builds its own provider from
the compositor source.

The new optional system-only policy belongs to the renderer. The setting
is effective for explicit ZeroFG GPU, bypasses the SR provider and shares
no file with the old all-effects policy. Both settings remain off in the
ordinary profile. The probe extracts the actual private provider and policy
from the compositor header. It adds isolated renderer globals and the same
app cache helper. The local file persists only across that cell’s processes.

Every process creates two identical Auto engines and alternates which
one runs first. One engine disables the cache and the other requests the
new policy. The first process starts in an empty directory, records ×2
then ×4 and exits cleanly. Subsequent distinct processes recover the
file and repeat the sequence on a new logical device. All runs check the
entire readback against the other arm, stale handles after closure,
descriptor counts and the number of pipeline requests. Zero pipeline
requests are allowed in steady state. The first ×2 and ×4 fingerprints
on Android must agree with the preceding cache study.

Android adds twelve hot pairs in each of four subsequent processes per
cell. The software validation substitutes only the physical properties
seen by the cache selection callback. The actual software engine stays
on its fallback path. It runs two reloads with three hot pairs each.
At both 720 and 1080 it restored a 56-byte file, the wrapper and Vulkan
header alone. These runs validate handling, output, and synchronization.

```bash
python3 -B reload_probe.py "$AUTO" "$DD" "$WORK/reload"
export VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json
export VK_ICD_FILENAMES="$VK_DRIVER_FILES" LP_NUM_THREADS="${THOR_JOBS:-1}"
for h in 720 1080; do
    mkdir -p "$WORK/processes/$h"
    for r in -1 0 1; do
        (cd "$WORK/processes/$h" && "$WORK/reload/replay/fg-$h" "$r" > "$r.csv" 2> "$r.err") || exit 1
    done
done
python3 -B reload_report.py "$WORK/processes" --host
python3 -B reload_probe.py "$AUTO" "$DD" "$WORK/reload-arm" --ndk "$ANDROID_NDK_HOME" --check
python3 -B reload_report.py "$RELOAD_CAPTURE"
```

The NDK control uses the same 20-byte build ID rule. A second build in
another directory differed only in those 20 bytes. The original two
link checks accidentally both used 5e3228a objects. We rebuilt from the
independently verified cc7a51d and 5e3228a source archives with the same
current compositor overlay and matching stock libraries. Relinking
ordinary and joined engines preserved all 1,453 and 1,472 defined
dynamic names and types respectively. All four passed the stock library
gate. See the [source and symbol check](../visible/turn/PLANNER.md). The offline provider test includes
Turnip, wrong version, model and missing functions, unsafe folders, mode
changes and restoration after driver switches.

### Thor fresh processes, 27 December 2026

All twenty Android processes completed. The initial ×2 and ×4 outputs
matched the earlier independent replay. All 464 paired pictures matched
byte for byte. None of the 192 steady-state pairs requested another
GPU pipeline or a cache. These observations use an offscreen Vulkan device
and a cache file saved by a previous process. They exclude app launch,
frame presentation and an intentional 250 ms wait after setup.

**System restores persisted.** On the system driver each bootstrap
file was 252,148 bytes and every subsequent process loaded it. The table
gives four paired process observations per resolution. Combined CPU
time covers creation, resize and the first ×2 and ×4 recordings. Delta
columns use medians of individual paired differences.

| Height | Off (ms) | Restored (ms) | Paired delta (ms) | Off ran first (ms) | Cache ran first (ms) |
| --- | ---: | ---: | ---: | ---: | ---: |
| 720 | 375.575 | 4.826 | −370.553 | −371.129 | −366.877 |
| 1080 | 370.500 | 5.462 | −364.969 | −366.320 | −363.719 |

**Turnip paid once per process.** The request for the system-only setting
correctly produced no file, no load, and no cached pipeline on Turnip.
Yet the first renderer in each new process spent a median 258.235 and
258.750 ms in setup at 720 and 1080. The second spent only 1.557 and
2.075 ms. Swapping the order reversed which arm looked faster. The prior
2 ms result applies to later renderers inside a process. The next
probe isolates that case for the original all-effects setting.

Steady GPU ms, paired medians of system-only policy minus off across
sixteen observations per cell and multiplier

| Driver | Height | ×2 | ×3 | ×4 |
| --- | ---: | ---: | ---: | ---: |
| System | 720 | −0.0001 | −0.0049 | +0.0069 |
| System | 1080 | +0.0098 | −0.0013 | −0.0053 |
| Turnip | 720 | −0.0003 | −0.0005 | +0.0051 |
| Turnip | 1080 | −0.0001 | +0.0039 | −0.0037 |

The private `reload-results.json` records each order and the CPU cost of
the hot calls separately. The timings show no consistent steady-state
gain or loss in these cases. The effect measured here is on first use.

### First renderer with the original cache policy

On 27 December 2026 a separate probe started **one** renderer in each
of 40 fresh Android processes. For each driver and height, one process
seeded the ordinary all-effects cache. Nine more starts rotated through
three conditions in the orders ABC, BCA and CAB.

* A used `pipeline_cache=0` with an existing file. The file stayed unused.
* B used `pipeline_cache=1` with a new directory for each run.
* C used `pipeline_cache=1` with the file from a previous process.

Only GPU ZeroFG requested pipelines. The test used neither an upscaler
nor an app window. It measured creation, resize and the first ×2 and ×4
recordings combined, with three CPU samples per condition. It excludes
upload, the deliberate 250 ms pause, queue processing, readback and
teardown. The last column gives median teardown cost separately.

| Driver | Height | Off (ms) | Empty (ms) | Restored (ms) | Restored close (ms) |
| --- | ---: | ---: | ---: | ---: | ---: |
| System | 720 | 374.413 | 354.487 | 5.299 | 0.327 |
| System | 1080 | 369.584 | 348.484 | 5.832 | 0.290 |
| Turnip | 720 | 311.840 | 311.027 | 2.438 | 0.241 |
| Turnip | 1080 | 316.090 | 315.945 | 2.974 | 0.243 |

Turnip benefits from a valid file when it opens the first renderer.
The much lower uncached time in the earlier study applies to another
renderer in the same process. Conversely, supplying an empty application
cache in an already warm process can still cost a full compile. The
legacy shared path has only one file, so changing drivers can evict it.

Each start produced eight groups totaling 16 generated frames. Every
group checksum matched across all ten processes per cell. The first
two groups also matched independent earlier captures. File sizes stayed
at 252,148 bytes on the system driver and 175,149 on Turnip. The private
`policy-results.json` keeps the checksums, input log hashes, individual
startup trials and two hot GPU times per multiplier summarized to a
median per process. The larger steady-state study above has more samples.

Use the same software Vulkan environment and joined inputs as above.
The host control checks one seed, one reload and one disabled start at
each resolution. It writes a 56-byte file and executes five groups per
process. For a measured Android archive, keep each A or C in the seed
directory and each B in a new directory.

```bash
python3 -B reload_probe.py "$AUTO" "$DD" "$WORK/legacy" --policy
for h in 720 1080; do
    mkdir -p "$WORK/legacy-processes/$h"
    for i in 1 2 0; do
        (cd "$WORK/legacy-processes/$h" && "$WORK/legacy/replay/fg-$h" "$i" > "$i.csv" 2> "$i.err") || exit 1
    done
done
python3 -B policy_report.py "$WORK/legacy-processes" --host
python3 -B reload_probe.py "$AUTO" "$DD" "$WORK/legacy-arm" --policy --ndk "$ANDROID_NDK_HOME" --check
python3 -B policy_report.py "$POLICY_CAPTURE"
```

### Driver switching with GPU ZeroFG only

The `fg_probe.py` check extracts the current private callback. It uses
the preceding first-renderer order with a single cache root per height.
At 720 it starts system then Turnip for every step, and reverses that
order at 1080. A fresh process must find the exact byte fingerprint of
each earlier save. The inactive driver's file must stay unchanged and
the shared SR cache must remain both unopened and absent. Even the
separate directories used for empty starts are shared by both drivers.
The checks run outside the timed parts of the probe.

The software route substitutes the measured models and driver IDs
only in the selection callback. Two distinct 56-byte files survived 12
processes at 720 and 1080, including disabled starts. This validates
the routing and file handling. Software Vulkan does not compile the
measured phone shaders in the same way.

```bash
python3 -B fg_probe.py "$AUTO" "$DD" "$WORK/fg"
answers="$WORK/fg-processes"
for h in 720 1080; do
    mkdir -p "$answers/run-$h"
    order="system turnip"
    if [ "$h" = 1080 ]; then order="turnip system"; fi
    for mode in 1 2 0; do
        for name in $order; do
            log="$answers/$name-$h-$mode"
            (cd "$answers/run-$h" && unset CACHE_TEST_TURNIP &&
                { [ "$name" = system ] || export CACHE_TEST_TURNIP=1; } &&
                "$WORK/fg/replay/fg-$h" "$mode" > "$log.csv" 2> "$log.err") || exit 1
        done
    done
done
python3 -B fg_report.py "$answers" --host
python3 -B fg_probe.py "$AUTO" "$DD" "$WORK/fg-arm" --ndk "$ANDROID_NDK_HOME" --check
python3 -B fg_report.py "$FG_CAPTURE"
```

### GPU-only file results on Thor, 28 December 2026 UTC

Both orders retained the other driver's exact file through all ten
starts per driver and height. All eight group checksums matched the
older shared-cache controls in all 40 fresh processes, totaling 640
generated frames. No SR pipeline was requested. Off leaves the prior
files alone. Empty starts seed a new private directory. Restored reads
the earlier file for that driver.

The values are median CPU milliseconds for create, resize and the
first ×2 and ×4 recordings added per process. Each median uses three
separate starts after seeding. The intervening 250 ms pause, upload,
submission, readback, teardown and app launch are excluded.

| Driver | Height | Off | Empty | Restored | File bytes |
|---|---:|---:|---:|---:|---:|
| system | 720 | 376.156 | 350.952 | 5.264 | 252148 |
| turnip | 720 | 317.564 | 318.698 | 2.345 | 175149 |
| turnip | 1080 | 316.658 | 317.398 | 2.944 | 175149 |
| system | 1080 | 370.298 | 348.743 | 5.782 | 252148 |

This tests the GPU-only policy on the same joined shader set as the
legacy comparison. The retained `fg-results.json` includes the separate
close cost, warm GPU samples, output checksums, peer file sizes and
SHA-256 of the stdout and diagnostics for each launch. A missing cache
still incurs the first compile. These CPU measurements cannot establish
gameplay throughput or latency.

### Integer-center startup control

The same 40-process test ran again with the final integer-center
shaders. Each recording still matched its legacy checksum. Both orders
preserved the other driver's file and left the SR cache unopened.
The first two comparison passes used the same old shader binary.
This pass rebuilt the full dual-path export, selected the qualified
Auto branch and used new isolated directories. It does not test a
migration of an older pipeline file to the new shader set.

| Driver | Height | Off | Empty | Restored | File bytes |
|---|---:|---:|---:|---:|---:|
| system | 720 | 369.872 | 352.151 | 5.169 | 252993 |
| turnip | 720 | 318.381 | 311.626 | 2.401 | 175533 |
| turnip | 1080 | 315.512 | 317.238 | 2.913 | 175533 |
| system | 1080 | 373.846 | 353.187 | 5.722 | 252993 |

The medians cover setup and the first ×2 and ×4 CPU recordings.
Use the preceding commands with a fresh destination and the new
export, adding `--whole` to `fg_probe.py` and `fg_report.py`.
The Android manifest is `center.sha256`, the receipt is
`center-results.json`. Rebuilding the original FG-only, legacy
all-effects and integer-center probes from this export reproduced
all six measured executables apart from the linker build IDs.

The earlier timing recipes always verify and reconstruct the original
joined export in scratch first. `--whole` retains that same benchmark
harness and links against the verified new library. This keeps the
original cache and recording comparisons reproducible after adoption.

The [combined camera and startup comparison](dormant/ECO.md) now uses
the current Auto export. For older commands that explicitly require
the integer-center tree, including `fg_probe.py --whole`, recover the
exact export in a new directory first.

```bash
python3 -B restore_whole.py "$CURRENT" "$WORK/whole"
```

## Fewer halo decisions

**Correction, 28 December 2026.** The joined export clears product
bit 512 by default. It created this pipeline and bound two image
descriptors each phase, then skipped the dispatch. The original
`stages=01` flag confirms the selected module was built. It gives
no evidence that the GPU ran it. The original phone timings below
measure ordinary variation with that filter inactive.

These controls run on the joined lab export only. They rely on the
specific cleanup threshold, 4×4 halo blocks and four packed quadrant
counts per 16×16 tile in that tree. Do not apply the patches to a
boolean tile mask or to a different cleanup filter.

When enabled, this filter samples an elected motion only when more than
30 percent of a 9×9 window is doubtful. That takes at least 25 reads.
For any of the 16 possible centers in a 4×4 block, the horizontal and
vertical windows lie inside a common 12×12 square. Its extent in one
axis is `4b−4` through `4b+7`, for block index `b`. Away from the edge
those 12 positions belong to just two 8-wide groups, starting at
`floor((b−1)/2)`. Thus four 8×8 counts bound the number of flagged
samples. When the bound is below 25, the cleanup cannot use the motion
of this block. There is no need to search 13 candidates for it.

At an image edge the filter repeats clamped pixels. One mark at the
corner can count 25 times. Every variant keeps the existing edge test.

* `joined` rebuilds and checks the measured halo shader.
* `quad` tests the four counts and still writes an inactive result.
* `skip` also omits the three scratch writes for discarded blocks. Only
  the cleanup reads these words, and only for a positive weight.
* `tight` caps each count at the area of the corresponding quadrant
  inside that 12×12 square. The two spans per axis are 4 and 8, or
  8 and 4. The four caps are therefore 16, 32, 32 and 64 in the
  corresponding order.

The initial software replay with the optional pass disabled matched
across 1,642 phases per variant. They include 280
phases in twenty retained recordings, 210 phases on the two matched
stencil suites, plus 1,152 phases on 66×80 and 97×67 edge charts.
The edge runs tested Auto, explicit Compat, packed output and forced
transfer with abandoned recordings in the last pass. Software Vulkan
ran with synchronization validation. The private `halo-software.json`
binds the input order, flags and outputs with timings removed.

To rebuild, first use the `joined.py option` recipe above. Use absolute
paths. The selected variant can be exported alone in a fresh folder
with `halo_probe.py option "$WORK/joined" "$WORK/trial" tight`. The
following checks do not contact a device.

```bash
python3 -B test_halo.py
for mode in synthetic real edge; do
    python3 -B halo_probe.py build "$WORK/joined" "$WORK/check-$mode" "$DD" --mode "$mode" || exit 1
done
log="$WORK/halo-replay"
mkdir "$log"
(cd "$WORK/clips" && "$WORK/check-real/replay/fg-720" > "$log/halo-real-720.csv" 2> "$log/halo-real-720.err")
for h in 720 1080; do
    (cd "$WORK/scenes" && "$WORK/check-synthetic/replay/fg-$h" > "$log/halo-host-$h.csv" 2> "$log/halo-host-$h.err")
    for route in GPU_DIRECT GPU_PACKED GPU_COMPAT GPU_TRANSFER; do
        name="$log/halo-edge-$h-$route"
        env "$route=1" GPU_STRESS=1 "$WORK/check-edge/replay/fg-$h" > "$name.csv" 2> "$name.err" || exit 1
    done
done
python3 -B halo_report.py "$log" --host
python3 -B halo_probe.py build "$WORK/joined" "$WORK/check-arm" "$DD" --ndk "$ANDROID_NDK_HOME"
python3 -B halo_report.py "$HALO_CAPTURE"
```

The two edge test executables keep the original build target names.
The checker requires their actual smaller dimensions. The Android
control keeps the normal 720 and 1080 suites, every ×2 through ×4
multiplier, four alternating passes and the exact joined readbacks
from the earlier independent recordings on each driver.

### Thor timing variation with halo off, 27 December 2026

All 1,680 phases per variant matched the joined output byte for byte,
including abandoned recordings on the fourth pass. For each driver and
height the two middle passes contribute 106 timed pairs, each counted
once regardless of multiplier. The table shows the median of trial
minus joined GPU time in microseconds. Negative values mean shorter runs.

| Driver | Height | quad (μs) | skip (μs) | tight (μs) |
| --- | ---: | ---: | ---: | ---: |
| System | 720 | +0.4 | −0.2 | −0.4 |
| System | 1080 | +1.2 | +1.5 | +2.7 |
| Turnip | 720 | +1.4 | +0.9 | −2.3 |
| Turnip | 1080 | −4.9 | −4.6 | −4.9 |

In 11 of the 12 comparisons the apparent winner depended on which
variant ran first. Every median difference stayed below 5 μs in
magnitude on a median workload of 5.28 ms.
The private `halo-results.json` records the per-multiplier timings,
separate orders and four-pass averages alongside the CSV checksums.

### Confirming active and inactive dispatches, 28 December 2026

The [paired replay](camera/halo-seen.json) inserted timestamps after
every dispatch in all four arms. It reproduced every earlier software
fingerprint and found zero halo dispatches across 6,568 recorded phase
executions. A second host build changed only the product switch to
allow bit 512. It dispatched halo exactly once per generated phase.
The remaining stage order and grids were identical.

All three alternatives matched the enabled reference pixel for pixel
in that second replay. Enabling the filter itself changed the control
output on 164 of 280 retained phases, 199 of 210 synthetic phases and
12 of 288 distinct edge cases. The edge chart repeats each case four
times. These counts establish activity. They establish neither quality
benefit nor a speedup. Keep the optional filter off.

To reproduce both sides use the same clip and scene folders as above.
Run under the host CPU slot wrapper with llvmpipe selected.

```bash
python3 -B camera/test_halo_dispatch.py
for gate in normal enabled; do
    flags=()
    if [[ $gate == enabled ]]; then flags=(--enable); fi
    for kind in edge synthetic real; do
        out="$WORK/seen-$gate-$kind"
        python3 -B camera/halo_dispatch.py "$WORK/joined" "$DD" "$out" --mode "$kind" "${flags[@]}" || exit 1
        for h in 720 1080; do
            prefix="$log/halo-$gate"
            if [[ $kind == edge ]]; then
                for route in GPU_DIRECT GPU_COMPAT GPU_PACKED GPU_TRANSFER; do
                    file="$prefix-$h-$route"
                    (cd "$WORK/scenes" && env GPU_STRESS=1 "$route=1" "$out/replay/fg-$h" > "$file.csv" 2> "$file.err") || exit 1
                done
            elif [[ $kind == synthetic ]]; then
                (cd "$WORK/scenes" && "$out/replay/fg-$h" > "$prefix-$h.csv" 2> "$prefix-$h.err") || exit 1
            elif [[ $h == 720 ]]; then
                (cd "$WORK/clips" && "$out/replay/fg-720" > "$prefix-real.csv" 2> "$prefix-real.err") || exit 1
            fi
        done
    done
done
python3 -B camera/halo_status.py "$log" | cmp - camera/halo-seen.json
```

## Reusing the center tap

These independent final-shader trials start at the exact joined export.
All three produced the same RGBA pixels on 490 software phases, then
on 1,680 Thor phases per variant. The Android replay covered both
drivers, both heights and ×2 through ×4 with the previous direct-output
checksums. The two middle passes give 106 warmed pairs per row. Negative
values favor the trial. These are GPU medians of within-pair differences
against joined, in milliseconds, on 27 December 2026.

| Driver | Height | ballot | motion | whole | whole faster | joined first | whole first |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| System | 720 | +0.1686 | +0.0574 | −0.2053 | 106 | −0.2011 | −0.2123 |
| System | 1080 | +0.3632 | +0.1285 | −0.3989 | 106 | −0.3803 | −0.4511 |
| Turnip | 720 | −0.0064 | +0.0762 | −0.0342 | 104 | −0.0342 | −0.0348 |
| Turnip | 1080 | −0.0314 | +0.1560 | −0.0632 | 105 | −0.0445 | −0.0771 |

* `ballot` adds a subgroup's votes in one atomic operation. The
  experiment requires subgroup ballot support and an 8×8 workgroup.
  The large cost on the system driver rules it out.
* `motion` reuses a motion sample if its lookup returns to the same
  pixel. The added branch cost more on both drivers.
* `whole` reuses the existing bilinear sample only when both axes land
  on integer centers. At zero fractional offset the Catmull–Rom weights
  per axis are 0, 1, 0 and 0. The middle lookup has the coordinates
  already used by the bilinear sample. The normal 2×2 gather and clamp
  still run. Every fractional sample keeps the full five-tap path.
  Conditions that hold a HUD sample in place already skip this filter.

### Paired holdout

For `whole`, the follow-up deliberately reverses the two-arm order
between the middle passes. The four-arm rotation would have put each
pair in the same order on both of these passes with two arms. Use the
twenty retained 720p recordings and the three 1080p RW1 scenes described
in [the foreground study](../ink/README.md), including unknown and
discontinuous sequence controls. Inputs remain private. The short
`whole-refs.json` lists the control checksums from the first pass of
`ink` on each driver and the corresponding raw CSV digest. The checker
compares every holdout frame with the joined result and the earlier
independent recording.

Software validation matched every output. There were 280 phases from
the recordings, 69 from RW1 and 1,152 on the small edge charts with all
four output routes and abandoned recordings. The replay checks the
entire image including alpha. Use the separate device timing to judge
whether the extra branch pays off on motion-heavy content.

Run these steps with the same joined tree, DD checkout and software
Vulkan settings as above. The log directory is new. Use hard links or
verified copies of `first-nine.gz` from the witness replay and
`clip-1080.gz` from the foreground replay under `$HOLDOUT`. The two
files are identified by `whole.sha256`. Keep `$WORK/scenes` separate.
The command below validates all 16 final modules and both saved NDK
programs for each device packet.

```bash
python3 -B test_vote.py
for mode in synthetic real edge holdout; do
    python3 -B vote_probe.py "$WORK/joined" "$WORK/vote-$mode" "$DD" --mode "$mode" || exit 1
done
log="$WORK/vote-replay"
mkdir "$log"
(cd "$HOLDOUT" && "$WORK/vote-real/replay/fg-720" > "$log/vote-real-720.csv" 2> "$log/vote-real-720.err")
for h in 720 1080; do
    (cd "$WORK/scenes" && "$WORK/vote-synthetic/replay/fg-$h" > "$log/vote-host-$h.csv" 2> "$log/vote-host-$h.err")
    (cd "$HOLDOUT" && "$WORK/vote-holdout/replay/fg-$h" > "$log/whole-host-$h.csv" 2> "$log/whole-host-$h.err")
    for route in GPU_DIRECT GPU_PACKED GPU_COMPAT GPU_TRANSFER; do
        name="$log/whole-edge-$h-$route"
        env "$route=1" GPU_STRESS=1 "$WORK/vote-edge/replay/fg-$h" > "$name.csv" 2> "$name.err" || exit 1
    done
done
python3 -B vote_report.py "$log" --host
python3 -B vote_report.py "$log" --host --holdout
for mode in synthetic holdout; do
    python3 -B vote_probe.py "$WORK/joined" "$WORK/vote-arm-$mode" "$DD" --mode "$mode" --ndk "$ANDROID_NDK_HOME" || exit 1
done
python3 -B vote_report.py "$VOTE_CAPTURE"
python3 -B vote_report.py "$WHOLE_CAPTURE" --holdout
```

### Paired holdout on Thor, 28 December 2026 UTC

All 2,792 generated pictures matched the joined control byte for
byte. Every control checksum matched the corresponding earlier
ordinary result. The middle two passes produced these median paired
GPU differences in milliseconds. Negative values favor integer-center
reuse. The last two columns separate the two recording orders.

| Driver | Height | Difference | Faster pairs | Joined first | Whole first |
|---|---:|---:|---:|---:|---:|
| System | 720 | −0.1610 | 320/320 | −0.1586 | −0.1610 |
| System | 1080 | −0.2495 | 90/90 | −0.2135 | −0.2582 |
| Turnip | 720 | −0.0226 | 303/320 | −0.0192 | −0.0257 |
| Turnip | 1080 | −0.0723 | 90/90 | −0.0509 | −0.0889 |

The 17 individual warm regressions were on Turnip at 720p. Even
there, median time fell in both orders for each of the 20 retained
recordings. The smallest clip median saving was 0.0097 ms. All
three 1080p RW1 groups and the unknown and discontinuous sequence
groups improved in both orders. Averaged across all four passes,
each of the 410 source comparisons got faster. This is incremental
to the joined shader and descriptor study on different inputs.
Do not add the medians. The private `whole-results.json` keeps
each group, raw log hashes and the timing-independent fingerprints.

## Reusing overlay weights in cleanup

The [HUD replay](hud/README.md) starts from the integer-center
holdout and checks three ways to save reads in the two passes that
blend an overlay. The paired controls preserve the same recordings,
motion scenes, broken sequence tests and cleanup edge cases.

## Avoiding dormant pipeline setup

The [startup comparison](dormant/README.md) reuses the integer-center
control. It checks whether unused crop and optional halo pipelines can
be omitted while preserving both features when requested. It also
checks both cache folders, restart behavior, and migration of the
earlier program's persistent cache.

## Camera and patch search

The [camera study](camera/README.md) skips motion candidates that
cannot meet the minimum visible area. The [timestamp holdout](camera/SCOPE.md)
compares each shader against an uninstrumented copy. The
[patch study](search/README.md) then checks center and residual reuse
on the eight-lane search, including intermediate vector equality on
every software pyramid level.

The [center gather study](gather/README.md) asks which of the
unwarped motion samples can be shared safely. It retains the failed
integer-address control alongside the normalized grouped addresses.

## Selection on the constructed scenes

A separate [selection](selection.json) covers the search and center
gather alternatives. The [scoring rule](select_synthetic.py) was
fixed before the two device runs. For each alternative compare the
same 53 pairs at both heights on both drivers. Each cell must show
improvements in two medians. The warm median uses the middle rounds.
The other averages all four differences per pair before taking the
median. For each multiplier, order, first round and retry, the mean of
the four cell medians must also improve. Rank passing alternatives
within each study by equally weighting the eight main medians.

Neither study produced a qualifying alternative. The two 720p and
1080p replay sets from the camera study do not participate in this
ranking. Retain their camera and the original patch and final shaders.

```bash
python3 -B select_synthetic.py search/strike-device.json gather/grouped-device.json | cmp - selection.json
python3 -B test_select_synthetic.py
```

## Cleanup and color filter checks

The [sampling controls](sampling/README.md) test exact reductions
in cleanup arithmetic and endpoint reads. The first device cell
rejected the specialized cleanup filter after a one-code mismatch
that was absent on software Vulkan. The color trials matched every
device output but were slower on both drivers. Neither comparison
qualified for a recorded device replay.
