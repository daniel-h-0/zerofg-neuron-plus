# Cost bench

Measures what ZeroSR, Neuron+ and ReallyZero cost on the Thor, without a game. The results are in
[What each stage costs](../measurements/COST.md).

| File | What it does |
|---|---|
| [build.sh](build.sh) | Builds everything below for the Thor |
| [costs.sh](costs.sh) | Runs one part of the table at a time on the Thor and prints a line per case |
| [neuron_replay.cpp](neuron_replay.cpp) | Sends recorded frames through Neuron+'s worker, one call a pair, as the app does. Prints the time of every step |
| [reallyzero_replay.cc](reallyzero_replay.cc) | The same for ReallyZero, by GPU timestamps |
| [driver_shim.py](driver_shim.py) | Makes a `libvulkan.so` that sends the GPU programs to the Turnip driver DroidDeck uses, not to Android's own |

ZeroSR on the GPU is measured with [`chain_replay`](../temporal_bench/README.md#timing-on-the-thor), and its network on the NPU with
`zsr_npud --bench` from [`npu_sr`](../npu_sr).

- **Close DroidDeck first.** A full GPU has hung with it open. Each GPU line ends with the number of hangs during that case.
- **Compare GPU figures only at the same clock.** Each line shows it. The replays repeat their work to bring the clock up before they measure.
- **Use the ZeroFG commit that DroidDeck pins.** ReallyZero has to be asked for by name: ZeroFG 1.3.0 holds a second engine that costs over four times
  as much on a PC, and takes that one by default.
- Recordings are of games and stay out of the repository. `neuron_replay` and `reallyzero_replay` take 1280 × 720 RGBA frames, one after the other in one file.
