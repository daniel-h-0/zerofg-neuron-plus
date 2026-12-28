# Temporary spatial pipeline on a cold start

**Keep this path experimental.** In the staggered runs the first
picture reached the fence 122–125 ms sooner, but the first motion
correction arrived 79–160 ms later. Switching back to the original
shader removed the sustained penalty. An interrupted session could
still leave a 156 ms compile on the next launch.

On 28 December 2026 the Thor ran 26 offscreen processes at 615 MHz
with Turnip 27.0.0-devel on the Adreno 740. These were private
experiments. The program used the same source, driver, 24-picture
clip, labelled jitter phases, shared layout, one-row coarse search
and 1920×1080 target as [the startup study](POST_BUDGET.md).
The measurement ends at a GPU fence. Game rendering, contention and
display scanout still need separate testing.

## Scope of the switch

The [loop experiment](POST_BUDGET.md#spatial-shader-compilation)
found a faster build with a small ongoing GPU cost. This trial keeps
the 39 original shader modules and adds only that version of
`zsr_cells.frag`. The alternative differs by the SPIR-V loop hint
at byte 7,624. Both versions read the same model, image and weights.
A cold process can draw with the short build while a worker prepares
the original shader in its own Vulkan pipeline cache.

The worker starts after a matching queue submission. The render
thread checks the device, render pass, layouts, format and cache owner
before accepting the result. It gives up after 1.5 seconds or more
than 90 submitted positions. A failed compile leaves the startup
binding usable. A cache merge failure still permits a completed live
pipeline. A switch is counted only after submission. The renderer
retains both pipelines until the normal GPU idle boundary. It joins
the worker before closing caches or destroying referenced objects.

These traces never needed more than four concurrent workers. **100** starts one worker after
the first successful spatial submission, keeping ordinary foreground
temporal startup. **106** uses staggered motion preparation and takes
the first available worker slot, counting launched and staged jobs.
**206** waits for motion preparation to retire. Controls **0** and **6**
use the original filter throughout with foreground and staggered
preparation, respectively. The request numbers belong only to this
test harness.

A late first label can postpone staging the motion jobs. A later
software test found that the temporary shader worker could then
start before the planner had reserved all four slots. This case
needs an explicit reservation even while waiting for a fresh label.
The hardware runs here all started with a timely label.

## Cold process pairs

Times in ms give the control then the temporary pipeline. **First**
is the first spatial picture at the fence. **Motion** is the first correction
that ran registration. Launch and switch give zero-based submission
indices. **Switch busy** covers input to fence at the first new binding.
**Over** counts busy intervals longer than 1/60 s after input zero.
Indices identify the process order. Each 206 run reuses the nearest
staggered control. Comparisons are paired observations on one clip.

| Height | Indices | Request | First ms | Motion ms | Launch / switch | Switch busy ms | Over | Matched | Δ GPU µs | Δ Busy µs |
|---:|---|---:|---:|---:|---|---:|---|---:|---:|---:|
| 540 | 0,1 | 100 | 231.815 / 117.330 | 1498.073 / 1404.381 | 0 / 7 | 1124.068 | 1 / 1 | 120 | -1.0 | -5.5 |
| 540 | 2,3 | 106 | 183.184 / 58.898 | 680.470 / 773.964 | 21 / 37 | 5.607 | 0 / 0 | 120 | 1.0 | -23.0 |
| 540 | 17,16 | 106 | 182.378 / 58.823 | 680.950 / 840.953 | 18 / 30 | 2.929 | 0 / 0 | 120 | 2.5 | 57.0 |
| 540 | 2,4 | 206 | 183.184 / 59.143 | 680.470 / 824.800 | 43 / 59 | 12.105 | 0 / 0 | 120 | 0.0 | 23.5 |
| 720 | 9,10 | 100 | 232.981 / 117.527 | 1503.915 / 1428.326 | 0 / 7 | 1146.946 | 1 / 1 | 120 | 0.0 | 30.5 |
| 720 | 13,12 | 106 | 186.229 / 61.632 | 684.381 / 807.252 | 22 / 38 | 3.793 | 0 / 0 | 120 | 3.0 | 25.0 |
| 720 | 14,15 | 106 | 182.755 / 60.652 | 764.911 / 845.970 | 21 / 37 | 3.868 | 0 / 0 | 120 | 0.0 | 35.0 |
| 720 | 13,11 | 206 | 186.229 / 61.320 | 684.381 / 763.189 | 39 / 55 | 12.603 | 0 / 1 | 120 | -4.0 | 35.5 |

Deltas are the median of per-input differences for matched registration
draws in positions 72 through 191, after the original binding returned.
Positive numbers cost time. The [evidence](evidence/turnip/post-cell.json)
includes each difference and exclusions by source index.

Each comparison has 120 matched motion draws. Across the eight
pairs the GPU medians ranged from −4 to +3 µs. Across 40 separate
loops the medians ranged from −7.5 to +10 µs. The temporary pipeline
cost 66.5–72 µs per matched startup draw at 540p and 116.5–122 µs
at 720p, close to the earlier full-run estimates.

The foreground cases first used the original shader at the same
input as the synchronous temporal build. The two switch intervals
over one second include that foreground work. With staggered
preparation the switch intervals ranged from 2.929 to 12.603 ms.
The deferred 720p run took 17.343 ms at the launch on input 39. These figures
do not establish a 60 Hz game rate.

## While the worker is running

The first two data columns give a count followed by the paired GPU
delta in µs for the same source positions. Match temporal and registration
use, exclude the first picture, both temporal transitions and the
switch itself. Compare before the switch and from the following draw
through position 71. A dash means no positions matched. The final
column gives the five separate 24-position loop medians from 72 onward.

| Indices | Startup n / Δ GPU | After switch n / Δ GPU | Steady loops Δ GPU µs |
|---|---|---|---|
| 0,1 | 6 / 67.0 | 64 / 3.0 | 3.5/-3.5/1.0/-4.0/-1.5 |
| 2,3 | 26 / 69.0 | 29 / -1.0 | -0.5/6.5/-4.0/-1.5/-1.0 |
| 17,16 | 26 / 66.5 | 25 / 2.0 | 3.5/10.0/2.0/3.5/2.0 |
| 2,4 | 39 / 72.0 | 12 / -1.5 | -2.5/4.5/1.0/-6.0/0.5 |
| 9,10 | 6 / 120.0 | 64 / -2.0 | 0.0/-1.5/-5.0/0.0/2.5 |
| 13,12 | 26 / 116.5 | 28 / 11.0 | 7.5/4.0/-5.0/6.0/3.0 |
| 14,15 | 31 / 122.0 | 25 / 11.0 | 2.5/-2.5/1.0/0.0/4.0 |
| 13,11 | 39 / 117.0 | 16 / -1.5 | 7.0/1.5/-4.0/-7.5/-7.0 |

## Early exit and cache coverage

Two processes received six inputs. Each started with an empty cache.
**Skip** suppressed the final cache save and retained any ordinary
checkpoint. **Save** used the normal close including the worker join.
A dash in **Switch** means the process ended before any hot submission.
Each following process used the previous file. A nonempty accepted
file requests the original filter immediately. Each launch had its
own Mesa directory and disabled the driver disk cache.

| Index | Close | Switch | Join ms | File bytes | Next build ms | Next first ms | Warm build ms | Warm first ms |
|---|---|---|---:|---:|---:|---:|---:|---:|
| 18 | Skip | — | 156.401 | 50853 | 156.171 | 160.854 | 0.008 | 6.521 |
| 21 | Save | — | 158.372 | 134157 | 0.008 | 5.196 | 0.009 | 6.663 |

The early exit models a missing final write by preserving the
earlier snapshot. Both processes still joined their workers. A
clean close covered the original shader. The shorter checkpoint
covered only the temporary one. Distinguishing these cases requires
tracking snapshot contents. File presence and byte count alone
cannot tell which program will compile on the next launch.

## Image identity and recovery

The six unpaced 24-input readbacks produced the same complete output
and first frame as their previous controls. They cover ordinary and
motion at 540p and motion at 720p. These use foreground temporal
startup so the correction begins on the same input in each pair.
The paced runs used no pixel transfer.

In software Vulkan, four additional 24-input runs each discarded
recordings at eight positions including the first draw of the hot
program. All 96 resulting pictures matched the uninterrupted runs.
The discarded hot draw left a usable pipeline with no published
switch. History, identity, motion counters and actual submission
counts were restored. The fault injection exists only in the CPU
replay. The isolated dispatch fixture passed 73 lifetime cases both
optimized and under address and undefined behavior sanitizers.

Two slow software traces exercised cancellation. The deferred worker
expired before input 26 after a long first correction and never took
over. In a separate warm run, issue to decision took 1.288 seconds at
input 33. The stale label interrupted preparation and input 41
reacquired after eight fresh labels. These are failure-path checks.
Only hardware timings contribute to the tables.

## Returning after an incomplete checkpoint

A second private test saved a marker when a checkpoint covered
only the temporary shader. Recognizing that marker brought the
first picture after an interrupted close from **161.022 to 5.010 ms**.
The original shader took over at input 34. A second interrupted
close still gave a 4.979 ms return and a switch at input 33.

This test used 17 fresh 540p processes and 1,626 inputs on the
same Turnip build. The marker changes a private header version and
is covered by the file checksum. The writer copies the marker with
the snapshot, including when a queued write is replaced. Building
or merging the original shader clears the marker. A normal save
still uses the original file format. The renderer reserves motion
worker slots before accepting even the first label.

**Control** ignores the marker and builds the original on return.
**Resume** uses the marker to start with the cached temporary
shader while preparing the original. **Repeat** does this after
two interrupted closes. **Saved** joins and saves normally before
the first return. Interruptions suppress the final save after six
inputs. The checkpoints still finish. Even this short simulation
waited 150–171 ms to join the compiler at shutdown. An actual
process kill can stop a write before it starts.

Times in ms end at the fence except **Build**, which covers creation
of the spatial cell pipeline. **Motion** gives the first registered
correction. **Posts** counts registration uses in the 192 inputs.
Each warm restart follows the preceding return.

| Return | Build | First | Motion | Posts | Switch busy | Warm first | Warm motion |
|---|---:|---:|---:|---:|---:|---:|---:|
| Control | 156.404 | 161.022 | 965.314 | 144 | — | 6.153 | 178.601 |
| Resume | 0.012 | 5.010 | 831.930 | 143 | 3.134 | 6.608 | 178.146 |
| Repeat | 0.010 | 4.979 | 702.605 | 151 | 3.219 | 6.201 | 178.338 |
| Saved | 0.013 | 4.802 | 849.631 | 142 | — | 6.652 | 178.248 |

Resume reached motion earlier by wall time and one input later
by position. No paced process exceeded 1/60 s of busy time after
input zero. Each comparison matched 120 late motion draws. The
median GPU cost changes for Resume and Repeat were +1 and +3.5 µs.
All four full warm returns reused the original from the first input.
Two additional 24-input foreground readbacks matched the previous
motion clip, including the first picture. These results establish
recovery on this clip. They leave the initial cold-start tradeoff
above and the short-session shutdown cost unresolved.

The [restart records](evidence/turnip/post-resume.json) include
the successful captures and separate software checks. An expired
first label in a preliminary software run exposed the reservation
gap described above. The revised fixture passed 157 scheduler cases
and eight blocked writer transitions, optimized and under sanitizers.
A software input delayed by 589 ms lost lock at 93, then reacquired
at 101 without undoing the completed shader switch. The entire
affected group was replayed with the original admission checks.
A CPU-only release barrier kept the compiler pending through the
six-input software controls. The handset binary has no such barrier.

## Activation and input layout

Two Turnip variants improved GPU time on the labelled replay. **Both
changed the first picture on the Android system driver**, and a third
layout changed it on Turnip as well. Leave the shipped renderer,
weights and defaults unchanged. The 28 December 2026 experiments below
use the [driver study](POST_CACHE.md#returning-after-a-different-driver)
control with an empty cache, post motion and the original coarse search.
They run on the Adreno 740 at 615 MHz with 1920×1080 output.

The fixed model has 76 activation slopes, 48 negative. None depend on
scale or the sharpness slider. They lie between −0.771 and 0.682.
For finite inputs the real-valued expression
`max(v, 0) + min(v, 0) * slope` simplifies to `max(v, v * slope)`
in this range. Testing all finite binary16 inputs against each rounded
slope gave the same numerical values in 4,825,088 comparisons.
The sign of a zero differed in 228 comparisons. Subsequent operations
and driver code generation can still affect rounding.

* **Activation** (`fctl`) only substitutes the shorter expression.
* **Packed** (`fafp2`) makes the same substitution and groups the
  485 folded weight vectors by use. Each of eleven groups has 19 input
  vectors, one slope and 16 projection vectors. The scale goes first
  and the remaining 88 vectors go last. The shader evaluates one group,
  then five pairs in the original order. The three-group alternative
  (`fafp3`) starts with two groups and evaluates three triples.
  The separate `afp2` control retains the original activation.

All five binaries matched a 24-frame 160×96 to 320×192 software
replay. On Turnip 27.0.0-devel, Activation and Packed each matched
the unchanged renderer's full 24-picture RGBA stream and first picture
at 540p and 720p. The triple failed both checks at 540p. The system
driver rejected Activation and Packed at 540p in separate runs.
No timing claims come from the rejected attempts.

Each completed size and variant then ran in both orders with a
60 Hz input target, 192 inputs per process and no pixel readback.
The first motion build took longer than the 500 ms history window
on input 7. Registration resumed on input 11 and covered 181 inputs
per process. Each pair matched input, phase, lock, correction count,
registration and clock for the final 120 draws. The two values in each
column follow trial order. A negative difference favours the candidate.

| Shader | Input | GPU difference µs | Busy difference µs | Faster GPU draws |
|---|---:|---:|---:|---:|
| Activation | 540p | −21.5 / −20.5 | −61 / −50 | 224/240 |
| Activation | 720p | −40 / −32 | −20 / −14 | 231/240 |
| Packed | 540p | −12.5 / −10 | +11.5 / +38.5 | 199/240 |
| Packed | 720p | −20.5 / −19 | +10.5 / −29.5 | 214/240 |

The paired medians improved in all 40 GPU windows of 24 inputs.
Packed cut cold Cell creation from 153.6–155.0 ms to 54.5–55.3 ms.
The first offscreen fence arrived 97.6–100.0 ms earlier and the first
registered one 96.5–107.7 ms earlier. Busy time includes the copy and
CPU wait. The measurements exclude the game and display scanout.

[The records](evidence/post-activation.json) retain all late samples,
startup times in microseconds, pixel hashes, counter summaries, source
and binary identities, and the first failure in each rejected attempt.
[The reproduction script](evidence/cell_variants.py) checks the pinned
model and creates a new scratch directory containing a shader and the
matching CPU layout. Start in the measurements directory of the
workspace or the extracted Zero-review archive. The runtime archive
omits the compositor sources. With the Android NDK shader tools on
the path, the following recreates the Packed SPIR-V.

```sh
work=$(mktemp -d)
python3 evidence/cell_variants.py fafp2 "$work/packed"
glslc -O "$work/packed/zsr_cells.frag" -o "$work/cell.spv"
spirv-val --target-env vulkan1.0 "$work/cell.spv"
sha256sum "$work/cell.spv"
```

Check the digest against `variants.fafp2.cell` in the records.

Run the evidence checks from the Neuron+ repository root.

```sh
python3 -B -m unittest discover -s integration/droiddeck-dev/zerosr/tests/quality -p test_zerosr_post_cell_evidence.py
python3 -B -m unittest discover -s integration/droiddeck-dev/zerosr/tests/quality -p test_zerosr_post_resume_evidence.py
python3 -B -m unittest discover -s integration/droiddeck-dev/zerosr/tests/quality -p test_zerosr_post_activation_evidence.py
```
