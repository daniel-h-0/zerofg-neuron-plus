"""Make a mismatch between the Android build and the replay fatal."""

import json
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import coast_native as native
import coast_preflight as preflight

HERE = Path(__file__).resolve().parents[2]


class CoastNative(unittest.TestCase):
    def test_linked_payloads(self):
        modules = {name: b"spv_" + bytes([i]) for i, name in enumerate(native.STAGES)}
        pins = {k: native.sha(v) for k, v in modules.items()}
        lib = b"ELF" + b"-".join(modules.values())
        native.check_linked(lib, modules, pins)
        for raw in (lib[:-1], lib + modules["quad"], lib.replace(b"spv", b"bad", 1)):
            with self.assertRaises(ValueError):
                native.check_linked(raw, modules, pins)
        with self.assertRaises(ValueError):
            native.check_linked(lib, modules, {**pins, "phase": "0" * 64})
        with self.assertRaises(ValueError):
            native.check_linked(lib, {}, {})

    def test_overlay_boundary(self):
        keys = {
            "jsr_acc.h",
            *(stage.replace(".", "_") + ".h" for stage in native.STAGES.values()),
        }
        old = {k: "a" for k in keys} | {"unrelated": "b"}
        new = {k: "c" for k in keys} | {"unrelated": "b"}
        self.assertEqual(set(preflight.changes(old, new)), keys)
        for changed in (old, {**new, "unrelated": "x"}, {**new, "extra": "a"}):
            with self.assertRaises(ValueError):
                preflight.changes(old, changed)

    def test_partial_and_untrusted_export(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            with patch.object(native, "DEV", root):
                manifest = root / "EXPORT.json"
                manifest.write_text(json.dumps({"files": {"../escape": "abc"}}))
                with self.assertRaises(ValueError):
                    native.stage(root, None)
                with self.assertRaises(FileExistsError):
                    native.stage(root, None)
                with self.assertRaises(ValueError):
                    preflight.compare(root, root)

    def test_no_implicit_signing(self):
        for args in (["--coast-trial"], ["--foreground-trial", "--coast-trial"]):
            result = subprocess.run(
                ["bash", HERE / "build_candidate.sh", *args, "--signed", "unused"],
                check=False,
                capture_output=True,
                text=True,
                env={"PATH": "/usr/bin:/bin"},
            )
            self.assertEqual(result.returncode, 2)
            self.assertIn("native-only", result.stderr)
