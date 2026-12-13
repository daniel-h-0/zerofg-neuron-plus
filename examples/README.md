# Frame pair example

This runs the scalar C++ reference on a desktop. The built-in scene makes it easy to reproduce a visual problem without exchanging a recording. A high-contrast skyline scrolls 48 pixels behind a thin stationary overlay. Only the two endpoints go to the estimator.

From the repository root, run the following on Linux or WSL.

```sh
mkdir -p build
g++ -std=c++17 -O2 examples/pair.cpp -o build/pair
build/pair 38 4 build/filtered
build/pair 43 4 build/surfaces
```

Open each output directory’s `index.html` locally. Each row shows the generated frame, the true intermediate view and absolute per-channel error amplified four times. Click any picture for the native size. Inspect the top of the ring, the building edges crossing it and the short ticks below. A low full-frame error can hide a very visible local mistake.

The console reports whether the scene-cut detector fired and whether the specialized two-surface fit was accepted. Selecting mode 43 enables the test. A result of `separated=0` means the ordinary path handled this pair.

## Try a real pair

```sh
build/pair 38 3 build/my-pair earlier.rgba later.rgba
```

* Supply a mode from 24 through the [current maximum](../bench/resident/adaptive/modes.h), a factor from 2 through 4 and a **new** output directory. The parent directory must already exist.
* Each input is exactly one opaque, tightly packed, top-down RGBA8 frame without headers or row padding. The default size is 1280×720 (3,686,400 bytes per input). For 1920×1080 (8,294,400 bytes), compile with `-DRESIDENT_HEIGHT=1080`.
* The output contains `a.bmp`, `b.bmp` and `frame-1.bmp` through `frame-(factor-1).bmp` in time order. RGB previews omit alpha. For a real pair there is no known intermediate image, so no score or heatmap is shown.

Run `bash examples/check.sh` to check the demo and raw-input handling. The example initializes a new pair each time. It does not test streaming history, Hexagon speed or Vulkan synchronization.
