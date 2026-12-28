"""Recompute the offscreen pipeline-switch and strip1 tables without a device."""
from hashlib import sha256
import json
from pathlib import Path
from statistics import median
import unittest


ROOT = Path(__file__).resolve().parents[2] / "measurements"
FILES = ROOT / "evidence/turnip"
PAGE = (ROOT / "POST_CACHE.md").read_text()
DATA = json.loads((FILES / "post-cache.json").read_bytes())


def table(*values):
    return "| " + " | ".join(map(str, values)) + " |"


def p95(values):
    return sorted(values)[(95 * len(values) - 1) // 100]


class CacheEvidence(unittest.TestCase):
    def test_layout_and_switch_time(self):
        capture = DATA["switch"]
        rows = capture["runs"]
        self.assertEqual(len(rows), 28)
        first, warm, migrated, rollback = {}, [], [], []
        for i, r in enumerate(rows):
            arm, plan, step = r["arm"], r["plan"], r["step"]
            self.assertIn(capture["programs"][arm]["revision"][:8], PAGE)
            self.assertEqual(r["display"], capture["display_sha256"][plan][:16])
            wide = arm.endswith("1") and step != "off"
            normal = "S" if wide else "O"
            self.assertEqual(r["layout"], "-" * 7 + ("M" if plan[0] == "1" else normal) * 12
                             + ("M" if plan[1] == "1" else normal) * 5)
            self.assertEqual(r["locks"], 17 if plan[0] == plan[1] else 10)
            self.assertEqual(r["motion"], {"00": 0, "11": 14, "01": 2, "10": 2}[plan])
            before, seen, final = r["cache_bytes"]
            self.assertEqual(final, seen)
            self.assertEqual(final == 0, step == "off")
            if step in ("seed", "off"):
                self.assertEqual(before, 0)
            else:
                self.assertEqual(before, rows[i-1]["cache_bytes"][2])
            _, start, end = r["record_ns"]
            if step == "switch":
                first[arm, plan] = f"{end / 1e6:.3f}"
            if step == "again" or (step == "back" and rows[i-1]["step"] == "again"):
                warm.append(end / 1e6)
            if step == "migrate":
                migrated.append((start if plan[0] == "0" else end) / 1e6)
            if step == "rollback":
                rollback.append(end / 1e6)
        self.assertEqual(len(first), 6)
        for plan, default, label in [("01", "w0", "Ordinary → motion"), ("10", "p0", "Motion → ordinary")]:
            base = f"{first[default, plan]} ({default[0].upper()})"
            self.assertIn(table(label, base, first["w1", plan], first["p1", plan]), PAGE)
        self.assertEqual((len(warm), len(migrated), len(rollback)), (8, 2, 2))
        self.assertIn(f"{min(warm):.3f}–{max(warm):.3f} ms", PAGE)
        for ms in migrated + rollback:
            self.assertIn(f"{ms:.3f}", PAGE)
        for field in ("snapshot_ns", "writer_ns"):
            peak = max(value for row in rows for value in row[field])
            self.assertIn(f"{peak / 1e6:.3f} ms", PAGE)

    def test_strip1_cold_and_paced(self):
        self.assertEqual(sha256((FILES / "strip1.frag").read_bytes()).hexdigest(),
                         "acc3bf0eedb0be38f7c9ea3e23dd0cbba782afbab7a5bbf0520c55e27a84336c")
        strip = DATA["strip"]
        self.assertEqual(strip["inputs"]["540.rgba"], DATA["switch"]["clip"])
        keys = [[i, i % 24, (i - 72) // 24, i % 4, i - 6, i + 1, 615000000] for i in range(72, 192)]
        alignment = sha256(json.dumps(keys, separators=(",", ":")).encode()).hexdigest()
        for h in (540, 720):
            cold = [r for r in strip["cold"] if r["height"] == h]
            self.assertEqual(len(cold), 4)
            self.assertEqual(len({r["display"] for r in cold}), 1)
            values = []
            for field in ("coarse_ns", "record_ns"):
                for arm in ("rw1", "strip1"):
                    samples = [r[field] for r in cold if r["arm"] == arm]
                    self.assertEqual(len(samples), 2)
                    values.append(f"{median(samples) / 1e6:.3f}")
            self.assertIn(table(f"{h}p", *values), PAGE)
            runs = [r for r in strip["runs"] if r["height"] == h]
            order = ["rw1", "strip1"] if h == 540 else ["strip1", "rw1"]
            self.assertEqual([r["arm"] for r in runs], order + order[::-1])
            for r in runs:
                self.assertEqual(r["alignment"], alignment)
                self.assertEqual(r["post"], 181)
                self.assertEqual((len(r["gpu_us"]), len(r["fence_us"])), (120, 120))
            base, trial, gpu, fence = [], [], [], []
            for pair in (runs[:2], runs[2:]):
                a, b = sorted(pair, key=lambda r: r["arm"])
                base += a["gpu_us"]
                trial += b["gpu_us"]
                gpu.extend(x-y for x, y in zip(a["gpu_us"], b["gpu_us"]))
                fence.extend(x-y for x, y in zip(a["fence_us"], b["fence_us"]))
            summary = (median(base), median(trial), p95(base), p95(trial), median(gpu), median(fence))
            self.assertIn(table(f"{h}p", *(f"{v:.1f}" for v in summary), f"{sum(v > 0 for v in gpu)}/240"), PAGE)
            for source in range(24):
                self.assertGreater(median(gpu[source::24]) * (1 if h == 540 else -1), 0)
            for order_gpu in (gpu[:120], gpu[120:]):
                self.assertGreater(median(order_gpu) * (1 if h == 540 else -1), 0)


if __name__ == "__main__":
    unittest.main()
