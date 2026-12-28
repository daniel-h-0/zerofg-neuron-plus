"""Private Android build inputs for the two independent SR startup options."""
import hashlib
import itertools
import json
from pathlib import Path
import runpy
import sys
import tempfile
import unittest
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[2]


class Startup(unittest.TestCase):
    def test_legacy_archive_rejects_private_flags(self):
        assemble = runpy.run_path(str(ROOT/"suite/package.py"))["assemble"]
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root/"native").mkdir()
            for key in ("srDriverCache", "srLazyFallback"):
                (root/"native/build.json").write_text(json.dumps({key: True}))
                with self.assertRaisesRegex(ValueError, "startup options"):
                    assemble(root, root/"dist")

    def test_header_and_receipt(self):
        with patch.object(sys, "path", [str(ROOT/"app"), *sys.path]), patch.dict(sys.modules):
            import native
            import prepare

            for lab, cache, lazy in itertools.product((False, True), repeat=3):
                with self.subTest(lab=lab, cache=cache, lazy=lazy), tempfile.TemporaryDirectory() as temp:
                    src = Path(temp)/"staging"/"waylandcomp"/"src"
                    src.mkdir(parents=True)
                    native.patch(src, lab, cache, lazy)
                    header = src/"zero_app_config.h"
                    root = native.LAB_ROOT if lab else native.ROOT
                    cfg = f'#pragma once\n#define ZERO_ROOT "{root}"\n'
                    args = {}
                    if cache:
                        args["srDriverCache"] = True
                        cfg += "#define JSR_POST_DRIVER_CACHE 1\n"
                    if lazy:
                        args["srLazyFallback"] = True
                        cfg += "#define JSR_POST_LAZY_FALLBACK 1\n"
                    self.assertEqual(header.read_bytes(), cfg.encode())
                    # Use the production inventory. No simulated build root can
                    # make missing source inputs pass verification.
                    comp = ROOT/"compositor"
                    revision = prepare.CURRENT
                    paths = [*comp.glob("*.h"), comp/"framegen_neuron.cpp",
                             comp/prepare.compositor_patch(revision), ROOT/"layer/jitter_shm.h",
                             ROOT/"npu_sr/zsr_npu_proto.h", src/"zero_metrics.h", src/"zero_child.h"]
                    hashes = {p.name: prepare.digest(p) for p in paths}
                    hashes[header.name] = hashlib.sha256(cfg.encode()).hexdigest()
                    meta = dict(droiddeck=revision, overlay=hashes, **args)
                    prepare.verify_overlay(meta, root)
                    for key in ("srDriverCache", "srLazyFallback"):
                        other = dict(meta)
                        if key in other:
                            del other[key]
                        else:
                            other[key] = True
                        with self.assertRaisesRegex(ValueError, "zero_app_config"):
                            prepare.verify_overlay(other, root)
                        for bad in (1, False, None):
                            with self.assertRaisesRegex(ValueError, "startup switch"):
                                prepare.verify_overlay({**meta, key: bad}, root)


if __name__ == "__main__":
    unittest.main()
