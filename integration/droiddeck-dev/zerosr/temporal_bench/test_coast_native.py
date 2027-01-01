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
    def test_new_trials_require_explicit_selection(self):
        for name in (
            "brake",
            "reef",
            "cove",
            "finch",
            "direction",
            "wren",
            "smooth",
            "lark",
            "kestrel",
        ):
            self.assertEqual(
                native.variant(False, False, **{"use_" + name: True}),
                (name, getattr(native, name).profile()),
            )
            with self.assertRaises(ValueError):
                native.variant(False, False, use_wake=True, **{"use_" + name: True})
        with self.assertRaises(ValueError):
            native.variant(False, False, use_brake=True, use_reef=True)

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

    def test_receipt_names_every_linked_shader(self):
        for shared, count in ((False, 4), (True, 5)):
            pins = native.stages(shared)
            names = native.verified_shaders({"shaders": pins})
            self.assertIn(f"Verified {count} reconstruction shaders", names)
            self.assertEqual("tally" in names, shared)
            for key in pins:
                self.assertIn(key, names)

    def test_shared_tally_requires_matching_build(self):
        modules = {k: b"-SPV-" + k.encode() + b"-" for k in native.stages(True)}
        pins = {k: native.sha(raw) for k, raw in modules.items()}
        lib = b"ELF" + b"".join(modules.values())
        native.check_linked(lib, modules, pins, use_kestrel=True)
        without = {key: value for key, value in modules.items() if key != "tally"}
        old = {key: pins[key] for key in without}
        with self.assertRaisesRegex(ValueError, "incomplete"):
            native.check_linked(lib, without, old, use_kestrel=True)
        with self.assertRaisesRegex(ValueError, "shader tally"):
            native.check_linked(
                lib.replace(modules["tally"], b""), modules, pins, use_kestrel=True
            )
        with self.assertRaises(ValueError):
            native.check_linked(lib, modules, pins)
        with self.assertRaises(ValueError):
            native.check_linked(lib + modules["tally"], modules, pins, use_kestrel=True)
        with self.assertRaises(ValueError):
            native.check_linked(lib[:-1], modules, pins, use_kestrel=True)
        headers = {
            "jsr_acc.h",
            *(s.replace(".", "_") + ".h" for s in native.stages(True).values()),
        }
        old = dict.fromkeys(headers, "a")
        new = dict.fromkeys(headers, "b")
        self.assertEqual(set(preflight.changes(old, new, use_kestrel=True)), headers)
        with self.assertRaises(ValueError):
            preflight.changes(old, new)
        new["jsr_acc_tally_frag.h"] = "a"
        with self.assertRaises(ValueError):
            preflight.changes(old, new, use_kestrel=True)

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

    def test_distinct_profiles(self):
        name, pins = native.variant(False, True)
        self.assertEqual(name, "tide")
        self.assertEqual(
            native.variant(False, False, use_surf=True), ("surf", native.surf.profile())
        )
        for flags in ((True, False, False), (False, True, False), (False, False, True)):
            with self.assertRaises(ValueError):
                native.variant(*flags, use_surf=True)
        self.assertEqual(
            native.variant(False, False, use_wake=True), ("wake", native.wake.profile())
        )
        for flags in (
            (True, False, False, False),
            (False, True, False, False),
            (False, False, True, False),
            (False, False, False, True),
        ):
            with self.assertRaises(ValueError):
                native.variant(*flags, use_wake=True)
        label, trial = native.variant(False, False, True)
        self.assertEqual(label, "swell")
        self.assertNotEqual(trial["executable"], pins["executable"])
        for flags in ((True, False), (False, True), (True, True)):
            with self.assertRaises(ValueError):
                native.variant(*flags, use_swell=True)
        with self.assertRaises(ValueError):
            native.variant(True, True)
        for recovery in (True, False):
            _, ref = native.variant(recovery, False)
            self.assertNotEqual(ref["executable"], pins["executable"])
            self.assertEqual(ref["source"]["jsr_acc.h"], pins["source"]["jsr_acc.h"])

    def test_no_implicit_signing(self):
        for args in (
            ["--kestrel-trial"],
            ["--foreground-trial", "--kestrel-trial"],
            ["--lark-trial"],
            ["--foreground-trial", "--lark-trial"],
            ["--smooth-trial"],
            ["--foreground-trial", "--smooth-trial"],
            ["--wren-trial"],
            ["--foreground-trial", "--wren-trial"],
            ["--direction-trial"],
            ["--foreground-trial", "--direction-trial"],
            ["--finch-trial"],
            ["--foreground-trial", "--finch-trial"],
            ["--cove-trial"],
            ["--foreground-trial", "--cove-trial"],
            ["--reef-trial"],
            ["--brake-trial"],
            ["--foreground-trial", "--brake-trial"],
            ["--foreground-trial", "--reef-trial"],
            ["--wake-trial"],
            ["--foreground-trial", "--wake-trial"],
            ["--surf-trial"],
            ["--foreground-trial", "--surf-trial"],
            ["--swell-trial"],
            ["--foreground-trial", "--swell-trial"],
            ["--tide-trial"],
            ["--foreground-trial", "--tide-trial"],
            ["--coast-trial"],
            ["--coast-recovery"],
            ["--foreground-trial", "--coast-trial"],
            ["--foreground-trial", "--coast-recovery"],
        ):
            result = subprocess.run(
                ["bash", HERE / "build_candidate.sh", *args, "--signed", "unused"],
                check=False,
                capture_output=True,
                text=True,
                env={"PATH": "/usr/bin:/bin"},
            )
            self.assertEqual(result.returncode, 2)
            self.assertIn("native-only", result.stderr)

    def test_matched_comparison(self):
        # The Hexagon compiler can produce different workers. Neither renderer
        # should get a private copy that differs from the other's.
        worker = "v81/720/libresident_skel.so"
        before = {name: b"standard" for name in preflight.MODULES}
        before.update(
            {worker: b"one", "owner720": b"owner", "v73/zerosr15_opt3.ctx": b"context"}
        )
        after = {**before, worker: b"two", **{k: b"trial" for k in preflight.MODULES}}

        def hashes(values):
            return {k: native.sha(v) for k, v in values.items()}

        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            for side, values in (("a", before), ("b", after)):
                for name, data in values.items():
                    p = root / side / preflight.source_path(name)
                    p.parent.mkdir(parents=True, exist_ok=True)
                    p.write_bytes(data)
            pair = root / "pair"
            files = preflight.matched_files(hashes(before), hashes(after))
            preflight.write_pair(pair, root / "a", root / "b", files)
            self.assertEqual(len(files), 7)
            skel = pair / "shared/workers" / worker
            self.assertEqual(skel.read_bytes(), b"one")
            self.assertEqual((root / "b/workers" / worker).read_bytes(), b"two")
            self.assertEqual(
                (pair / "coast/staging/native/libdroiddeckwayland.so").read_bytes(),
                b"trial",
            )
            with self.assertRaises(FileExistsError):
                preflight.write_pair(pair, root / "a", root / "b", files)
            for data in (b"two", b""):
                skel.write_bytes(data)
                with self.assertRaises(ValueError):
                    preflight.verify_pair(pair, files)
            skel.unlink()
            with self.assertRaises(ValueError):
                preflight.verify_pair(pair, files)
            skel.symlink_to(root / "a/workers" / worker)
            with self.assertRaises(ValueError):
                preflight.verify_pair(pair, files)
            skel.unlink()
            skel.write_bytes(b"one")
            (pair / "stale").write_bytes(b"stale")
            with self.assertRaises(ValueError):
                preflight.verify_pair(pair, files)
        for change in ({"owner720": b"new"}, {"v73/zerosr15_opt3.ctx": b"new"}, before):
            with self.assertRaises(ValueError):
                preflight.matched_files(hashes(before), hashes({**after, **change}))
        for name in ("../owner720", "v73/../owner720", "/v73/720/libresident_skel.so"):
            with self.assertRaises(ValueError):
                preflight.source_path(name)
