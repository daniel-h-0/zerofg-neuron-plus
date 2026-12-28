"""Keep the Grid comparison independent of shipped rendering and GPU timing."""

import importlib.util
import tempfile
import unittest
from pathlib import Path

PATH = (
    Path(__file__).resolve().parents[2]
    / "tests/resolve/network_control.py"
)
spec = importlib.util.spec_from_file_location("network_control", PATH)
nc = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nc)
SOURCE = nc.ROOT / "compositor"


class NetworkControl(unittest.TestCase):
    def test_all_seven_release_headers_must_match(self):
        with tempfile.TemporaryDirectory() as temp:
            ref = Path(temp)
            for name in nc.GRID:
                (ref / name).write_bytes((SOURCE / name).read_bytes())
            self.assertEqual(len(nc.verify_grid(SOURCE, ref)), 7)
            for name in nc.GRID:
                path = ref / name
                path.write_bytes(b"wrong")
                with self.assertRaisesRegex(ValueError, name):
                    nc.verify_grid(SOURCE, ref)
                path.write_bytes((SOURCE / name).read_bytes())

    def test_only_the_legacy_decoder_is_replaced(self):
        header, shaders = nc.control(SOURCE)
        self.assertEqual(
            set(shaders), {"jitter_spatial.frag", "jitter_scene.frag", "jsr_acc.frag"}
        )
        self.assertIn("if (jsr_source_cycle(", header)
        self.assertIn("if (any) { pc.st[1] = 1.0f;", header)
        for name, shader in shaders.items():
            self.assertIn("zsr_colour(", shader)
            self.assertNotIn("zsr_correction(", shader)
            if name == "jsr_acc.frag":
                self.assertIn("#define JSR_ANY 1", shader)
                self.assertIn('#include "zsr_temporal_weights.glsl"', shader)
                self.assertIn("texture(u_res, us).r * pc.st.y + pc.st.z", shader)
            else:
                self.assertIn("pc.grid_cfg.y", shader)
                self.assertIn("texelFetch(u_res, op, 0)", shader)
                self.assertNotIn("pc.size", shader)
                self.assertEqual(
                    "#define JSR_SCENE 1" in shader, name == "jitter_scene.frag"
                )

    def test_changed_shader_or_short_input_fails_closed(self):
        for text in ("missing", "match match"):
            with self.assertRaises(ValueError):
                nc.change(text, "match", "new")
        with tempfile.TemporaryDirectory() as temp:
            source = Path(temp)
            (source / "labels.txt").write_text("0 0 0 0\n" * 24)
            (source / "in.rgba").touch()
            with self.assertRaisesRegex(ValueError, "complete input"):
                nc.null_check(source / "unused", "1280x720", "rgss", source)

    def test_grid15_split_uses_only_the_existing_five_four_route(self):
        hook = "jitter_sr_hook.h"
        original = (SOURCE / hook).read_text()
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            (path / hook).write_text(original)
            shaders = {}
            nc.grid15_control(path, "stock", None, shaders)
            self.assertEqual((path / hook).read_text(), original)
            nc.grid15_control(path, "split", None, shaders)
            self.assertEqual(
                (path / hook).read_text(),
                original.replace("if (!jsr_grid15_split())", "if (0)"),
            )
            self.assertFalse(shaders)
            with self.assertRaisesRegex(ValueError, "one occurrence"):
                nc.grid15_control(path, "split", None, shaders)
            with self.assertRaisesRegex(ValueError, "unknown"):
                nc.grid15_control(path, "invalid", None, shaders)

    def test_direct_grid15_changes_only_the_loads(self):
        original = (SOURCE / "grid_head15.comp").read_text()
        result = nc.direct_head(original)
        self.assertNotIn("sh_f", result)
        self.assertNotIn("barrier()", result)
        self.assertIn(
            "clamp(tile_base + ivec2(bx + dx, by + dy), ivec2(0), in_max)", result
        )
        for i in (0, 1):
            self.assertIn(f"mediump vec4 f{i} = texelFetch(u_f{i}, q, 0);", result)
        self.assertEqual(original.split("int t2 =")[1], result.split("int t2 =")[1])
        with self.assertRaises(ValueError):
            nc.direct_head(result)


if __name__ == "__main__":
    unittest.main()
