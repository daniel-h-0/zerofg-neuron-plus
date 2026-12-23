# Measurements

Results from the AYN Thor (Snapdragon 8 Gen 2, Adreno 740, Hexagon v73), each with the build, driver and settings of its day. They are records:
they say what was found then and why something was decided, not how the current release behaves in general. The raw figures are in
[`evidence/`](evidence); the workspace's tests check several pages against them.

**All pages but [JITTER_REACH](JITTER_REACH.md) and [COST](COST.md) were measured from 16 to 20 December 2026, when the temporal stage was the older four-phase resolve.** Their figures about
history, lock or resolve time don't describe today's accumulator. Its own figures are in [How ZeroSR adds up frames](../TEMPORAL.md#how-good-it-is) and the
[temporal bench](../temporal_bench/README.md#timing-on-the-thor).

## The NPU

| Page | Question | Answer in short |
|---|---|---|
| [COST](COST.md) | What does each stage cost, on the NPU and on the GPU? | The network 0.96 ms on the NPU, 1.6 to 3.3 on the GPU; Neuron+ 7 ms a pair at 1080p, 12 in the fastest turn (was 24); ReallyZero 2.8 on the GPU |
| [HTP](HTP.md) | How long does the spatial network take? | 720p: 1.32 ms, down from 5.48, by compiling the borders differently |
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

## Only the older resolve

| Page | Question |
|---|---|
| [DETAIL](DETAIL.md) | The Temporal Detail filter of the four-phase resolve (`tsr=0`) |
