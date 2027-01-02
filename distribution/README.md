# Neuron+ RC1

[Windows replay](windows.md) · [Android integration](android.md) · [Inline buffer contract](../bench/resident/present/link/INLINE.md)

The two builds have different jobs. Windows renders the scalar reference and creates comparison reports. Android supplies an arm64 client and matching owner and worker pairs for 720p and 1080p. Each kit is for one Hexagon version: `v73` (default, 8 Gen 2), `v75` (8 Gen 3), `v79` (8 Elite) or `v81` (8 Elite Gen 5). Neither requires a ZeroSR checkout at runtime.

| Input | Starting configuration | Reason |
| --- | --- | --- |
| Gameplay with HUD / camera motion (recommended) | **70**, clocked session | Protects close foreground objects, small text, fixed HUDs and minimaps, ignores black bars when it looks for a scene change, and corrects the midpoint at ×2. At 1080p use 30 or 40 fps input: at 60 → 120 [12 % of pairs were late](../RESULTS.md#the-hud-memory-and-its-cost). |
| Unknown cadence or frequent repeats | 69, ordinary session | No invented timestamps. Avoids the ×2 midpoint substep on irregular cadences. |
| ×3 or ×4 with camera acceleration | **70** (clocked) or 69 | Mode 70 protects foreground and HUD at every factor. One part of the foreground protection works only in a clocked session, with evenly spaced pictures and at most 33.33 ms between real frames. |

The application still owns capture, buffer transitions, synchronization, scheduling and failure recovery. The [source license](../LICENSE.md) covers the original code and documentation and excludes release downloads.

## Build from a clean checkout

Use Linux or WSL, Python 3.10+, Bash, GNU coreutils and a fresh destination. The Windows build uses MinGW-w64 with POSIX threads and a static runtime. Android requires the Linux NDK and Hexagon SDK described in [BUILD.md](../BUILD.md#hexagon-worker). Supply absolute SDK paths. Build each target independently (`RESIDENT_ARCH=v73|v75|v79|v81`).

```sh
mkdir -p build
bash distribution/build.sh windows build/windows
python3 -I distribution/package.py windows build/windows build/NeuronPlus-RC1-Windows-x64.zip

for arch in v73 v75 v79 v81; do
    RESIDENT_ARCH=$arch bash distribution/build.sh android "build/android-$arch"
    python3 -I distribution/package.py android "build/android-$arch" "build/NeuronPlus-RC1-Android-arm64-$arch.zip"
done
```

The Android kit records the target in `ARCH.txt`. The packager checks both DSP ELF headers against that target, and `distribution/build.sh` refuses an `owner` that depends directly on `libcdsprpc.so`. The owner [loads it at run time](../BUILD.md#how-the-owner-finds-fastrpc). The packager also checks each staged file against the build manifest, rewrites references to source-only documents as text and includes a fresh SHA-256 list. It refuses an existing ZIP. Raw clips and driver libraries stay outside both kits.

## Checks

Run `bash check.sh` and `bash examples/check.sh` for the host algorithms. Use `python3 -B -m unittest discover -s examples` with the replay dependencies. On Windows, run these commands against the extracted files.

```bat
python -I examples\check_stream.py path\to\footage720.exe 720
python -I examples\check_stream.py path\to\footage1080.exe 1080
```

The checks cover endpoint placement, ×2 through ×4, the final hold, source intervals, partial inputs and unsupported requests. For optional motion sharing, set `ZEROSR` to an absolute checkout and run `python3 -B bench/resident/adaptive/stack/check.py --mode 70`. The checker compares the output records to the independent mode 69 producer.

## Validation status

After extraction, run `bash distribution/check_android.sh path/to/extracted-kit` with CMake 3.22+, Ninja and the NDK to check the consumer contract offline.

The Android client linked into a separate arm64 API 33 shared library using the packaged CMake target. API 32 and x86-64 configurations were rejected.

| Target | Compiled, 720p and 1080p | Simulator, 720p | Ran on a device |
| --- | --- | --- | --- |
| `v73` | yes | same bytes as the reference | yes, the AYN Thor ([times](../RESULTS.md#january-2027-on-the-thor)) |
| `v75`, `v79`, `v81` | yes | same bytes as the reference | no |

In the simulator, the [HUD memory check](../bench/resident/adaptive/check_hud_memory.cpp) drew several pairs in mode 70 on each target, with whole frames, bands and split output.

The `v73` measurements ran the workers in a test program and, without the HUD memory, in DroidDeck. An extracted kit has not been accepted on a device as a whole.

On the target, start with the matching probe and independent input intervals. Then test the host compositor with real fences, a known driver (Turnip or Qualcomm's own) and normal GPU contention. Include cuts, skipped presents, progressive completion and recovery after a failed request. Measure time to first output, last output, missed deadlines and displayed cadence separately.
