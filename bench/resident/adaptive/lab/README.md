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

## Generate clips for ×2, ×3 and ×4

The optional Linux [sequence exporter](clip.cpp) turns a lab scene into a file of consecutive frames. Build the target once for either resolution. It uses the lab renderer independently of the estimator and its input size.

```sh
cmake --build "$out" --target neuron_clip
bash "$src/check_clip.sh" "$out/neuron_clip" --validate
"$out/neuron_clip" 1080 repeat "$out/stripes.rgba" --validate seed=1
"$out/neuron_clip" 720 repeat "$out/reversal.rgba" --validate seed=1 warp=2 warp_at=4
```

With the default 16 pairs the output is 33 tightly packed opaque RGBA8 frames, no header. Use `--pairs=N` for a different length. Frame zero is the first source time. Each subsequent frame advances half a source interval. Each pair contributes the true middle followed by B. The exporter checks that the next A equals that B in packed 10-bit color before dropping the duplicate. Use a new destination for each run. With no validation layer, leave out `--validate`.

For a multiplier F, feed frames 0 and F to the estimator and score the generated outputs against frames 1 through F−1. Then use F and 2F, and so on. Discard a trailing incomplete interval. The default sequence supplies 16, 10 or 8 complete intervals respectively. **The withheld frames belong only in scoring.** The separate native testbed runner still evaluates midpoints with a higher precision reference. An ×4 test here spans twice as much motion as an ×2 test.

The renderer must have unit `span`. Use `cut_at` for a transition at a specific source time. A forced cut in every pair is incompatible with a shared endpoint. The exporter writes colors only, with the [same rounding](rgba.h) as the runner. It does not include labels, depth, alternative surfaces or motion. An export is suitable for an accuracy replay and carries no presentation timestamps.

### Varying the field of view

Pass `--hfov=120` to change the rectilinear horizontal field of view in degrees. The accepted range is 1 to 179. With this option the tool changes the focal length **after** the lab has built the scene. This preserves the camera's trajectory, including the angular speed derived from `pan_px` at the original focal length. The same turn covers fewer pixels at the center of a wider view. For a pure turn, set `strafe_px=0` and `dolly=0` on a scene that supports those controls.

```sh
"$out/neuron_clip" 720 ground "$out/narrow.rgba" --hfov=35 pan_px=12 strafe_px=0
"$out/neuron_clip" 720 ground "$out/wide.rgba" --hfov=135 pan_px=12 strafe_px=0
```

Each export contains only pixels. Keep focal lengths and poses outside the estimator when evaluating inference from color alone. This option models a perspective camera. It does not add barrel distortion or simulate orthographic scrolling. The lab's independent noise samples can change between adjacent triplets. For a continuous noisy sequence, export without noise and perturb each shared frame once after conversion.

## Where the boundary is

[The runner](endpoint.cpp) copies only A and B color words from slots 0 and 2, rounds 10-bit channels to opaque RGBA8 and runs a fresh scalar pair. It converts the output to the testbed format. All 256 input levels round-trip exactly. The lab keeps the true middle, visibility classes, alternative colors, depth and motion. None are inputs to generation. A timing rerun reuses the copied endpoints. `separated` and `cuts` count pairs once regardless of repeats.

Only CPU wall time around the scalar call is recorded. A zero device time means unavailable. Exclude these profiles from speed rankings. Keep a native comparator for latency.

[The contract test](contract.cpp) checks the factory, invalid profiles, dimensions, stale inputs, repeat accounting, channel conversion and prediction independence from the hidden reference. [CMake](CMakeLists.txt) gives the original factory a private name only in its defining translation unit. All non-Neuron+ profiles go to that factory. If the external lab changes this interface, recheck its native self-test, stock-profile equality and matching output images before interpreting comparisons.
