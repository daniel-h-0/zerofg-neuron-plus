"""Regression checks for a mode 70 build beside a newer standalone checkout."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import prepare_engine
import prepare_motion


class EngineTest(unittest.TestCase):
    def test_nested_destination(self):
        with tempfile.TemporaryDirectory() as tmp:
            # Exercise Git's repository-prefix handling without writing into the source.
            subprocess.run(["git", "init", "-q", tmp], check=True)
            dest = Path(tmp) / "worker sources"
            prepare_engine.prepare(dest)
            engine = dest / "bench/resident"
            self.assertFalse((engine / "adaptive/scroll_layer.h").exists())
            with self.assertRaises(FileExistsError):
                prepare_engine.prepare(dest)
            # An explicit toolchain selection must never silently pick a different SDK.
            out = Path(tmp) / "output"
            env = dict(os.environ, HEXAGON_BIN=str(Path(tmp) / "missing tools"),
                       HEXAGON_SDK_ROOT=tmp, ANDROID_NDK_HOME=tmp)
            refused = subprocess.run(["bash", dest / "integration/droiddeck-dev/build_workers.sh", out],
                                     env=env, text=True, capture_output=True)
            self.assertEqual(refused.returncode, 2)
            self.assertIn("missing tools/hexagon-clang", refused.stderr)
            self.assertFalse(out.exists())
            (engine / "adaptive/modes.h").write_text("inline constexpr int latest_mode=71;")
            result = subprocess.run(["bash", dest / "integration/droiddeck-dev/build_workers.sh",
                                     "--check"], capture_output=True)
            self.assertEqual(result.returncode, 2)
            self.assertIn(b"mode 70", result.stderr)

    def test_optional_motion_isolated(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            sr, output = root / "ZeroSR", root / "motion sources"
            with self.assertRaises(FileNotFoundError):
                prepare_motion.stage_motion(output, sr)
            self.assertFalse(output.exists())
            (sr / "vulkan").mkdir(parents=True)
            for name in ("motion_pair.h", "neuron_pair.h", "neuron_motion.cpp", "vulkan/verify.py"):
                (sr / name).touch()
            prepare_motion.stage_motion(output, sr)
            self.assertTrue((output / "ideas/neural_upscale").samefile(sr))
            with self.assertRaises(FileExistsError):
                prepare_motion.stage_motion(output, sr)
            fg = output / "zerofg"
            prepare_engine.prepare(root / "normal")
            worker = Path("bench/resident/worker.cpp")
            self.assertEqual((fg / "worker-baseline.cpp").read_bytes(),
                             (root / "normal" / worker).read_bytes())
            self.assertNotEqual((fg / worker).read_bytes(), (fg / "worker-baseline.cpp").read_bytes())
            header = Path("bench/resident/adaptive/stack/publication.h")
            self.assertTrue((fg / header).is_file())
            self.assertFalse((root / "normal" / header).exists())

    def test_bad_export(self):
        with tempfile.TemporaryDirectory() as tmp:
            dest = Path(tmp) / "output"
            with patch.object(prepare_engine.hashlib, "sha256") as sha:
                sha.return_value.hexdigest.return_value = "stale"
                with self.assertRaisesRegex(ValueError, "export mismatch"):
                    prepare_engine.prepare(dest)
            self.assertFalse(dest.exists())


if __name__ == "__main__":
    unittest.main()
