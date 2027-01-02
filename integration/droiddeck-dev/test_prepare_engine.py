"""Regression checks for a mode 70 build beside a newer standalone checkout."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
from urllib.parse import unquote, urlsplit

import prepare_engine
import prepare_motion


class EngineTest(unittest.TestCase):
    def test_foreground_trial_is_separate_from_dispatch_and_motion(self):
        manifest = json.loads((prepare_engine.HERE / "EXPORT.json").read_text())
        with tempfile.TemporaryDirectory() as tmp:
            for variant, motion in (("standalone", False), ("prepared", False), ("motion", True)):
                with self.subTest(variant=variant, motion=motion):
                    root = Path(tmp) / f"{variant} trial {motion}"
                    prepare_engine.prepare(root, motion=motion, foreground=True, standalone=variant == "standalone")
                    prepare_engine.verify_effective(root, manifest, variant, foreground=True)
                    self.assertIn("adaptive/check_evidence", (root / "check.sh").read_text())
                    self.assertIn("adaptive/check_stencil", (root / "check.sh").read_text())
                    with self.assertRaisesRegex(ValueError, "effective worker mismatch"):
                        prepare_engine.verify_effective(root, manifest, variant)
                    if variant != "standalone":
                        other = "prepared" if motion else "motion"
                        with self.assertRaisesRegex(ValueError, "effective worker mismatch: .*worker.cpp"):
                            prepare_engine.verify_effective(root, manifest, other, foreground=True)
                    worker = root / prepare_engine.FOREGROUND_WORKER
                    source = worker.read_bytes()
                    worker.write_bytes(source + b"\n")
                    with self.assertRaisesRegex(ValueError, "effective worker mismatch: .*worker.cpp"):
                        prepare_engine.verify_effective(root, manifest, variant, foreground=True)
                    worker.write_bytes(source)
                    for name in ("check_evidence.cpp", "check_stencil.cpp", "bands.h", "check_bands.cpp",
                                 "foreground.h", "project.h", "bank.h", "view.h", "midpoint.h", "compass.h"):
                        fixture = root / "bench/resident/adaptive" / name
                        contents = fixture.read_bytes()
                        fixture.write_bytes(contents + b"\n")
                        with self.assertRaisesRegex(ValueError, "effective worker mismatch: .*" + name):
                            prepare_engine.verify_effective(root, manifest, variant, foreground=True)
                        fixture.write_bytes(contents)

    def test_foreground_trial_requires_all_pins(self):
        manifest = json.loads((prepare_engine.HERE / "EXPORT.json").read_text())
        for key in manifest["foreground_trial"]:
            incomplete = {**manifest, "foreground_trial": manifest["foreground_trial"].copy()}
            incomplete["foreground_trial"].pop(key)
            with self.subTest(missing=key), self.assertRaisesRegex(ValueError, "incomplete foreground trial"):
                prepare_engine.verify_effective(Path("."), incomplete, "standalone", foreground=True)
        for key in ("standalone", "prepared", "motion"):
            changes = manifest["foreground_trial"].copy()
            name = prepare_engine.FOREGROUND_WORKER
            changes[name] = {k: v for k, v in changes[name].items() if k != key}
            with self.subTest(pin=key), self.assertRaisesRegex(ValueError, "incomplete foreground worker pins"):
                prepare_engine.verify_effective(Path("."), {**manifest, "foreground_trial": changes},
                                                "prepared", foreground=True)
        with tempfile.TemporaryDirectory() as tmp:
            dest = Path(tmp) / "empty"
            with self.assertRaisesRegex(ValueError, "motion replay requires"):
                prepare_engine.prepare(dest, motion=True, standalone=True)
            self.assertFalse(dest.exists())

    def test_effective_workers(self):
        manifest = json.loads((prepare_engine.HERE / "EXPORT.json").read_text())
        with tempfile.TemporaryDirectory() as tmp:
            standalone_root = Path(tmp) / "standalone"
            prepare_engine.prepare(standalone_root, standalone=True)
            prepare_engine.verify_effective(standalone_root, manifest, "standalone")
            for motion in (False, True):
                root = Path(tmp) / ("motion" if motion else "normal")
                prepare_engine.prepare(root, motion=motion)
                header = root / "bench/resident/adaptive/project.h"
                header.write_bytes(header.read_bytes() + b"\n")
                with self.assertRaisesRegex(ValueError, "prepared effective worker mismatch: .*project.h"):
                    prepare_engine.verify_effective(root, manifest, "prepared")

    def test_document_paths(self):
        """Follow relative file links in the source export, without the Thor workspace."""
        root = Path(__file__).resolve().parent
        files = json.loads((root / "EXPORT.json").read_text(encoding="utf-8"))["files"]
        guides = [root / name for name in files if name.lower().endswith(".md")]
        self.assertTrue(guides)
        for guide in guides + sorted(root.glob("*.md")):
            for target in re.findall(r"\]\(([^\s)]+)\)", guide.read_text(encoding="utf-8")):
                url = urlsplit(target)
                if url.scheme or url.netloc or not url.path:
                    continue
                with self.subTest(guide=str(guide.relative_to(root)), link=target):
                    path = (guide.parent / unquote(url.path)).resolve()
                    self.assertTrue(path.is_relative_to(root.parents[1]))
                    self.assertTrue(path.exists())

    def test_nested_destination(self):
        with tempfile.TemporaryDirectory() as tmp:
            # Exercise Git's repository-prefix handling without writing into the source.
            subprocess.run(["git", "init", "-q", tmp], check=True)
            dest = Path(tmp) / "worker sources"
            prepare_engine.prepare(dest)
            engine = dest / "bench/resident"
            self.assertFalse((engine / "adaptive/scroll_layer.h").exists())
            # The documented check must run every check that the export brings.
            suite = (dest / "check.sh").read_text()
            for check in engine.glob("adaptive/check_*.cpp"):
                self.assertIn(f"adaptive/{check.stem}", suite)
            # The stroke experiment builds from this worker, and only from a reviewed one.
            worker = engine / "adaptive/joined/protect/worker"
            subprocess.run([sys.executable, "-B", worker / "materialize.py", Path(tmp) / "worker.cpp"], check=True)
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
            for folder in ("networks", "shared_motion", "vulkan"):
                (sr / folder).mkdir(parents=True)
            for name in ("motion_pair.h", "neuron_pair.h", "neuron_motion.cpp"):
                (sr / "shared_motion" / name).touch()
            prepare_motion.stage_motion(output, sr)
            lab = output / "ideas/neural_upscale"
            self.assertTrue((lab / "direct15").samefile(sr / "networks"))
            self.assertTrue((lab / "neuron_motion.cpp").samefile(sr / "shared_motion/neuron_motion.cpp"))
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
            trial = root / "trial"
            prepare_motion.stage_motion(trial, sr, foreground=True)
            self.assertEqual((trial / "zerofg/worker-baseline.cpp").read_bytes(),
                             (fg / "worker-baseline.cpp").read_bytes())
            self.assertNotEqual((trial / "zerofg" / worker).read_bytes(), (fg / worker).read_bytes())
            self.assertTrue((trial / "zerofg" / header).is_file())
            self.assertTrue((trial / "zerofg/bench/resident/adaptive/check_evidence.cpp").is_file())
            self.assertFalse((fg / "bench/resident/adaptive/check_evidence.cpp").exists())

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
