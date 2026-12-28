"""Keep GPU tables, HTP packets and the shared sampling conventions in sync."""
import hashlib
import importlib.util
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

ROOT = Path(__file__).resolve().parents[2]


def module(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / "spatial" / f"{name}.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


class Cadence(unittest.TestCase):
    @unittest.skipUnless(np is not None, "motion replay needs NumPy")
    def test_variable_bursts_have_exact_frame_and_phase_counts(self):
        with patch.dict(sys.modules), patch.object(sys, "path", [str(ROOT / "spatial"), *sys.path]):
            cycle = module("resize_cycle")
        with tempfile.TemporaryDirectory() as tmp:
            cycle.write_labels(Path(tmp))
            for hz in (30, 60, 120):
                for hold in range(1, 8):
                    suffix = f"x{hold}" if hold > 1 else ""
                    data = np.loadtxt(Path(tmp) / f"labels{hz}{suffix}")
                    self.assertEqual(data.shape, (38*hz//5, 4))
                    np.testing.assert_array_equal(data[:, 0], np.arange(len(data)))
                    np.testing.assert_array_equal(data[:, 2:], np.tile(cycle.RGSS, (len(data)//4, 1)))
                    for start in (2*hz, 24*hz//5):
                        block = data[start-1:start+4*hz//5+1, 1]
                        changes = np.flatnonzero(np.diff(block))
                        # A five- or seven-frame stay can end in a partial interval.
                        expected = [*range(0, 4*hz//5, hold), 4*hz//5]
                        np.testing.assert_array_equal(changes, expected)
            with self.assertRaises(ValueError):
                cycle.settling.schedule(30, 8)

    @unittest.skipUnless(np is not None, "motion replay needs NumPy")
    def test_size_slot_and_phase_are_independent(self):
        with patch.dict(sys.modules), patch.object(sys, "path", [str(ROOT / "spatial"), *sys.path]):
            cycle = module("resize_cycle")
        out, log = [], []
        locks = 0
        slots = [slot for group in cycle.settling.schedule(60) for slot in group]
        for i, slot in enumerate(slots):
            w, h = cycle.settling.SIZES["near"][slot]
            # Hold eight frames at each new size. A rotation of three
            # in the shader here cancels the CPU's one-step correction.
            use = i >= 8 and len(set(slots[i-8:i+1])) == 1
            locks += int(use)
            out.append(f"{i} {i%4} 1 {locks} 3500" + (" 1 3 12.05" if use else ""))
            log.extend([f"input {i} {i*17000}", f"record {i} {w} {h} 430",
                        f"rate {i} 615000000 {locks} {i+1}", f"complete {i} {i*17000+4400}"])
        stdout, stderr = "\n".join(out), "\n".join(log)
        result = cycle.score(stdout, stderr, "near", 60, npu=False)
        self.assertEqual([p["locked"] for p in result["phases"]], [112, 0, 112, 0, 112])
        self.assertEqual([p["hits"] for p in result["phases"]], [120, 48, 120, 48, 120])
        for old, new in (("3500 1 3", "3500 1 2"), ("3500 1 3 12.05", "3500"),
                         ("120 0 1 112", "120 2 1 112"), ("8 0 1 1", "8 0 1 2")):
            self.assertIn(old, stdout)
            with self.subTest(old=old), self.assertRaises(ValueError):
                cycle.score(stdout.replace(old, new, 1), stderr, "near", 60, npu=False)
        for old, new in (("record 120 1281", "record 120 1280"),
                         ("rate 9 615000000 2 10", "rate 9 615000000 2 9")):
            self.assertIn(old, stderr)
            with self.subTest(old=old), self.assertRaises(ValueError):
                cycle.score(stdout, stderr.replace(old, new), "near", 60, npu=False)

    def test_npu_recovery_after_resizing(self):
        with patch.dict(sys.modules, {"cadence": module("cadence")}):
            settling = module("settling")
        out, log = [], []
        labels = sum(settling.schedule(60), [])
        draws = 0
        for i, index in enumerate(labels):
            w, h = settling.SIZES["near"][index]
            source = i+11
            hit = i in (40, 208, 376)
            packet = source-1 if hit else 0
            draws += hit
            if i in (0, 168, 336):
                log.append(f"serial-open {1+i//168} {w} {h} {i*17000+120000}")
            out.append(f"{i} {index} 0 0 700")
            log.extend([f"input {i} {i*17000}", f"record {i} {w} {h} 100",
                        f"rate {i} 615000000 0 {draws}", f"complete {i} {i*17000+2000}",
                        f"answer {i} {packet} 0 0 {source} {packet}"])
        log.append("reaped 3 status 0")
        stdout, stderr = "\n".join(out), "\n".join(log)
        menu = []
        for line in log:
            if line.startswith(("input ", "record ", "complete ")):
                menu.append(line)
            if line.startswith("rate "):
                menu.append(line.rsplit(" ", 1)[0]+" 0")
        for setting in (0, 10):
            menu_log = f"scaling=ZeroSR {setting}%\n" + "\n".join(menu)
            settling.score(stdout, menu_log, "near", 60, npu=False, gpu=setting)
            with self.assertRaises(ValueError):
                settling.score(stdout, menu_log, "near", 60, npu=False, gpu=10-setting)
        result = settling.score(stdout, stderr, "near", 60)
        self.assertEqual([v["hits"] for v in result["phases"]], [1, 0, 1, 0, 1])
        for old, new in (("answer 208 218", "answer 208 216"),
                         ("serial-open 2 1279", "serial-open 2 1280"),
                         ("reaped 3", "reaped 2"), ("record 120 1281", "record 120 1280")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                settling.score(stdout, stderr.replace(old, new), "near", 60)

    def test_response_coverage_uses_displayed_input(self):
        cadence = module("cadence")
        out = "".join(f"{i} 0 0 0 {500+10*i}\n" for i in range(5))
        log = "reaped 1 status 0\n"
        for i, count in enumerate([0, 0, 1, 1, 2]):
            log += (f"input {i} {10000*i}\nrate {i} 400000000 0 {count}\n"
                    f"complete {i} {10000*i+1500}\n"
                    f"answer {i} {[0,0,8,8,10][i]} {count} 1234 {7+i} {max(7,6+i)}\n")
        result = cadence.score(out, log, "npu", 5, 0)
        self.assertEqual((result["hits"], result["first_hit_us"], result["missing"]), (2, 20000, [3]))
        self.assertEqual(result["corrected_gpu_us"]["median"], 530)
        self.assertEqual(result["interval_us"]["median"], 10000)
        self.assertEqual(result["busy_us"]["median"], 1500)
        for change in [("answer 2 8", "answer 2 7"), (" 9 8\n", " 9 7\n"),
                       ("input 4 ", "input 3 "), ("input 2 ", "input 7 "),
                       ("status 0", "status 1"), ("complete 4 41500", "complete 4 39500")]:
            with self.assertRaises(ValueError):
                cadence.score(out, log.replace(*change), "npu", 5, 0)
        with self.assertRaises(ValueError):
            cadence.score(out, log, "gpu", 5, 0)

    def test_compositor_and_menu_counters_differ(self):
        cadence = module("cadence")
        out = "".join(f"{i} 0 0 0 {800+i}\n" for i in range(4))
        for route in ("scaler", "gpu"):
            trace = "".join(f"input {i} {10000*i}\nrate {i} 0 0 {i+1 if route=='gpu' else 0}\n"
                            f"complete {i} {10000*i+2155}\n" for i in range(4))
            self.assertEqual(cadence.score(out, trace, route, 4, 1)["gpu_us"]["median"], 802)
            for wrong in {"scaler", "gpu", "npu"} - {route}:
                with self.assertRaises(ValueError):
                    cadence.score(out, trace, wrong, 4, 1)
            with self.assertRaises(ValueError):
                cadence.score(out, trace, route, 5, 1)

    def test_cycle_matches_every_recording(self):
        cadence = module("cadence")
        out = "".join(f"{i} 0 -1 0 1020\n" for i in range(4))
        sizes = "1280x720,1279x720"
        trace = "".join(f"input {i} {9000*i}\nrecord {i} {1280-i%2} 720 {170-i}\n"
                        f"rate {i} 0 0 0\ncomplete {i} {9000*i+2600}\n" for i in range(4))
        report = cadence.score(out, trace, "scaler", 4, 1, sizes)
        self.assertEqual(report["record_us"], {"median": 168, "p95": 169, "maximum": 169})
        for cycle in (None, "", "1280x720", sizes+",", "0x2", "1x-2", "1x2,"*16+"1x2"):
            with self.subTest(cycle=cycle), self.assertRaises(ValueError):
                cadence.score(out, trace, "scaler", 4, 1, cycle)
        for old, new in (("record 2", "record 3"), ("1279 720", "1280 720"), ("720 167", "720 9999")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                cadence.score(out, trace.replace(old, new), "scaler", 4, 1, sizes)


@unittest.skipIf(np is None, "requires NumPy")
class Model(unittest.TestCase):
    def test_geometry_checks_the_displayed_source(self):
        with patch.dict(sys.modules, {"cadence": module("cadence")}):
            geometry = module("geometry")
        self.assertEqual(len(set(geometry.SIZES)), 16)
        out = "".join(f"{i} 0 0 0 700\n" for i in range(20))
        rows = "".join(f"rate {i} 615000000 0 0\n" for i in range(20))
        geometry.check_route("gpu", out, "scaling=ZeroSR 0%\n"+rows)
        geometry.check_route("gpu", out, "scaling=ZeroSR 10%\n"+rows, gpu=10)
        with self.assertRaises(ValueError):
            geometry.check_route("gpu", out, "scaling=ZeroSR 10%\n"+rows)
        err = "grid=npu-knots sharp=0.00 imported packet=1\n"
        for i in range(20):
            err += f"rate {i} 615000000 0 {max(0, i-1)}\n"
            err += f"answer {i} {i+6 if i >= 2 else 0} 2 123 {i+7} {i+6}\n"
        err += "reaped 1 status 0\n"
        geometry.check_route("npu", out, err)
        for bad in (err.replace("packet=1", "packet=0"), err.replace("answer 18 24", "answer 18 23"),
                    err.replace("rate 19 615000000 0 18", "rate 19 615000000 0 17"),
                    err.replace("reaped 1 status 0", ""), err.replace("sharp=0.00", "sharp=0.20")):
            with self.assertRaises(ValueError):
                geometry.check_route("npu", out, bad)
        with self.assertRaises(ValueError):
            geometry.check_route("gpu", out, err)
        with self.assertRaises(ValueError):
            geometry.check_route("npu", out.replace("17 0 0 0", "17 1 0 0"), err)

    def test_geometry_errors_use_signed_rgb(self):
        with patch.dict(sys.modules, {"cadence": module("cadence")}):
            geometry = module("geometry")
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp)
            target = geometry.pattern(130, 130)
            self.assertEqual(target.shape, (130, 130, 4))
            geometry.pattern(64, 65).tofile(path/"in")
            target.tofile(path/"gpu")
            target.tofile(path/"base")
            target[0, 0, :3] = [0, 255, 117]
            target.tofile(path/"actual")
            row = geometry.measure(path/"actual", path, "gpu", (64, 65, 130, 130))
            self.assertEqual([row["p99"], row["peak"], row["flat_max"]], [0, 172, 172])
            self.assertAlmostEqual(row["rgb_rms"], ((37**2+172**2)/(3*130**2))**.5, places=5)
            target[0, 0, 3] = 0
            target.tofile(path/"actual")
            with self.assertRaises(ValueError):
                geometry.measure(path/"actual", path, "gpu", (64, 65, 130, 130))

    def test_adjacent_sizes_compare_consecutive_outputs(self):
        neighbors = module("neighbors")
        self.assertEqual(neighbors.window(4, False), slice(0, 4))
        self.assertEqual(neighbors.window(18, True), slice(14, 18))
        for frames, jitter in ((0, False), (0, True), (14, True), (17, True)):
            with self.assertRaises(ValueError):
                neighbors.window(frames, jitter)
        track = [{"gpu": np.full((3, 5), level, "u1")} for level in (0, 1, 255, 1, 0)]
        self.assertEqual(neighbors.track(track)["gpu"], [[1., 1], [254., 254], [254., 254], [1., 1]])
        ramp = np.arange(100, dtype="u1")
        rms, p99 = neighbors.changes(ramp, np.zeros_like(ramp))
        self.assertEqual(p99, 98)
        self.assertAlmostEqual(rms, (sum(i*i for i in range(100))/100)**.5, places=4)
        for bad in (track[:-1], [*track[:-1], {}], [*track[:-1], {"gpu": ramp}]):
            with self.assertRaises(ValueError):
                neighbors.track(bad)

    def test_packing_and_dc(self):
        export = module("export")
        model = export.read()
        original = np.array(re.findall(r"(-?\d\.\d+e[+-]\d+)f", export.HEADER.read_text()), "f4")
        table = export.table(model)
        np.testing.assert_allclose(table.ravel(), original, rtol=2e-6, atol=2e-7)
        self.assertEqual(table.shape, (6, 1940))
        self.assertFalse(model["last"][0, 0].any())
        np.testing.assert_allclose(model["w.0"].sum((2,3,4)), 0, atol=8e-7)
        with self.assertRaises(ValueError):
            export.table(dict(model, shape="4x32,1x8,c9"))
        model["last"][0, 0, 0] = .01
        with self.assertRaises(ValueError):
            export.table(model)

    def test_shared_range(self):
        # Both decoders use the GPU table, including when the GPU net never runs.
        export = module("export")
        text = (ROOT/"npu_sr/knot_model.h").read_text()
        value = re.search(r"constexpr float range = ([0-9.]+)f", text)[1]
        np.testing.assert_equal(export.read()["shape"], "4x44,1x16,1x16,b4")
        self.assertEqual(np.float32(value), export.RANGE)
        htp = module("htp")
        with self.assertRaises(ValueError):
            htp.header(export.read())

    def test_gpu_reference_and_wide_tables(self):
        export = module("export")
        rng = np.random.default_rng(24141)
        for shape, widths, count in (("4x32,1x8,b4", (32, 8), 844),
                                     ("4x48,1x16,1x16,b4", (48, 16, 16), 1940),
                                     ("4x44,1x16,1x16,b4", (44, 16, 16), 1940)):
            with self.subTest(shape=shape), tempfile.TemporaryDirectory() as folder:
                def values(*dims):
                    return rng.uniform(-.1, .1, size=dims).astype("f4")

                rows = 6 if widths[0] == 44 else 4
                model = {"shape": shape, "last": values(rows, 4, widths[-1])}
                if rows == 6:
                    model["rim"] = values(rows, 44, 4)
                model["last"][0, 0] = 0
                for i, width in enumerate(widths):
                    model[f"slope.{i}"] = values(width)
                    model[f"w.{i}"] = values(rows, width, widths[i-1], 1, 1) if i else values(rows, width, 1, 4, 4)
                table = export.table(model)
                self.assertEqual(table.shape, (rows, count))
                self.assertLessEqual(table[0].nbytes, 16384)
                if len(widths) == 3:
                    # A matrix column maps one input channel onto four adjacent outputs.
                    # Check the shader's offsets independently of read().
                    for layer, start, src in ((2, 84, 7), (1, 356 + widths[0], 19)):
                        offset = start + (src // 4) * 64 + 2 * 16 + (src % 4) * 4
                        column = table[:, offset:offset+4]
                        np.testing.assert_array_equal(column, model[f"w.{layer}"][:, 8:12, src, 0, 0])
                if rows == 6:
                    # Check one full group at offset 1104 + 2*19*4. The
                    # reference sample at row 1, column 1 drops out.
                    coeff = table[:, 1104:].reshape(6, 11, 19, 4)[:, 2]
                    rim = model["rim"][:, 8:12]
                    np.testing.assert_array_equal(coeff[:, 15:], rim.transpose(0, 2, 1))
                    w = model["w.0"][:, 8:12].reshape(6, 4, 16)
                    centered = w - (w.sum(-1) + rim.sum(-1))[..., None] / 16
                    np.testing.assert_allclose(coeff[:, :15], np.delete(centered, 5, 2).transpose(0, 2, 1), atol=2e-8)
                    with self.assertRaises(ValueError):
                        export.table(dict(model, rim=rim))
                path = Path(folder) / "weights.h"
                path.write_text(export.header(table))
                actual = export.read(path)
                self.assertEqual(actual.pop("shape"), model.pop("shape"))
                model["w.0"] -= model["w.0"].mean((2, 3, 4), keepdims=True)
                for key, expected in model.items():
                    np.testing.assert_allclose(actual[key], expected, atol=1e-7)
                with self.assertRaises(ValueError):
                    export.table(dict(model, shape=shape, **{"w.1": model["w.1"].swapaxes(1, 2)}))

    def test_htp_dimensions_and_unity(self):
        htp = module("htp")
        data = {"last": np.zeros((4, 4, 16))}
        for i in range(3):
            data[f"w.{i}"] = np.zeros((4, 16, 16 if i else 1, 3, 3))
            data[f"slope.{i}"] = np.ones(16)
        for layers in (2, 3):
            data["shape"] = "3x16," * layers + "b4"
            text = htp.header(data)
            self.assertIn(f"KNOT_DEPTH = {layers}", text)
            self.assertEqual(text.count("static const float kKnotW"), layers)
            self.assertIn("kKnotHead[4][16][4]", text)
        with self.assertRaises(ValueError):
            htp.header({**data, "w.2": data["w.0"]})
        with self.assertRaises(ValueError):
            htp.header({**data, "slope.0": np.full(16, np.nan)})
        data["last"][0, 0, 1] = 0.1
        with self.assertRaises(ValueError):
            htp.header(data)

    def test_lettering_and_wire_coverage(self):
        edges = module("edges")
        raw = edges.picture(319, 192, 1)
        np.testing.assert_array_equal(np.unique(raw), [edges.LOW, edges.HIGH])
        aa = edges.picture(319, 192, 4)
        self.assertTrue(np.any((aa > edges.LOW) & (aa < edges.HIGH)))
        target = edges.picture(*edges.OUTPUT, 2)
        for row in edges.measure(target, target).values():
            self.assertEqual(row, [0., 0., 0.])
        probe = target.copy()
        probe[10, 10] = edges.LOW-7
        probe[100, 10] = edges.HIGH+4
        probe[216, 10] = 255  # excluded transition between bands
        scores = edges.measure(probe, target)
        self.assertEqual([row[1] for row in scores.values()], [7, 4, 0, 0])

    def test_replay_still_footprints(self):
        transfer = module("transfer")
        step = np.zeros((7, 5, 4), "u1")
        step[:, 0, 0] = 100
        step[:, 4, 1] = 200
        step[..., 3] = 255
        # The width 2.5 footprints average 1/2.5 of each edge.
        area = transfer.reduce_image(step, 2, 7, True)
        self.assertEqual(area[0].tolist(), [[40, 0, 0, 255], [0, 80, 0, 255]])
        point = transfer.reduce_image(step, 2, 7, False)
        self.assertEqual(point[0].tolist(), [[25, 0, 0, 255], [0, 50, 0, 255]])
        for mode in [False, True]:
            np.testing.assert_array_equal(transfer.reduce_image(step, 5, 7, mode), step)
        with self.assertRaises(ValueError):
            transfer.reduce_image(step, 6, 7, False)
        with tempfile.TemporaryDirectory() as d:
            path = Path(d)/"in.rgba"
            seq = np.stack([step//i for i in range(1, 7)])
            seq.tofile(path)
            chosen = transfer.select(path, 5, 7)
            np.testing.assert_array_equal(chosen, seq[[0, 3, 5]])
            self.assertEqual(transfer.scores(chosen, chosen), [0., 0., 0., 1.])
            path.write_bytes(path.read_bytes()[:-1])
            with self.assertRaises(ValueError):
                transfer.select(path, 5, 7)

    def test_recorded_changes_and_known_motion(self):
        transfer = module("transfer")
        with tempfile.TemporaryDirectory() as d:
            a, b = Path(d)/"a", Path(d)/"b"
            first = np.zeros((3, 64, 80, 4), "u1")
            first[1, :, :, :3] = np.arange(80)[:, None]
            first.tofile(a)
            np.full((4, 64, 80, 4), 64, "u1").tofile(b)
            truth, counts = transfer.ordered([a, b], 80, 64)
        self.assertEqual(counts, [3, 4])
        self.assertEqual(len(truth), 21)
        np.testing.assert_array_equal(truth[9, 6:, 6:], first[1, :-6, :-6])
        test = truth.copy()
        # Bias differs between clips. Never count a jump across a boundary.
        test[:3, ..., :3] += 2
        test[10:14:2, ..., :3] += 1
        test[11:14:2, ..., :3] += 5
        # The pan tracks a ramp. Doubling its contrast changes the error
        # in screen space, but it stays constant on each tracked pixel.
        test[3:10, ..., :3] *= 2
        test[14:, :, :12, :3] = 0
        x, y = transfer.change_scores(test, truth, counts)
        np.testing.assert_allclose(x[:2], [2, 0], atol=1e-5)
        self.assertGreater(x[2], 20)
        self.assertEqual(x[3], 0)
        np.testing.assert_allclose(y, [13**.5, 4, 0, 0], atol=1e-5)
        test[4, ..., :3] += 8
        self.assertGreater(transfer.change_scores(test, truth, counts)[0][3], 4)
        for invalid in ([3], [2, 5], [3, 3]):
            with self.assertRaises(ValueError):
                transfer.change_scores(test, truth, invalid)
        with self.assertRaises(ValueError):
            transfer.change_scores(test[:-1], truth, counts)
        with self.assertRaises(ValueError):
            transfer.change_scores(test, truth, counts, margin=31)

    def test_phase_chart(self):
        phase = module("phase")
        for vertical in (False, True):
            centers = []
            for delta in (-2, 0, 2):
                w, h = (1152, 648+delta) if vertical else (1152+delta, 648)
                a = phase.chart(w, h, vertical)
                if vertical:
                    a = a.transpose(1,0,2)
                x = a.shape[1]//2 - 2
                centers.append(a[:, x-3:x+4])
            for b in centers[1:]:
                np.testing.assert_array_equal(b, centers[0])


@unittest.skipUnless(sys.platform.startswith("linux") and shutil.which("cc"), "Linux host C fixtures")
class DirectSubmission(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        headers = subprocess.run(["cc", "-E", "-x", "c", "-"], input=b"#include <vulkan/vulkan.h>\n",
                                 stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        if headers.returncode:
            raise unittest.SkipTest("requires host Vulkan headers")

    def run_fixture(self, name, *flags):
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / name
            subprocess.run(["cc", "-std=gnu11", "-O2", "-pthread", "-Ilayer", "-Icompositor", "-Inpu_sr",
                            *flags, ROOT / "tests/native" / (name + ".c"), "-lm", "-o", exe], cwd=ROOT, check=True)
            subprocess.run([exe], cwd=work, check=True, timeout=20)

    def test_queue_and_fence_ownership(self):
        self.run_fixture("knot_submit_test", "-Wall", "-Wextra", "-Werror")

    def test_private_pipeline_cache_identity_and_storage(self):
        self.run_fixture("pipeline_cache_test", "-Wall", "-Wextra", "-Werror")

    def test_worker_deadline_and_reuse(self):
        for cells in (0, 1):
            with self.subTest(cells=cells):
                self.run_fixture("grid_worker_test", f"-DZERO_HTP_DIRECT_R8={cells}")


@unittest.skipUnless(shutil.which("g++"), "requires a C++17 compiler")
class Host(unittest.TestCase):
    def test_lab13_worker_features_match_the_grid_lite_plan(self):
        # Independent continuous_int8.encode reference for black, white
        # and an asymmetric texture. Include the borders and final pixel.
        w, h = 65, 67
        n = w*h
        pixels = bytes(n) + bytes([255])*n + bytes(
            (i*71 + i//w*87 + i%17*31) % 256 for i in range(n)
        )
        with tempfile.TemporaryDirectory() as tmp:
            reader = Path(tmp)/"features"
            subprocess.run(["g++", "-O2", "-std=c++17", "-ffp-contract=off",
                            "-Wall", "-Wextra", "-Werror", ROOT/"spatial/grid_features.cpp",
                            "-o", reader], check=True)

            def run(dims, stream=pixels):
                return subprocess.run([reader, *map(str, dims)], input=stream, capture_output=True)

            dims = (w, h, 1280, 720)
            result = run(dims)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(len(result.stdout), 3*n*8)
            self.assertEqual(
                hashlib.sha256(result.stdout).hexdigest(),
                "9373674da25f3ebcbd74b5c98863c456f9b6a62b2bf6b6db444785bcedaf98cc",
            )
            self.assertEqual(result.stdout, run((w, h, 2*w, 2*h)).stdout)
            for bad in (b"", pixels[:-1], pixels+b"0"):
                self.assertEqual(run(dims, bad).returncode, 1)
            for invalid in ((960, 540, 1920, 1080), (1280, 720, 1920, 1080), (w, h, w, h),
                            (w, h, 64, 128), (w, h, 6000, 1080), (w, "67z", 1280, 720)):
                self.assertEqual(run(invalid).returncode, 2, invalid)

    @unittest.skipUnless(Path("/proc/self/exe").exists(), "requires Linux /proc")
    def test_private_context_cache(self):
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d)/"graphs"
            folder.mkdir()
            worker = Path(d)/"worker"
            replacement = Path(d)/"replacement"
            subprocess.run(["g++", "-O2", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                            ROOT/"tests/native/knot_cache_test.cpp", "-o", worker], check=True)
            shutil.copy2(worker, replacement)
            subprocess.run([worker, folder, "first"], check=True)
            subprocess.run([replacement, folder, "replacement"], check=True)

    def test_native_reference_matches_portable(self):
        flags = subprocess.run(["g++", "-march=native", "-dM", "-E", "-x", "c++", "-"],
                               input=b"", capture_output=True)
        if b"__AVX512VNNI__" not in flags.stdout:
            self.skipTest("host does not enable AVX-512 byte dot products")
        with tempfile.TemporaryDirectory() as d:
            builds = [Path(d)/"portable", Path(d)/"native"]
            for exe, extra in zip(builds, ([], ["-march=native"])):
                subprocess.run(["g++", "-O3", "-ffp-contract=off", "-std=c++17", *extra,
                                ROOT/"spatial/knots_ref.cpp", "-o", exe], check=True)
                subprocess.run([exe], capture_output=True, check=True)
            rng = np.random.default_rng(334)
            for w in range(64, 70):  # Every possible tail after six adjacent pixels
                frames = rng.integers(256, size=(2, 67, w), dtype="u1").tobytes()
                replies = [subprocess.run([exe, str(w), "67", "149", "113", "75"],
                                          input=frames, capture_output=True, check=True).stdout
                           for exe in builds]
                self.assertEqual(len(replies[0]), 4*len(frames))
                self.assertEqual(*replies)

    def test_integer_reference(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / "ref"
            subprocess.run(["g++", "-O2", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                            ROOT/"spatial/knots_ref.cpp", "-o", exe], check=True)
            subprocess.run([exe], check=True, capture_output=True)
            args = [exe, "79", "67", "79", "129", "0"]
            src = bytes([249])*79*67
            output = subprocess.run(args, input=src, capture_output=True, check=True)
            self.assertEqual(output.stdout, bytes([128])*len(src)*4)
            # The 5×5 stem and two 3×3 filters reach four pixels but
            # never crosses the border. Every output frame is independent.
            frames = np.zeros((3, 67, 79), dtype="u1")
            points = [(0, 0), (66, 78), (33, 39)]
            for frame, (y, x) in zip(frames, points):
                frame[y, x] = 255
            reply = subprocess.run(args, input=frames.tobytes(), capture_output=True, check=True)
            cells = np.frombuffer(reply.stdout, "u1").reshape(*frames.shape, 4)
            for frame, (y, x) in zip(cells, points):
                v, u = np.where(np.any(frame != 128, axis=-1))
                self.assertEqual(int(np.abs(u-x).max()), 4)
                self.assertEqual(int(np.abs(v-y).max()), 4)
            for cmd, raw in [(args, src[:-1]), (args[:-1] + ["101"], src),
                             (args[:3] + ["78", "129", "0"], src)]:
                self.assertNotEqual(subprocess.run(cmd, input=raw, capture_output=True).returncode, 0)
