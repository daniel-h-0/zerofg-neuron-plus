# Reflected camera controls

These host-only controls compare candidate frame generators on identical
inputs. Each case projects a supplied texture onto a turning camera with
roll, adds the selected layer, and renders every intermediate phase from
that scene. Samples outside the texture reflect at its boundary. This tests
clipping and moving graphics in a known synthetic scene. It does not measure
gameplay or display timing.

Use two local RGBA8 frames of the same size. The first four seeds use the
first texture, the next four use the second and the pattern repeats. Both
textures stay private. The campaign used the first clean forest and town
inputs at each output height, in that order.

## Generate and score

From this folder, select a new private output directory. Use 1280×720
frames for height 720 and 1920×1080 for height 1080.

```sh
python3 schedule.py 720 "$FIRST" "$SECOND" "$OUT" --seeds 8 28 73
for gap in 2 3 4; do
    CXX="$PWD/../device/reference.sh" python3 ../run.py "$BASE" \
        "$OUT/gap$gap.json" "$OUT/result$gap.csv" --gap "$gap" \
        --candidate "$NEXT" --tiles "$OUT/tiles$gap.csv"
done
python3 -m unittest test_schedule.py
```

`BASE` and `NEXT` name the two resident `adaptive` source directories.
Run the render and scoring commands with the workstation's shared CPU
allocation helper where applicable. The renderer and scorer run serially.
For a full pass, replace `--seeds 8 28 73` with `--all`. This generates
96 cases per height with 40 ×2, 28 ×3 and 28 ×4 intervals. There are
180 withheld frames per height. The raw outputs use about 1.4 GB at 720
and 3.1 GB at 1080. Only gaps represented by the selected seeds produce
a manifest. Use the corresponding gap with each manifest.

## Independent replay

`schedule.spec(seed)` returns the seed, signed horizontal travel, roll,
layer kind and gap. Layer 0 has no overlay. Layer 1 uses moving slats,
2 uses a translucent object, 3 adds an opaque panel, and 4 changes the
object's colors. Each nonzero kind also includes a line of screen text.
The renderer uses a reflected bilinear lookup on the original texture
and writes opaque alpha throughout.

Build `grade.cpp` with `schedule.build(height, folder)`. Use
`schedule.render(program, height, seed, texture)` to obtain the two
endpoints and then the packed interior phases. Give only the endpoints
to the worker. The low-level packet starts with one byte for the gap
and one for the seed, followed by A, B and all interior images in time
order. The manifest file instead uses chronological A, interiors, B
order for the existing scorer. `receipt.json` binds both textures, each
recipe, endpoint pairs and complete low-level packets with SHA-256.
Compare packet hashes when changing machines, compilers or math libraries.
The reference renderer uses g++ with floating-point contraction disabled.
