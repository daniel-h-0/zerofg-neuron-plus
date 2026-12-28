# Correcting motion between the grid samples

The [phase predictor](README.md) changes the displayed brightness. The AB
research build also adjusts the vector that samples history. The adjustment
uses previous and current colour, a motion estimate from those images,
the projection offsets and the scale. It needs no engine signal or extra
texture. Its image result includes changes beyond the vector fit. Use an
ablation if attributing a gain to the vector alone.
The [AB replay and velocity readback](https://github.com/daniel-h-0/ZeroSR/blob/main/comparison/pc_match/VELOCITY_RESULTS.md)
measure the combined effect and check the packed adjustments on four cameras.

[Sampling](velocity_examples.py) pairs a visible surface with the nearest
projected site one frame earlier. A different object, failed projection,
covered pixel at either end, invalid phase or insufficient history disqualifies
a site. This tests identity at pixel centres. It does not establish subpixel
visibility. A high gradient increases the training weight. The target is
the residual **after** the previous four-frame estimate, in input pixels.

The [estimator](velocity_grid.py) uses a robust two-step fit to the same
projection four frames earlier and a short fit to the preceding frame at
its actual offset. At each grid point the [network](fit_velocity.py)
maps 16 scalar descriptors through 12 rectified units to four coefficients.
Those multiply the change in velocity, the four-frame and single-frame
updates, and the confidence-weighted long update. The estimator stores
eight extra scalar probes and a fifth vector for inspection. The fitter
drops those before inference. Four neighbouring estimates contribute with
their own interpolation weights. A rejected corner contributes zero.

A saturating gain bounds the full residual below two thirds of an input
pixel before rounding. The AB shader uses half strength. Each component
rounds to a signed five-bit quantity in steps of 1/22 input pixel. A
ten-bit integer fits exactly in a half float. The half pass gathers the
four packed values, unpacks the components **before** interpolating, and
converts back to output pixels. Hardware filtering of the packed field
would mix signs and axes. The original two components remain separate.

## What the fit measures

There are 104 training and 16 validation clips. Indices 16–23 and 72–79
supply validation. The scenes, camera types and sampling decisions come
from [the existing motion plan](motion_plan.py). These are development
data. The validation clips have distinct seeds and share scene families
with training. No vendor image or comparison capture enters the loss.

The [recorded CPU fit](velocity-fit.json) has 486,185 training sites and
74,920 validation sites. The table averages Euclidean residual length
after capping each example at one input pixel. It uses float predictions
before five-bit rounding. It does not measure image quality or prove the
full gain is preferable for a recursive history.

| Estimated update | Error in input pixels |
| --- | ---: |
| Existing four-frame fit | 0.53853 |
| Add half of the bounded prediction | 0.52023 |
| Add the full prediction | 0.51564 |

## Rebuild and verify

Use the patched DroidDeck `app/src/main/cpp` directory as `CPP`. These
commands start at the Thor workspace root. The baseline source predates the
residual, and must stay pinned for training. The reference build used
Python 3.12.16, OpenCV 5.1.0, NumPy 2.5.5, PyTorch 2.16.0+cpu, Mesa
llvmpipe and lavapipe on Linux. Adjust the Mesa driver paths for the host.
Run from the root of the Neuron+ checkout. Set `THOR_JOBS` to the CPU worker count.

```sh
z=integration/droiddeck-dev/zerosr
m="$z/temporal_bench/motion"
rev=6d4ac3bdf45484bc7fa271d1bbc63073cf6cd5d8
run=$(mktemp -d)
mkdir "$run/source"
git archive "$rev:$z" compositor layer/jitter_shm.h npu_sr/zsr_npu_proto.h \
    temporal_bench/{chain_replay.c,build_chain.sh,render.cpp} |
    tar -xf - -C "$run/source"
tb="$run/source/temporal_bench"
g++ -std=c++17 -O2 "$tb/render.cpp" -o "$run/render" -lEGL -lGL
ZERO_POST_MOTION=1 sh "$tb/build_chain.sh" "$CPP" "$run/zero"
export EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=true
export __EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/50_mesa.json
export GALLIUM_DRIVER=llvmpipe MESA_LOADER_DRIVER_OVERRIDE=swrast
export VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json
export LP_NUM_THREADS=1 OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1 OPENCV_FOR_THREADS_NUM=1
python3 -B "$m/test_velocity.py"
python3 -B "$m/velocity_examples.py" "$run/data" "$run/render" "$run/zero" --end 7
python3 -B "$m/velocity_examples.py" "$run/data" "$run/render" "$run/zero" --start 7
python3 -B "$m/fit_velocity.py" "$run/data" "$run/fit" --reference "$m/velocity-fit.json"
```

Each packet has a sample checksum, a capture inventory covering eight streams,
a configuration and program identities. The fit checks all 120 packets and
records separate hashes over the ordered sample and inventory checksums.
The exact reference check includes executable and source hashes. Another
toolchain can change them even if the fitted parameters agree. For a new
measurement omit `--reference`, keep its own receipt and compare the
sample and coefficient digests separately. To verify coefficient inclusion,
pass `--match` with the **patched** AB `jsr_decide.frag`. It requires exactly
one copy of the exported block. Verify feature ordering, gain, packing,
projection and enabled shader selection with the separate replay checks.
