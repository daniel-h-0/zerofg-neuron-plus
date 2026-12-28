"""Keep unlike source streams and accidental spatial fallbacks out of ratio comparisons."""
import importlib.util
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[2]


def load(name):
    spec = importlib.util.spec_from_file_location(Path(name).stem, ROOT / name)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


with patch.object(sys, "path", [str(ROOT / "temporal_bench"), *sys.path]):
    ratio = load("temporal_bench/ratio.py")


class Ratio(unittest.TestCase):
    def test_menu_and_benchmark_use_the_same_filter(self):
        chain = load("spatial/into_chain.py")
        before, after = ("\n".join(parts) for parts in zip(*chain.EDITS))
        self.assertEqual(chain.patch(before), after)
        self.assertEqual(chain.patch(after), after)
        overlay = (ROOT / "compositor/droiddeck-cc7a51d-jitter-sr.patch").read_text()
        for old, new in chain.EDITS:
            with self.subTest(edit=old[:42]):
                with self.assertRaises(ValueError):
                    chain.patch(before.replace(old, new))
                for line in new.splitlines():
                    if line not in old.splitlines():
                        self.assertIn("+" + line, overlay)

    def test_filter_preferences_are_scoped(self):
        with patch.dict(sys.modules, native=load("app/native.py")):
            display = load("app/display_filter.py")
        source = """    val upscalerChoices = listOf(4 to "AMD FSR 1", 3 to "GSR")
    private val upscalerLabels = upscalerChoices.toMap()
    fun spatial(mode: Int) = canonicalUpscaler(mode) in 3..8
    fun sharp(m: Int): Boolean { return m in 3..8 && m != 6 }
    fun upscaleSharpness(context: Context): Int = prefs(context).getInt("upscaleSharpness", 75).coerceIn(0, 100)

    fun setUpscaleSharpness(context: Context, pct: Int) {
        prefs(context).edit().putInt("upscaleSharpness", pct.coerceIn(0, 100)).apply()
    }"""
        result = display.preferences(source)
        self.assertIn('4 to "AMD FSR 1", ZERO_SR to "ZeroSR GPU", 3 to', result)
        self.assertIn('getInt(sharpnessKey(mode), if (mode == ZERO_SR) 0 else 75)', result)
        self.assertIn('putInt(sharpnessKey(mode), pct.coerceIn(0, 100))', result)
        with self.assertRaises(ValueError):
            display.preferences(result)

    def test_render_provenance(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            render, tex = root / "render", root / "leaf.rgba"
            render.write_bytes(b"1")
            tex.write_bytes(b"2")

            def check(out="1920x1080", frames=34, across=1.0, seed=7):
                ratio.check_corpus(root, render, root, out, frames, across, seed)

            check()
            check()
            for change in (dict(out="1280x720"), dict(frames=24), dict(across=0.9), dict(seed=8)):
                with self.assertRaises(ValueError):
                    check(**change)
            for path in (render, tex):
                body = path.read_bytes()
                path.write_bytes(b"new")
                with self.assertRaises(ValueError):
                    check()
                path.write_bytes(body)
            (root / "corpus.json").unlink()
            (root / "scores.json").write_text("{}")
            with self.assertRaises(ValueError):
                check()

    def test_spatial_temporal_and_partial_runs(self):
        with tempfile.TemporaryDirectory() as tmp:
            output = Path(tmp) / "out"
            output.write_bytes(bytes(64 * 4 * 16))

            def check(temporal, locked):
                log = "".join(f"{i} 0 0 {n} 0\n" for i, n in enumerate(locked))
                return ratio.check_replay(16, temporal, output, 64, log)

            spatial = [0] * 16
            counts = [max(0, i - 6) for i in range(16)]
            self.assertEqual(check(False, spatial), 0)
            self.assertEqual(check(True, counts), 9)
            for temporal, data in [(False, counts), (True, spatial), (True, counts[:-1]),
                                   (True, counts[:-2] + [counts[-3], counts[-2]])]:
                with self.assertRaises(ValueError):
                    check(temporal, data)
            output.write_bytes(bytes(64 * 4 * 15))
            with self.assertRaises(ValueError):
                check(True, counts)

    def test_compare_the_same_sharpness(self):
        self.assertIn("sharp=0.20", ratio.ARMS["any"][1])
        self.assertEqual(ratio.ARMS["zsr20"], (0, ["stock=9:20"]))


if __name__ == "__main__":
    unittest.main()
