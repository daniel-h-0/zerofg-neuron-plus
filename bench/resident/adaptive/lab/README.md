# Compare Neuron+ with a stock testbed profile

This optional desktop adapter adds `neuron24` through the [latest mode](../modes.h) to a separate checkout of the ZeroFG testbed. It builds a new `ztb` executable without editing the testbed. Use a different build directory for a stock binary. The rest of Neuron+ builds independently of this adapter.

The example below compares two scalar Neuron+ modes with the testbed's `rc3`. It measures picture errors at the **midpoint**. The testbed profile and a shipping game presenter can use different shaders. For Hexagon timing, streaming behavior, other generation times and GPU contention, use the device harness.

## Build

Use a Linux desktop or WSL with the dependencies for the external lab. Tested against the testbed interface at `42fc91b` with Clang 18, Ninja and a Vulkan software device. The lab, SDKs, drivers, scenes' rendered images and recordings are external. Only the adapter and case definitions are included here.

From this checkout, set `LAB_DIR` to the absolute path of the external `testbed` **source** directory. Use a fresh build directory for each height.

```sh
src=bench/resident/adaptive/lab
out=build/lab720
cmake -G Ninja -S "$src" -B "$out" -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18 \
  -DNEURON_HEIGHT=720 -DLAB_DIR="$LAB_DIR"
cmake --build "$out" --target ztb neuron_contract
ctest --test-dir "$out" --output-on-failure
tool=$out/lab/ztb
"$tool" selftest
"$tool" run hud --res 1280x720 --set pairs=1 --set pan_px=20 \
  --sweep hud_dx=0,16 --profiles rc3,neuron45,neuron46 \
  --images --no-baselines --validate --out "$out/hud"
```

If Vulkan validation layers are unavailable, omit `--validate` and record that limitation. The contract check itself needs no Vulkan instance. For 1080p change the build directory, choose `-DNEURON_HEIGHT=1080` and pass `--res 1920x1080`. The adapter rejects mismatched dimensions.

## Controlled comparisons

```sh
for suite in controls variations; do
  "$tool" run "$src/$suite.json" --res 1280x720 \
    --profiles rc3,neuron45,neuron46 --no-baselines --validate --out "$out/$suite"
done
```

* [Controls](controls.json) covers 50 cases and 84 pairs. These include cuts at ¼ and ¾ of the interval, wires, moving objects and periodic motion. The early and late cuts can be indistinguishable from the two inputs. Keep them separate when interpreting the scores. An exact period of motion can also give identical endpoints with a different true midpoint.
* [Variations](variations.json) covers 100 more cases and 121 pairs. It changes grille width, camera pan and source spacing. Read the overlay and whole-image rows together. A change can help static lettering while freezing moving lines elsewhere.
* Compare matching rows of `metrics.csv` by case, mask and profile. For RGB error in 8-bit levels, multiply the normalized MAE by 255. To weight cases equally, average one row per case per mask. An absent mask has no score. The testbed retains a higher precision reference, so rounding can cause small differences from a comparison of exported PNGs.

## Where the boundary is

[The runner](endpoint.cpp) copies only A and B color words from slots 0 and 2, rounds 10-bit channels to opaque RGBA8 and runs a fresh scalar pair. It converts the output to the testbed format. All 256 input levels round-trip exactly. The lab keeps the true middle, visibility classes, alternative colors, depth and motion. None are inputs to generation. A timing rerun reuses the copied endpoints. `separated` and `cuts` count pairs once regardless of repeats.

Only CPU wall time around the scalar call is recorded. A zero device time means unavailable. Exclude these profiles from speed rankings. Keep a native comparator for latency.

[The contract test](contract.cpp) checks the factory, invalid profiles, dimensions, stale inputs, repeat accounting, channel conversion and prediction independence from the hidden reference. [CMake](CMakeLists.txt) gives the original factory a private name only in its defining translation unit. All non-Neuron+ profiles go to that factory. If the external lab changes this interface, recheck its native self-test, stock-profile equality and matching output images before interpreting comparisons.
