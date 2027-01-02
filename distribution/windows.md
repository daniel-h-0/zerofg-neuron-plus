# Neuron+ RC1 · Windows x64

Extract the entire archive to a writable folder. Double-click **Demo.cmd** for a 720p crossing example. It writes a new local folder and opens its report. The source frames, generated midpoint, held-out frame and magnified errors are rendered on this PC. No additional software is needed for the example.

## Process a clip

The scalar reference runs on the CPU. Throughput here does not predict handheld performance. Use **Command Prompt** for the binary pipes below. The first command takes tightly packed 1280×720 opaque RGBA8 pictures and outputs the same dimensions at twice the frame rate.

```bat
footage720.exe --stream 2 70 < input.rgba > result.rgba
pair720.exe 70 2 example --crossing
pair1080.exe 70 4 example1080 a.rgba b.rgba
```

For a constant 30 fps, 1280×720 source and a new 60 fps video, with your own FFmpeg on PATH, run

```bat
ffmpeg -v error -i clip.mp4 -an -pix_fmt rgba -f rawvideo - | footage720.exe --stream 2 69 | ffmpeg -v error -n -f rawvideo -pixel_format rgba -video_size 1280x720 -framerate 60 -i - -c:v libx264 -pix_fmt yuv420p output.mp4
```

Use a fresh output path. The example omits audio. Replace 720 with 1080 in the program name and adjust the size for a 1920×1080 input. Keep the dimensions fixed. Set the output rate to the real source rate times the factor (2, 3 or 4). Use a single constant-rate segment per run. Check the frame count after encoding because a shell pipeline can hide an earlier process failure.

## Mode and timing

- **70** is the unified Mode 70 engine (Trim + Sill + Rows + Hoist + Anchored Cove foreground protection, ZeroFG 1.4 persistent HUD/thin-letter/periodic-minimap memory, black-bar scene-cut exclusion, and ×2 subpixel correction). Use it with real source intervals when available.
- **69** omits the Mode 70 foreground, Anchored Cove, and HUD-memory stages for baseline comparisons. The optional last argument to `--stream` is a text file with one positive interval in nanoseconds per adjacent pair, at most 4294967295. Use real source intervals only. Without intervals, camera acceleration is off. The byte stream carries no timestamps.
- `--stream` keeps each real frame, inserts the requested intermediate pictures and holds the last real frame for one input period. N real frames produce N times the factor. `generate` writes only the intermediate pictures. Discard output on a nonzero exit.
- `pair720.exe` and `pair1080.exe` write an HTML report into a **new** directory. Specify two individual raw frames or omit both for the built-in scene. Only the built-in examples have ground truth.

Release candidate. No device service, game data or FFmpeg is bundled. See `SHA256SUMS.txt` for the included files.
