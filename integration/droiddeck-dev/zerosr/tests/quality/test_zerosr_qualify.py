"""The qualification must leave no finished picture behind: its folder lies in memory."""
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

SPATIAL = Path(__file__).resolve().parents[2] / "spatial"


def phase_labels(count, scale=1):
    phases = ((-1, -3), (3, -1), (-3, 1), (1, 3))
    return "".join(f"{i} {i%4} {x*scale/8:.3f} {y*scale/8:.3f}\n"
                   for i in range(count) for x, y in (phases[i%4],))


class PictureTiming(unittest.TestCase):
    @unittest.skipIf(np is None, "needs NumPy")
    def test_window_keeps_original_labels_and_freezes_surrounds(self):
        with patch.object(sys, "path", [str(SPATIAL.parent / "temporal_bench"), *sys.path]):
            import slip

        for i, count in enumerate((102, 937, 7242, 23443, 56744, 57600, 51840, 331520, 234000, 163840,
                                   352000, 523600, 617120, 759600), 1):
            mask = slip.visible(i)
            self.assertEqual(mask.shape, (720, 1280))
            self.assertEqual(mask.sum(), count)
        with self.assertRaises(ValueError):
            slip.visible(0)
        with tempfile.TemporaryDirectory() as path:
            stream = Path(path)
            labels = phase_labels(2)
            (stream / "labels.txt").write_text(labels)
            frames = np.empty((2, 720, 1280, 4), dtype=np.uint8)
            frames[0] = [2, 3, 4, 255]
            frames[1] = [7, 8, 9, 255]
            frames.tofile(stream / "in.rgba")

            def check(chain, temp, shift, grid, at):
                self.assertEqual((shift, grid, at), (0, "any", 1))
                self.assertEqual((temp / "labels.txt").read_text(), labels)
                shown = np.fromfile(temp / "in.rgba", "u1").reshape(frames.shape)
                np.testing.assert_array_equal(shown[:, 350, 20], frames[:, 350, 20])
                expected = frames[0, 0, 0] if window == 8 else [10, 10, 10, 255]
                np.testing.assert_array_equal(shown[1, 0, 500], expected)
                return [3, 0], 1

            with patch.object(slip, "run", check):
                for window in (8, 9):
                    self.assertEqual(slip.window_errors("chain", stream, "any", window), ([], [True, False]))
            self.assertEqual((stream / "in.rgba").read_bytes(), frames.tobytes())
            frames[0].tofile(stream / "in.rgba")
            with self.assertRaises(ValueError):
                slip.window_errors("chain", stream, "any", 9)

    @unittest.skipIf(np is None, "needs NumPy")
    def test_window_distinguishes_a_false_correction_from_a_late_recovery(self):
        with patch.object(sys, "path", [str(SPATIAL.parent / "temporal_bench"), *sys.path]):
            import slip

        with tempfile.TemporaryDirectory() as path:
            stream = Path(path)
            (stream / "labels.txt").write_text(phase_labels(6))
            frames = np.empty((6, 720, 1280, 4), dtype=np.uint8)
            for i, frame in enumerate(frames):
                frame[:] = [i, i + 1, i + 2, 255]
            frames.tofile(stream / "in.rgba")

            def replay(chain, temp, shift, grid, at):
                self.assertEqual((shift, grid, at), (lead, "full", 3))
                shown = np.fromfile(temp / "in.rgba", "u1").reshape(frames.shape)
                np.testing.assert_array_equal(shown[:, 256, 600], frames[:, 256, 600])
                expected = [10, 10, 10, 255] if window == 13 else frames[0, 719, 0]
                np.testing.assert_array_equal(shown[-1, 719, 0], expected)
                # The first vote is at row one. At row three the label advances.
                return [0, 1, 0, (-shift) % 4, (-shift) % 4], 2

            with patch.object(slip, "run", replay):
                for window, lead in ((11, 1), (12, 2), (13, 3), (14, 1)):
                    before, after = slip.window_errors("chain", stream, "full", window, lead, 3)
                    self.assertEqual(before, [False, True])
                    self.assertEqual(after, [True, False, False])
                with self.assertRaises(ValueError):
                    slip.window_errors("chain", stream, "full", 14, 2, 6)

    def test_partial_screen_report_keeps_before_and_after_denominators(self):
        with patch.object(sys, "path", [str(SPATIAL.parent / "temporal_bench"), *sys.path]):
            import slip

        with tempfile.TemporaryDirectory() as path:
            argv = ["slip.py", "--grid", "any", "--window", "11", "--window-lead", "2", "--at", "10",
                    path, "test", "--", "example"]
            out = StringIO()
            with patch.object(sys, "argv", argv), redirect_stdout(out), patch.object(
                slip, "window_errors", return_value=([False, True], [True] + [False] * 5 + [True])
            ) as mock:
                slip.main()
            root = Path(path).resolve()
            mock.assert_called_once_with(root / "bin/test", root / "example", "any", 11, 2, 10)
            self.assertEqual(out.getvalue().splitlines()[-1].split(), "TOTAL test 7 2 1 1 2 1".split())
            for flags in ("--window-lead 1", "--window 8 --drop 3", "--window 8 --at 3",
                          "--window 12 --initial", "--pictures hold --window 9"):
                invalid = ["slip.py", *flags.split(), path, "test"]
                with patch.object(sys, "argv", invalid), redirect_stderr(StringIO()), self.assertRaises(SystemExit):
                    slip.main()

    def test_unannounced_picture_events(self):
        with patch.object(sys, "path", [str(SPATIAL.parent / "temporal_bench"), *sys.path]):
            import slip

        for event, indices in {
            "repeat": [3, 4, 5, 6],
            "double": [3, 3, 4, 5],
            "skip": [5, 6, 7],
            "skip2": [6, 7],
            "hold": [3, 5, 6, 7],
        }.items():
            self.assertEqual(slip.picture_rows(8, 4, event), [0, 1, 2, 3, *indices])
        self.assertEqual(slip.picture_rows(11, 4, "catch")[4:], [3, 4, 5, 6, 7, 8, 10])
        queue = slip.picture_rows(20, 4, "queue")
        self.assertEqual([i - j for i, j in enumerate(queue)], [0]*4 + [1]*5 + [2]*5 + [1]*3 + [0]*3)
        for event in slip.PICTURES:
            last = slip.last_event_row(4, event)
            with self.assertRaises(ValueError):
                slip.picture_rows(last, 4, event)
            self.assertTrue(slip.picture_rows(last + 1, 4, event))

    def test_known_picture_phase_with_nonzero_gapped_ledger(self):
        with patch.object(sys, "path", [str(SPATIAL.parent / "temporal_bench"), *sys.path]):
            import slip

        labels = phase_labels(16).splitlines()
        rows = [*labels[2:7], *labels[8:]]
        ledger = "\n".join(rows) + "\n"

        def replay(chain, folder, slip_amount, *, grid, at):
            self.assertEqual((grid, at, slip_amount), ("any", 5, 0))
            self.assertEqual((folder / "labels.txt").read_text(), ledger)
            self.assertEqual((folder / "in.rgba").read_bytes(), bytes([0, 1, 2, 3, 4, *range(4, 12)]))
            # At row 5 the picture is from ledger 6, but the submitted
            # label is 8. An index difference would predict 3 instead of 2.
            return [0, 0, 2, 3, 3, 3, 3, 3, 3, 0], 2

        with tempfile.TemporaryDirectory() as work, patch.object(slip, "FRAME_BYTES", 1), \
                patch.object(slip, "run", replay):
            root = Path(work)
            (root / "labels.txt").write_text(ledger)
            source = root / "in.rgba"
            source.write_bytes(bytes(range(13)))
            wrong = slip.picture_errors(root / "chain", root, "any", 5, "repeat")
            self.assertEqual(wrong, [False] * 7 + [True])
            self.assertEqual(source.read_bytes(), bytes(range(13)))
            source.write_bytes(b"")
            with self.assertRaises(ValueError):
                slip.picture_errors(root / "chain", root, "any", 5, "repeat")


@unittest.skipIf(np is None, "needs NumPy")
class QualifyScratch(unittest.TestCase):
    def test_deliberate_slip_keeps_the_index_of_the_first_changed_picture(self):
        with patch.object(sys, "path", [str(SPATIAL.parent/"temporal_bench"), *sys.path]):
            import slip
        trace = [f"{i} {i%4} 0 {max(i-6, 0)} 2000" for i in range(24)]
        rows = [row if i < 7 else row + (" 0 0 0.7" if i < 18 else " 0 3 0.9")
                for i, row in enumerate(trace)]
        rows[8] = trace[8] + " 3 1 0.7"
        rows[21] = trace[21] + " 3 0 0.9"
        votes, where = slip.rotations("\n".join(rows), 24)
        self.assertEqual(votes[:where], [0]*11)
        self.assertEqual(votes[where:], [3]*6)
        for bad in (rows[:-1], trace[:18] + rows[18:], rows[:17] + [trace[17]] + rows[18:]):
            with self.assertRaises(ValueError):
                slip.rotations("\n".join(bad), 24)
        with self.assertRaises(ValueError):
            slip.rotations("\n".join(rows[:18]), 18)

    def test_initial_label_error_counts_every_vote(self):
        with patch.object(sys, "path", [str(SPATIAL.parent/"temporal_bench"), *sys.path]):
            import slip
        trace = [f"{i+1} {(i+1)%4} 0 {max(i-6, 0)} 2000" for i in range(24)]
        rows = [row if i < 7 else row + (" 0 3 0.9" if i < 16 else " 3 0 0.9")
                for i, row in enumerate(trace)]
        with tempfile.TemporaryDirectory() as work, patch.object(slip.subprocess, "run") as run:
            root = Path(work)
            (root/"labels.txt").write_text(phase_labels(24))
            run.return_value = SimpleNamespace(returncode=0, stdout="\n".join(rows), stderr="")
            self.assertEqual(slip.run(root/"chain", root, 1, initial=True), ([3]*17, 0))
            self.assertIn("lead=1", run.call_args.args[0])
            with self.assertRaisesRegex(ValueError, "order"):
                slip.run(root/"chain", root, 1)  # lead from startup is not a slip at row 18
            current = [f"{i} {i%4} " + row.split(" ", 2)[2] for i, row in enumerate(rows)]
            run.return_value.stdout = "\n".join(current[:18] + rows[18:])
            self.assertEqual(slip.run(root/"chain", root, 1), ([3]*17, 11))
            self.assertIn("slip=18:1", run.call_args.args[0])
            run.return_value.stdout = "\n".join(current[:12] + rows[12:])
            self.assertEqual(slip.run(root/"chain", root, 1, at=12), ([3]*17, 5))
            self.assertIn("slip=12:1", run.call_args.args[0])

    def test_drop_interval_uses_original_frame_ids(self):
        with patch.object(sys, "path", [str(SPATIAL.parent/"temporal_bench"), *sys.path]):
            import slip
        with tempfile.TemporaryDirectory() as work, patch.object(slip.subprocess, "run") as run:
            root = Path(work)
            (root/"labels.txt").write_text("\n".join(phase_labels(31).splitlines()[2:]))
            frames = [i for i in range(2, 31) if i % 7]
            rows = [f"{i} {i%4} 0 0 1000" + (" 1 3 0.9" if j >= 7 else "") for j, i in enumerate(frames)]
            log = f"Grid dispatches or matched responses: {len(rows)}"
            run.return_value = SimpleNamespace(returncode=0, stdout="\n".join(rows), stderr=log)
            self.assertEqual(slip.run(root/"chain", root, 0, grid="any", drop=7), ([0]*18, 0))
            self.assertIn("drop=7", run.call_args.args[0])
            rows[5] = rows[4]
            run.return_value.stdout = "\n".join(rows)
            with self.assertRaisesRegex(ValueError, "order"):
                slip.run(root/"chain", root, 0, grid="any", drop=7)

    def test_phase_slip_during_the_scoring_interval_invalidates_a_locked_run(self):
        with patch.object(sys, "path", [str(SPATIAL), *sys.path]):
            import qualify
        labels = "".join(f"{i} {i%4} 0 0\n" for i in range(24))
        rows = [f"{i} {i%4} 0 {i} 2000" for i in range(24)]
        qualify.check_order(labels, "\n".join(rows), False)
        trace = [r + " 1 3 0.9" if i >= 13 else r for i, r in enumerate(rows)]
        qualify.check_order(labels, "\n".join(trace), True)
        for i in (13, 23):
            for bad in (rows[i], rows[i] + " 1 2 0.9", rows[i] + " 1 1 0.9"):
                with self.assertRaisesRegex(ValueError, f"rotation at frame {i}"):
                    qualify.check_order(labels, "\n".join(trace[:i] + [bad] + trace[i+1:]), True)
        with self.assertRaisesRegex(ValueError, "source order"):
            qualify.check_order(labels, "\n".join(trace[::-1]), True)

    def test_long_clips_have_distinct_seeds_and_cover_extreme_sizes(self):
        with patch.object(sys, "path", [str(SPATIAL), *sys.path]):
            import qualify
        cases, frames = qualify.fixed_set(SimpleNamespace(motion_set=False, stress_set=True))
        self.assertEqual((len(cases), frames), (24, 48))
        self.assertEqual({seed for seed, _, _ in cases.values()}, {31023 + 47*i for i in range(24)})
        sizes = [qualify.shape(size) for _, size, _ in cases.values()]
        self.assertTrue({(1920, 1079), (1919, 1080), (479, 269), (1280, 720), (960, 540)} <= set(sizes))
        for subset in ("rest", "stopgo", "cut"):
            self.assertGreaterEqual(sum(k.endswith("_"+subset) for k in cases), 3)

    def test_motion_set_matches_capture_and_reference_time(self):
        with patch.object(sys, "path", [str(SPATIAL), *sys.path]):
            import qualify
        self.assertEqual(len(qualify.MOTION), 16)
        self.assertEqual({m[0] for m in qualify.MOTION.values()}, {19370 + 53*i for i in range(16)})
        sizes = [qualify.shape(size) for _, size, _ in qualify.MOTION.values()]
        self.assertTrue(any(w == 1920 for w, _ in sizes))
        self.assertTrue(any(h == 1080 for _, h in sizes))
        inputs = []

        def draw(cmd, folder):
            if "-c" not in cmd:
                inputs.append(cmd)
                if "pattern=rgss" in cmd:
                    (folder/"labels.txt").write_text(phase_labels(32))
                for name, stride in (("truth.rgba", 4), ("flow.bin", 4), ("id.bin", 1)):
                    with (folder / name).open("wb") as f:
                        f.truncate(32 * qualify.OUTPUT * stride)

        args = SimpleNamespace(render="render", motion_set=True, seeds={"forest_pan": 19688},
                               sizes=[], accumulator=True, coverage=False)
        with patch.object(qualify, "run", draw), patch.object(qualify, "measure", return_value={}) as score:
            data = qualify.sequence(args, "forest_pan")
        self.assertEqual(list(data), ["1278x718-rgss"])
        self.assertEqual(len(inputs), 2)
        for call in inputs:
            self.assertEqual(call[5], "32")
            self.assertIn("seed=19688", call)
            self.assertIn("fps=240", call)
        self.assertIn("pattern=off", inputs[0])
        self.assertIn("pattern=rgss", inputs[1])
        self.assertEqual(score.call_args.kwargs["frames"], 32)

    def test_coverage_at_the_same_phase_as_direct_rendering(self):
        with patch.object(sys, "path", [str(SPATIAL), *sys.path]):
            import qualify
        args = SimpleNamespace(render="render", seeds={"town_turn": 7})
        # Includes an incomplete four-frame cycle. Mean RGBA must use a
        # wide accumulator, round half up, and retain the last frame.
        tile = np.array([[255, 255, 7, 8], [255, 253, 9, 9]], dtype="u1")
        raster = np.stack([tile] * 4, axis=-1)
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            src, ledger = folder/"in.rgba", folder/"labels.txt"

            def render(cmd, here):
                self.assertEqual(folder, here)
                self.assertIn("pattern=rgss2", cmd)
                self.assertIn("in=4x2", cmd)
                ledger.write_text(phase_labels(5, 2))
                np.stack([raster] * 4 + [raster * 0]).tofile(src)

            with patch.object(qualify, "run", render):
                qualify.render(args, "town_turn", (4, 2), folder, aa=True, jitter=True, frames=5)
            self.assertEqual(ledger.read_text(), phase_labels(5))
            self.assertEqual(src.read_bytes(), (bytes([255]*4 + [8]*4))*4 + bytes(8))
            for wrong in (phase_labels(5), phase_labels(4, 2)):
                ledger.write_text(wrong)
                with patch.object(qualify, "run"), self.assertRaisesRegex(ValueError, "offset"):
                    qualify.render(args, "town_turn", (4, 2), folder, aa=True, jitter=True, frames=5)

    def test_measure_removes_its_pictures_and_keeps_the_scores(self):
        with patch.object(sys, "path", [str(SPATIAL), *sys.path]):
            import qualify
        w, h, frames = 8, 4, qualify.FRAMES
        rows = "".join(f"{i} 0 0 0\n" for i in range(frames))
        ran = []

        def chain(cmd, folder):
            if cmd[0] == "score":
                self.assertTrue(cmd[2].exists())
                return SimpleNamespace(stdout=json.dumps({"all": {"share": qualify.OUTPUT * (frames - 14), "err": len(ran)}}))
            ran.append(cmd)
            with cmd[3].open("wb") as f:
                f.truncate(frames * qualify.OUTPUT * 4)  # sparse
            grids = 0 if "grid=off" in cmd or any(str(x).startswith("stock=") for x in cmd) else frames
            return SimpleNamespace(stdout=rows, stderr=f"Grid dispatches or matched responses: {grids}\n"
                                                       f"Replayed {frames} aligned knot frames.")

        def reference(cmd, stdin, stdout, check):
            stdout.write(bytes(frames * w * h * 4))

        args = SimpleNamespace(gpu=10, npu=0, previous=None, curves=False, npu_curves=False, accumulator=False, reference="ref", chain="chain", score="score")
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            (folder / "in.rgba").write_bytes(bytes(frames * w * h * 4))
            (folder / "labels.txt").write_text(rows)
            # measure() checks the full reference before calling the scorer.
            # These are sparse inputs. Only generated pictures should be removed.
            reference_planes = {"truth.rgba": 4, "flow.bin": 4, "id.bin": 1}
            for name, stride in reference_planes.items():
                with (folder / name).open("wb") as plane:
                    plane.truncate(frames * qualify.OUTPUT * stride)
            with patch.object(qualify, "run", chain), \
                    patch.object(qualify.subprocess, "run", reference):
                scores = qualify.measure(args, folder, w, h)
                args.reference = None
                qualify.measure(args, folder, w, h)  # without gray and knots
            self.assertEqual({f.name for f in folder.iterdir()}, {"in.rgba", "labels.txt", *reference_planes})
        self.assertLessEqual({"plain", "gpu", "npu"}, set(scores))
        self.assertEqual([s["all"]["err"] for s in scores.values()], list(range(1, len(scores) + 1)))


if __name__ == "__main__":
    unittest.main()
