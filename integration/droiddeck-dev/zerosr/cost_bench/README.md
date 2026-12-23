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
- **Compare GPU figures only at the same clock.** `costs.sh` raises the clock's floor to 692 MHz before each case, watches the clock while the case runs and
  repeats the case if it dropped, because AYN's system lowers the floor again after some 8 s. Each line shows the lowest clock seen. The old floor is put back
  at the end.
- **Look at the pictures before you trust a low figure.** In the fastest pan ReallyZero repeats the newer frame for most pairs, which is cheap but no frame
  generation. Both replays write their pictures to a file when you name one.
- **Changing Neuron+ by hand in a running game can start an old worker.** The app unpacks the worker when Neuron+ is chosen in the panel or at the start of a game that has it on. A
  test that only edits `compositor.conf` skips that, and the game then runs the file of the build before.
- **Use the ZeroFG commit that DroidDeck pins.** ReallyZero has to be asked for by name: ZeroFG 1.3.0 holds a second engine that costs over four times
  as much on a PC, and takes that one by default.
- Recordings are of games and stay out of the repository. `neuron_replay` and `reallyzero_replay` take 1280 × 720 RGBA frames, one after the other in one file.
