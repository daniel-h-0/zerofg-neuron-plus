# Measurements

Results from the AYN Thor (Snapdragon 8 Gen 2, Adreno 740, Hexagon v73), each with the build, driver and settings of its day. They are records:
they say what was found then and why something was decided, not how the current release behaves in general. The raw figures are in
[`evidence/`](evidence); the workspace's tests check several pages against them.

**[Cost on the Thor, 1 and 2 January 2027](HARDWARE_PARETO_20270101.md)** compares
eight Neuron+ workers, the ZeroSR variants and ZeroFG 1.3 with 1.4, alone, together and in
live games on two drivers. Start here for current figures.

**[Paired ZeroSR and Neuron+ in Skyrim](GAME_CHAIN.md)** follows corrections,
motion detail and generated phases through Android presentation feedback.
It includes a repeat of the four NPU schedules with the accumulator.


[Merlin](MERLIN.md) tests the display network and phase decisions
separately and together. Compare sharp detail at 1.5×, reverse 702p,
smooth areas and three lost exposures against matched acceleration.
Includes a first-arrival test and a second burst three frames later.

[Kestrel](KESTREL.md) tests a motion network and history filter against
Lark, Balanced and Lab 13 Full. Compare both 1.5× directions, the
702p reverse pan, averaged inputs, genuine triple skips, reply timing
and a second Vulkan driver. Includes training code and numerical replays.

[Lark](LARK.md) combines Wren’s learned detail and the Smooth trial
with a shorter phase search. Inspect both directions at 1.5×, a
3×3 grid check, Two 42 against Three 42, and new paired skip controls.
The native build remains opt-in.

[Wren](WREN.md) compares the direction check, a new detail fit and
a separate low-contrast correction. Inspect sharp 1.5× motion in both
directions and 2,676 disruptions, including paired two- and three-skip tests.

[Finch](FINCH.md) adds learned detail to Cove. Compare sharp and
averaged motion, inspect Held 30, Advance 59 and Channel 55, and
rebuild the training probe or replay all 2,548 disruptions.

[Cove](COVE.md) compares both directions at 1.5× with Reef.
Check the reverse controls and 2,420 disruptions, including 146
pairs of genuine triple skips and matched accelerations.

[Reef and Brake](REEF.md) compare both signs of sharp 1.5×
motion, two adjacent input sizes and 2,164 disruptions. Inspect
the paired skips and accelerations, including Cross 43 and Rotate 43.

[Wake](WAKE.md) improves the sharp 1.5× pan in both directions.
Compare two neighboring sizes and 2,056 disruptions. Wake corrects
the extra misses on Drift 74 and Cross 42. Check Cross 43 as well.

[Surf](SURF.md) recovers sharp detail in both directions at 1.5×.
Check the remaining contrast gap to Balanced, residual texture and
three new sets of rapid skips paired with camera accelerations.

[Swell](SWELL.md) reduces cycle error on the steep reverse pan and
restores more sharp detail at 1.5× in both directions. Inspect the
second reverse pan and the separate skip and acceleration results.
The measurements use software replay and an opt-in native build.

[Tide](TIDE.md) improves detail on the fast 1.5× diagonal in both
directions and cuts rapid misses from 35 to 24 on the paired release
set. One steeper reverse pan loses cycle stability. Two more rapid
sets match Coast Recovery.

[Coast recovery only](COAST.md) keeps Flint’s motion and stall results
while reducing misses on queued and mixed releases. The separate
diagonal correction loses more detail than it gains on reversed pans.

[Flint](FLINT.md) improves fast horizontal detail at 1.5×. Its phase
shader uses 24 registers in an offline compile. The release tests
compare queued pictures, catch-up and rapid skips on 16 new patch sets.
[Beam](BEAM.md) restores more sharp detail at 1.5× and halves
display register use in an offline compile. Recovery tests include
repeated skips and stalls on 24 new patch sets.
[Arc](ARC.md) recovers sharp detail on the original six pans and reduces
four-frame error on averaged input. Its skip tests separate acceleration
from missed projections on the same patches.
[Prism](PRISM.md) compares moving detail, small patches and isolated
skips against Lift, with separate controls for camera acceleration.
[Lift](LIFT.md) improves sharp detail across nine pans at 1.5×.
Its phase-only control improves recovery from split bursts and stalls.

[Focal on the host](FOCAL.md) tests fractional pans and missed game
pictures against [Crest](CREST.md), [Glide](GLIDE.md), [Balanced](RECURRENT.md)
and Lab 13 Full. The results are untimed and the variants are opt-in.

**[Choosing a ZeroSR route](CONTINUOUS.md)** compares the 26 December
profiles with Lab 13, with and without jitter. It separates the network
comparison from the effect of changing the reconstruction filter.
[Full’s original single-frame test](LUMA.md) reruns the same 1,728
validation patches on Full and both continuous networks.
[Grain and weak lines](LUMA.md#grain-and-weak-lines-on-the-same-picture)
measures how much input noise and fine texture each network passes.
[Matched 1080p tests](WORKERS.md) compare both profiles against their
respective release paths in 248 cases, including 44 with specialists.
[Input filtering](SOURCES.md) compares jitter on four sources rendered
from each of 24 more cameras.
[R8 on those inputs](SOURCES.md#where-the-change-enters) separates
sample placement, reconstruction and display sharpening.
[Reply coverage](COVERAGE.md) shows how
missing corrections and their spacing affect the same inputs.
The [game recording sweep](RECORDINGS.md) covers the corresponding
Lab 13 GPU and NPU paths, both specialist ratios, one-pixel neighbors
and a separate test with shifted inputs and no history.
[Lab 13 specialists on the same recordings](PANEL.md) runs both
1080p NPU models and compares all four networks with a common filter.
[Original camera samples](CAMERA.md) check the prediction of later game
samples and calibrate that test on frozen worlds with 1080p truth.
[Grid, grain and detail](SURFACES.md) traces two visible problems to
the filters, checks all 21 original bursts and measures what the
revised reconstruction gives up on weak lines and moving detail.
[R3 placement](PLACEMENT.md) rechecks the same controls with a learned
blend and compares phase bias with genuine changes in lighting.
[R4 lighting](PLACEMENT.md#keeping-real-light-changes) checks drifting
flashes, slow ramps and the pixels that changed on the two routes.
[Reflections and HUD strokes](HIGHLIGHTS.md) explains why R5 was
held back. [Disappearing lights](EXTINCTION.md) measures R6 against
the same strokes and checks how quickly bright and dark points fade.
[R7 tracking](TRACKING.md) separates wrong projection labels from
the choice of network, tests fresh renders and compares fine detail,
grain and motion in both specialist windows.
[R8 gradients](RAMPS.md) check repeating errors on smooth slopes,
separate a jittered scene from a fixed overlay and compare the
written history byte for byte.
[Render size comparisons](RATIOS.md) put both processors beside Lab 13
Full at ten sizes, with a separate test for lost detail, grain and grid.
[Known-motion pans](PAN.md) separate the first movement after a
stop from the next eight draws, including an independent Full repeat.
[Matched corrections](PAN.md#isolating-the-spatial-network) test both
sets of weights and a zero correction behind the same tracker.
[Video scores](PERCEPTION.md) compare both profiles with C9 and FSR 1 at
similar contrast. [Phase recovery](PHASE.md) covers repeated pictures,
dropped frames and partial-screen motion.

[ZeroSR across render sizes](SPATIAL.md) covers the 25 December
GPU and NPU profiles. It includes real HTP coverage, changing input
sizes and the comparison to FSR 1 at a fixed 1080p output.

[Changing the render size](RESIZING.md) separates one-pixel differences
from moving-scene quality and worker starts on the laptop.

[Zero Lab 13 vs continuous ZeroSR](ZERO13.md) fixes the release baseline.
[The learned history filter](LEARNED.md) repeats the comparison with the
new accumulator and tests how many NPU replies arrived in time to use.

The earlier pages, apart from [JITTER_REACH](JITTER_REACH.md) and [COST](COST.md),
were measured from 16 to 20 December 2026, when the temporal stage was the older four-phase resolve. Their figures about
history, lock or resolve time don't describe today's accumulator. Its own figures are in [How ZeroSR adds up frames](../TEMPORAL.md#how-good-it-is) and the
[temporal bench](../temporal_bench/README.md#timing-on-the-thor).

## The NPU

| Page | Question | Answer in short |
|---|---|---|
| [COST](COST.md) | What does each stage cost, on the NPU and on the GPU? | The network 0.96 ms on the NPU, 1.6 to 3.3 on the GPU; Neuron+ 7 ms a pair at 1080p, 12 in the fastest turn (was 24); ReallyZero 2.8 on the GPU |
| [HTP](HTP.md) | How long does the spatial network take? | 720p: 1.32 ms, down from 5.48, by compiling the borders differently |
| [NEURON_PLANES](NEURON_PLANES.md) | Does Neuron+ work on Qualcomm's own GPU driver? | Yes, through Android buffers: every pixel exact, and 30 → 120 in Skyrim |
| [HVX](HVX.md) | What do changes to Neuron+'s worker save? | 0.28 ms a call for two changes to the motion estimate |
| [PAIR](PAIR.md) | Can both NPU programs run side by side? | Yes, once Neuron+ holds the fast memory only while it works |
| [POLLING](POLLING.md) | Why was a CPU core busy during inference? | A polling request of our own, removed |
| [SCHEDULING](SCHEDULING.md) | When should the network start? | Normal, Early, Current and Parallel compared |

## Games and frame delivery

| Page | Question | Answer in short |
|---|---|---|
| [SKYRIM](SKYRIM.md) | Which settings hold 120 Hz in Skyrim? | 30 fps with Neuron+ ×4 |
| [PATHOGENIC](PATHOGENIC.md) | Does 60 → 120 hold in a light game? | 119.52 displayed pictures a second over a minute |
| [PACING](PACING.md) | How is a delayed frame matched to its label? | The layer tags the last eight frames |
| [QUEUE](QUEUE.md) | How even is the spacing with a full GPU? | Capping the game at 40 fps was the most reliable |
| [PRESENTATION](PRESENTATION.md) | The same, a first live comparison (17 December) | 40 fps ×2 for detail, 30 fps ×2 for evenness |
| [JITTER_REACH](JITTER_REACH.md) | Which games does the jitter reach? | Most of those tried, after five reasons that kept games out were removed |
| [TURNIP](TURNIP.md) | What does the driver version change? | Replay of the same frames on several Turnip versions |
| [POST_CACHE](POST_CACHE.md) | What does a first switch to motion cost? | 696 ms with shared bindings and under 4 ms after both programs are cached |

## Only the older resolve

| Page | Question |
|---|---|
| [DETAIL](DETAIL.md) | The Temporal Detail filter of the four-phase resolve (`tsr=0`) |
