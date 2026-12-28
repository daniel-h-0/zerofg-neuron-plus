"""The temporal bench must not hide a failed replay or answer with scores of another run."""
import importlib.util
import json
import math
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

CXX = next((path for name in ("c++", "g++", "clang++") if (path := shutil.which(name))), None)

BENCH = Path(__file__).resolve().parents[2] / "temporal_bench"
W, H, FRAMES = 128, 72, 12


def load_score():
    spec = importlib.util.spec_from_file_location("bench_score", BENCH / "score.py")
    module = importlib.util.module_from_spec(spec)
    with patch.object(sys, "path", [str(BENCH), *sys.path]):
        spec.loader.exec_module(module)
    return module


@unittest.skipIf(os.name == "nt", "POSIX shell scripts")
class Replays(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        for name in ("in.rgba", "labels.txt"):
            for q in ("a_b", "a_b_off"):
                (self.root / "seq" / q).mkdir(parents=True, exist_ok=True)
                (self.root / "seq" / q / name).touch()
        self.scripts = self.root / "bench"
        self.scripts.mkdir()
        for name in ("baselines.sh", "chain.sh", "run_chain.sh", "try.sh"):
            shutil.copy(BENCH / name, self.scripts / name)
            (self.scripts / name).chmod(0o755)
        self.program(self.scripts / "regen.sh", "exit 0")

    @staticmethod
    def program(path, body):
        path.parent.mkdir(exist_ok=True)
        path.write_text("#!/bin/sh\n" + body + "\n")
        path.chmod(0o755)

    def old(self, name):
        path = self.root / "out/a_b" / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"old")
        return path

    def run_script(self, name, *args):
        return subprocess.run(["bash", name, *map(str, args)], cwd=self.scripts, text=True,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT)

    def test_replay_header_tracks_the_selected_image_ledger(self):
        shutil.copy(BENCH / "build_chain.sh", self.scripts)
        for directory in ("compositor", "layer", "waylandcomp/generated",
                          "waylandcomp/src", "shaders"):
            (self.root / directory).mkdir(parents=True)
        old = self.root / "waylandcomp/src/jitter_shm.h"
        old.write_text("stale")
        seq = self.root / "compositor/jitter_sequence.h"
        seq.write_text("JITTER_IMAGE_LIMIT")
        fake = self.root / "compiler"
        self.program(fake, 'for arg in "$@"; do case "$arg" in '
                     '-I*/src) cat "${arg#-I}/jitter_shm.h"; exit $?;; esac; done; exit 7')
        with patch.dict(os.environ, {"CC": str(fake), "ZERO_POST_MOTION": "0"}):
            def run():
                return self.run_script("build_chain.sh", self.root, self.root / "out")
            missing = run()
            self.assertNotEqual(missing.returncode, 0)
            self.assertIn("layer/jitter_shm.h", missing.stdout)
            seq.write_text("legacy")
            self.assertEqual(run().stdout, "stale")
            seq.write_text("JITTER_IMAGE_LIMIT")
            (self.root / "layer/jitter_shm.h").write_text("matching")
            self.assertEqual(run().stdout, "matching")
            self.assertEqual(old.read_text(), "stale")

    def test_baselines(self):
        for body, ok in (("exit 1", False), ('echo new >"$3"', True)):
            for name in ("chain_v6", "chain_pre"):
                self.program(self.root / "bin" / name, body)
            old = self.old("v6.rgba")
            got = self.run_script("baselines.sh", self.root / "bin", self.root / "seq", self.root / "out")
            self.assertEqual(got.returncode == 0, ok, got.stdout)
            self.assertEqual(old.exists(), ok)

    def test_chain(self):
        for body, ok in (("exit 1", False), ('echo new >"$3"', True)):
            self.program(self.root / "made", body)
            self.program(self.scripts / "build_chain.sh", f'mkdir -p "$(dirname "$2")"; cp "{self.root}/made" "$2"')
            old = self.old("arm.rgba")
            got = self.run_script("chain.sh", "tools", self.root, "arm")
            self.assertEqual(got.returncode == 0, ok, got.stdout)
            self.assertEqual(old.exists(), ok)

    def test_try(self):
        for body, ok in (("echo boom; exit 1", False), ('echo new >"$3"', True)):
            self.program(self.root / "bin/proto", body)
            old = self.old("arm.rgba")
            got = self.run_script("try.sh", self.root, "arm")
            self.assertEqual(got.returncode == 0, ok, got.stdout)
            self.assertEqual("FAILED a_b" in got.stdout, not ok)
            self.assertEqual(old.exists(), ok)


@unittest.skipIf(os.name == "nt" or CXX is None, "needs a C++ compiler")
class Scores(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(temp.cleanup)
        cls.root = Path(temp.name)
        subprocess.run([CXX, "-std=c++17", "-O1", BENCH / "score.cpp", "-o", cls.root / "score"], check=True)
        cls.score = load_score()

    def setUp(self):
        self.seq = self.root / self.id().rsplit(".", 1)[1]
        self.seq.mkdir()
        size = W * H
        self.truth(10)
        (self.seq / "id.bin").write_bytes(b"\1" * size * FRAMES)
        (self.seq / "flow.bin").write_bytes(bytes(size * 4 * FRAMES))
        # Each frame is off by its own number.
        self.out = self.seq / "arm.rgba"
        self.out.write_bytes(b"".join(bytes([10 + f]) * size * 4 for f in range(FRAMES)))

    def truth(self, value):
        (self.seq / "truth.rgba").write_bytes(bytes([value]) * W * H * 4 * FRAMES)

    def one(self, first=2):
        a = SimpleNamespace(bin=self.root, seqs=self.root, first=first, size=f"{W}x{H}")
        return self.score.one(a, self.seq.name, self.out)[2]["all"]["err"]

    def test_saved_scores_belong_to_the_options_and_the_truth(self):
        early = self.one()
        saved = self.out.with_suffix(".json")
        stamp = saved.stat().st_mtime_ns
        self.assertEqual(self.one(), early)
        self.assertEqual(saved.stat().st_mtime_ns, stamp)
        self.assertGreater(self.one(first=8), early)
        self.assertEqual(self.one(), early)
        self.truth(0)
        later = saved.stat().st_mtime + 5
        os.utime(self.seq / "truth.rgba", (later, later))
        self.assertGreater(self.one(), early)

    def run_timeline(self, rows=None):
        opts = [self.root / "score", self.seq, self.out, "first=1", f"size={W}x{H}", "frames=1"]
        if rows is not None:
            path = self.seq / "arrival order"
            path.write_text("\n".join(map(str, rows)))
            opts.append(f"timeline={path}")
        return json.loads(subprocess.check_output(opts, stderr=subprocess.PIPE))

    def test_identity_timeline_preserves_per_class_and_frame_metrics(self):
        original = self.run_timeline()
        timed = self.run_timeline(range(FRAMES))
        for region in ("opaque", "all"):
            self.assertAlmostEqual(timed[region].pop("screen"), 1.)
            self.assertEqual(timed[region].pop("tracked"), (W - 3) * (H - 3) * (FRAMES - 1))
        self.assertEqual(timed, original)

    def test_motion_uses_the_picture_and_excludes_non_adjacent_references(self):
        # Index 1 repeats with a different output. The jump from 1 to 3
        # has no usable one-frame flow, but must still count on screen.
        arrivals = [0, 1, 1, 3, 4]
        errors = [0, 2, 6, 12, 10]

        def frames(values):
            return b"".join(bytes([v]) * (4 * W * H) for v in values)

        (self.seq / "truth.rgba").write_bytes(frames(10 * k for k in range(FRAMES)))
        self.out.write_bytes(frames(10 * k + err for k, err in zip(arrivals, errors)))
        result = self.run_timeline(arrivals)
        self.assertEqual(result["frames"], [2, 4, None, 2])
        score = result["all"]
        self.assertAlmostEqual(score["err"], math.sqrt((4+36+144+100) / 4), places=4)
        self.assertAlmostEqual(score["screen"], math.sqrt((4+16+36+4) / 4), places=4)
        self.assertAlmostEqual(score["flick2"], math.sqrt((4+16+4) / 3), places=4)
        self.assertEqual(score["share"], W * H * 4)
        self.assertEqual(score["tracked"], (W - 3) * (H - 3) * 3)

    def test_repeat_does_not_reuse_old_motion_vectors(self):
        # All reference motion vectors point outside. Only repeats have
        # known displacement, exactly zero, even at the end of the clip.
        (self.seq / "flow.bin").write_bytes(bytes([0, 0x70, 0, 0x70]) * W * H * FRAMES)
        result = self.run_timeline([1] * (FRAMES // 2) + [2] * (FRAMES // 2))
        self.assertEqual(result["all"]["tracked"], (W - 3) * (H - 3) * (FRAMES - 2))
        self.assertIsNone(result["frames"][FRAMES // 2 - 1])
        self.assertEqual(result["all"]["flick2"], 1.)

    def test_bad_timeline_and_partial_readbacks(self):
        for rows in ([], [1] * (FRAMES - 1), [1] * (FRAMES + 1), [0, 2, 1] * 4,
                     [-1] * FRAMES, [FRAMES] * FRAMES, ["1.0"] * FRAMES):
            with self.subTest(rows=rows), self.assertRaises(subprocess.CalledProcessError):
                self.run_timeline(rows)
        for filename in ("id.bin", "truth.rgba", "flow.bin", "arm.rgba"):
            path = self.seq / filename
            content = path.read_bytes()
            path.write_bytes(content[:-1])
            with self.subTest(filename=filename), self.assertRaises(subprocess.CalledProcessError):
                self.run_timeline(range(FRAMES))
            path.write_bytes(content)

    def test_nothing_to_score_is_an_error_and_is_not_saved(self):
        for first in (0, FRAMES):
            with self.subTest(first=first), self.assertRaises(subprocess.CalledProcessError):
                self.one(first=first)
        self.assertFalse(self.out.with_suffix(".json").exists())
        self.assertGreater(self.one(), 0)

    def test_surface_support_and_subpixel_transitions(self):
        n = W * H
        # x+0.25 is 75% same patch and 25% a different patch. Columns
        # 40..79 switch to another instance of the same material entirely.
        row = [1 if x % 3 else 2 for x in range(W)]
        raw = b"".join(struct.pack("<I", value + (4 * (f % 2) if 40 <= x < 80 else 0))
                       for f in range(FRAMES) for _ in range(H) for x, value in enumerate(row))
        (self.seq / "instance.u32").write_bytes(raw)
        (self.seq / "coverage.r8").write_bytes(b"".join(
            bytes([0, 64, 128, 0][f % 4] for _ in range(100)) + bytes(n - 100)
            for f in range(FRAMES)))
        (self.seq / "flow.bin").write_bytes(struct.pack("<ee", .25, 0) * n * FRAMES)
        self.out.write_bytes(b"".join(bytes([10 + (x % 3 == 0) * 80]) * 4
                                      for x in range(W)) * H * FRAMES)
        command = [self.root / "score", self.seq, self.out, "first=1", f"size={W}x{H}"]

        def compare(mode):
            return json.loads(subprocess.check_output([*command, "match=" + mode]))
        control, nearest, actual, strict = map(compare, ("class", "nearest", "auto", "strict"))
        self.assertGreater(control["all"]["tracked"], actual["all"]["tracked"])
        self.assertEqual(nearest["all"]["tracked"], actual["all"]["tracked"])
        self.assertLess(strict["all"]["tracked"], actual["all"]["tracked"])
        self.assertGreater(nearest["all"]["flick"], 0)
        self.assertEqual(actual["all"]["flick"], 0)
        visible = actual["visibility"]
        self.assertEqual(visible["match"], "support")
        self.assertGreater(visible["no_support"]["count"], 0)
        self.assertGreater(visible["boundary"]["count"], 0)
        for key in ("entered", "changed", "left"):
            self.assertEqual(visible[key]["count"], 300)
        self.assertEqual(visible["partial"]["count"], 600)
        self.assertEqual(visible["covered"]["count"], 600)

    def test_visibility_cache_and_incomplete_sidecars(self):
        self.one()
        saved = self.out.with_suffix(".json")
        self.assertNotIn("visibility", json.loads(saved.read_text()))
        alpha = self.seq / "coverage.r8"
        instance = self.seq / "instance.u32"
        instance.write_bytes(bytes(W * H * FRAMES * 4))
        with self.assertRaises(subprocess.CalledProcessError):
            self.run_timeline()
        alpha.write_bytes(bytes(W * H * FRAMES - 1))
        with self.assertRaises(subprocess.CalledProcessError):
            self.run_timeline()
        alpha.write_bytes(bytes(W * H * FRAMES))
        self.one()
        cached = json.loads(saved.read_text())
        self.assertEqual(cached["visibility"]["match"], "support")
        cached["visibility"]["match"] = "class"
        saved.write_text(json.dumps(cached))
        self.one()
        self.assertEqual(json.loads(saved.read_text())["visibility"]["match"], "support")
        alpha.unlink()
        with self.assertRaisesRegex(ValueError, "coverage"):
            self.one()
        instance.unlink()
        alpha.symlink_to("missing")
        with self.assertRaisesRegex(ValueError, "instance"):
            self.one()
        alpha.unlink()
        self.one()
        self.assertNotIn("visibility", json.loads(saved.read_text()))


if __name__ == "__main__":
    unittest.main()
