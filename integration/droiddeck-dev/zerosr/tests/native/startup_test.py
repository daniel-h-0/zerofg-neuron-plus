"""Private Android build inputs for the two independent SR startup options."""
import hashlib
import itertools
import json
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[2]


class Startup(unittest.TestCase):
    def test_neuron_native_planes(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp)/"ahb"
            here = ROOT/"tests/native"
            subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-UNDEBUG",
                            "-I", here/"include", "-I", ROOT/"compositor", here/"neuron_ahb_test.cpp",
                            "-o", exe], check=True)
            subprocess.run([exe], check=True)

    def test_portable_kit_has_the_same_plane_import(self):
        # Beside this tree here, at the root of the exported repository.
        link = "bench/resident/present/link/transport.hpp"
        kits = [p for p in (ROOT.parent/"zerofg"/link, ROOT.parents[2]/link) if p.is_file()]
        if not kits:
            self.skipTest("no ZeroFG kit with this import")
        for kit in kits:
            self.assertEqual(kit.with_name("neuron_ahb.h").read_bytes(), (ROOT/"compositor/neuron_ahb.h").read_bytes())

    def test_linked_programs_keep_the_worker_search_order(self):
        with patch.object(sys, "path", [str(ROOT/"app"), *sys.path]), patch.dict(sys.modules):
            import prepare
            fg_ld = b"LD_LIBRARY_PATH=%s\0"
            system_first = b"LD_LIBRARY_PATH=%s:/system/lib64:/vendor/lib64\0"
            good = fg_ld + system_first
            vendor_first = b"LD_LIBRARY_PATH=%s:/vendor/lib64:/system/lib64\0"
            names = ("pair_probe.cpp", "pair_check.hpp", "private_child.hpp")
            overlay = {n: prepare.digest(ROOT/"suite"/n) for n in names}
            with tempfile.TemporaryDirectory() as tmp:
                folder = Path(tmp)
                libs = [folder/n for n in ("libzerocheck.so", "libdroiddeckwayland.so")]
                for f in libs:
                    f.write_bytes(good)

                def verify():
                    # Rehash each mutation to isolate the executable check.
                    prepare.verify_pair(folder, dict(overlay=overlay, pairCheck=prepare.digest(libs[0]),
                                                     compositor=prepare.digest(libs[1])))

                verify()
                for f in libs:
                    for value in (b"", fg_ld, fg_ld[:-1], system_first, vendor_first,
                                  good + vendor_first, good + b"LD_LIBRARY_PATH=%s:other\0"):
                        f.write_bytes(value)
                        with self.subTest(name=f.name, value=value), self.assertRaisesRegex(
                                ValueError, "search order in " + f.name):
                            verify()
                    f.write_bytes(good)

    def test_linked_compositor_matches_its_plane_record(self):
        with patch.object(sys, "path", [str(ROOT/"app"), *sys.path]), patch.dict(sys.modules):
            import prepare
            names = ("pair_probe.cpp", "pair_check.hpp", "private_child.hpp")
            overlay = {n: prepare.digest(ROOT/"suite"/n) for n in names}
            with tempfile.TemporaryDirectory() as tmp:
                folder = Path(tmp)
                libs = [folder/n for n in ("libzerocheck.so", "libdroiddeckwayland.so")]
                good = b"LD_LIBRARY_PATH=%s\0LD_LIBRARY_PATH=%s:/system/lib64:/vendor/lib64\0"
                for f in libs:
                    f.write_bytes(good)

                def verify(**args):
                    prepare.verify_pair(folder, dict(overlay=overlay, pairCheck=prepare.digest(libs[0]),
                                                     compositor=prepare.digest(libs[1]), **args))

                verify()
                label = b"available: native Android hardware buffers\0"
                marker = b"9 Android hardware buffer slots\0"
                for base in (prepare.LSFG4, prepare.CURRENT):
                    receipt = dict(droiddeck=base, neuronPlaneImport=prepare.PLANE_IMPORT)
                    for value in (b"", label, marker):
                        libs[1].write_bytes(good + value)
                        with self.assertRaisesRegex(ValueError, "Android buffer import"):
                            verify(**receipt)
                    libs[1].write_bytes(good + label + marker)
                    verify(**receipt)
                    # A build that carries the import must say so.
                    with self.assertRaisesRegex(ValueError, "Android buffer import"):
                        verify(droiddeck=base)
                    for value in (True, None, "ahb"):
                        with self.assertRaisesRegex(ValueError, "plane import"):
                            verify(droiddeck=base, neuronPlaneImport=value)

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
                    meta = dict(droiddeck=revision, overlay=hashes, neuronPlaneImport=prepare.PLANE_IMPORT, **args)
                    prepare.verify_overlay(meta, root)
                    with self.assertRaisesRegex(ValueError, "plane import"):
                        prepare.verify_overlay({k: v for k, v in meta.items() if k != "neuronPlaneImport"}, root)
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
