"""Check the EGL truth pass independently of ZeroSR and the vendor runtimes."""
import argparse
from pathlib import Path
import subprocess
import tempfile

import numpy as np


def check(program, textures, work):
    frames = 19
    full, low = (frames, 270, 480), (frames, 180, 320)

    def draw(name, *args, seq="walk"):
        root = work / name
        subprocess.run([program, textures, root, "forest", seq, str(frames),
                        "in=320x180", "out=480x270", "spp=4", *args], check=True)
        return root

    def read(root, filename, shape=full, dtype="u1"):
        return np.memmap(root / filename, dtype, "r").reshape(shape)

    base = draw("standard")
    separated = draw("layers", "layers=1")
    world_only = draw("world", "hud=hidden")
    for name in ("truth.rgba", "flow.bin", "id.bin", "coverage.r8", "instance.u32", "in.rgba"):
        assert (base / name).read_bytes() == (separated / name).read_bytes(), name
    assert (world_only / "truth.rgba").read_bytes() == (separated / "world.rgba").read_bytes()
    screen = read(separated, "screen.rgba", (*low, 4)).astype("f4")
    np.testing.assert_equal(screen[:8], np.broadcast_to(screen[0], screen[:8].shape))
    assert np.any(screen[8] != screen[7])
    alpha = screen[..., 3:4] / 255
    assert (alpha > 0).any() and (alpha == 0).any() and ((alpha > 0) & (alpha < 1)).any()
    composite = screen[..., :3] + read(world_only, "in.rgba", (*low, 4))[..., :3] * (1-alpha)
    direct = read(base, "in.rgba", (*low, 4))[..., :3]
    # Two independently rounded RGBA8 blends where text covers a bar.
    np.testing.assert_equal(composite[alpha[..., 0] == 0], direct[alpha[..., 0] == 0])
    assert np.abs(composite - direct).max() <= 3
    full_inputs = draw("engine", "inputs=1")
    hidden = draw("hidden", "inputs=1", "hud=hidden")
    shifted = draw("shifted", "inputs=1", "hud=shifted")
    blink = draw("blink", "inputs=1", "hud=blink")
    alternate = draw("alternate", "inputs=1", "bias=-.58", "pattern=halton")
    for name in ("in.rgba", "labels.txt", "flow.bin", "instance.u32", "id.bin"):
        assert (base / name).read_bytes() == (full_inputs / name).read_bytes(), name
    for name in ("truth.rgba", "truth.rgb16f", "coverage.r8"):
        expected = (full_inputs / name).read_bytes()
        assert all((d / name).read_bytes() == expected for d in (alternate, shifted)), name
    assert (full_inputs / "in.rgba").read_bytes() != (shifted / "in.rgba").read_bytes()
    labels = np.loadtxt(alternate / "labels.txt")
    np.testing.assert_array_equal(labels[:, 1], np.arange(frames) % 18)
    np.testing.assert_allclose(labels[[0, 18], 2:], [[0., -1/6]] * 2, atol=1e-6)
    ids = read(full_inputs, "id.bin")
    instance = read(full_inputs, "instance.u32", full, "<u4")
    assert np.unique(instance[ids == 2]).size > 100
    assert np.all((instance == 0) == (ids == 0))
    alpha = read(full_inputs, "coverage.r8")
    assert (alpha > 0).any() and ((ids != 6) & (alpha > 0)).any()
    assert not read(hidden, "coverage.r8").any()
    assert not (read(hidden, "id.bin") == 6).any()
    # Fully transparent glyph fragments must leave the moving world intact.
    for name, shape, dtype in (("id.bin", full, "u1"), ("instance.u32", full, "<u4"),
                               ("flow.bin", (*full, 2), "<f2")):
        actual, world = (read(d, name, shape, dtype) for d in (full_inputs, hidden))
        np.testing.assert_array_equal(actual[ids != 6], world[ids != 6])
    present = read(blink, "coverage.r8").max((1, 2)) != 0
    np.testing.assert_array_equal(present, (np.arange(frames) // 3) % 2)
    z = read(full_inputs, "depth.r32f", low, "<f4")
    mv = read(full_inputs, "motion.rg16f", (*low, 2), "<f2")
    reactive = read(full_inputs, "reactive.r8", low)
    assert np.isfinite(mv).all() and not mv[0].any() and np.abs(mv).max() > 1
    assert z.min() == 0 and z.max() == 1 and not mv[z == 1].any()
    assert (reactive[z == 1] > 0).any()
    truth = read(full_inputs, "truth.rgb16f", (*full, 3), "<f2").astype("f4")
    encoded = np.where(truth <= .0031308, 12.92 * truth, 1.055 * truth ** (1 / 2.4) - .055)
    rgba = read(full_inputs, "truth.rgba", (*full, 4))
    assert np.max(np.abs(255 * encoded - rgba[..., :3])) < 1
    still = draw("still", "inputs=1", "hud=hidden", "wind=0", seq="rest")
    sky = read(still, "depth.r32f", low, "<f4") == 0
    # The picture moved on the raster. A static sky did not move in the world.
    assert np.max(np.abs(read(still, "motion.rg16f", (*low, 2), "<f2")[sky])) < .005
    cut = draw("cut", "inputs=1", "truth=0", seq="cut")
    assert not read(cut, "motion.rg16f", (*low, 2), "<f2")[frames//2].any()
    for seq in ("cut", "stopgo"):
        short = cut if seq == "cut" else draw(seq, "inputs=1", "truth=0", seq=seq)
        extended = draw(seq + "-tail", "inputs=1", "truth=0", "tail=9", seq=seq)
        assert len(np.loadtxt(extended / "labels.txt")) == frames + 9
        for name in ("in.rgba", "labels.txt", "motion.rg16f", "depth.r32f"):
            prefix = (short / name).read_bytes()
            longer = (extended / name).read_bytes()
            assert len(longer) > len(prefix) and longer.startswith(prefix), (seq, name)
    print("Verified surface identity, HUD coverage, engine inputs and independent reference.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("render", type=Path)
    parser.add_argument("textures", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as directory:
        check(args.render.resolve(), args.textures.resolve(), Path(directory))
