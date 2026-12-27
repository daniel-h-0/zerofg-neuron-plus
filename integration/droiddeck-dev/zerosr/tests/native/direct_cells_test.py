"""Offline checks for the HTP comparison tool. All test data is temporary."""
from pathlib import Path
import sys
import tempfile
import unittest

SUITE = Path(__file__).resolve().parents[2] / "suite"
sys.path.insert(0, str(SUITE))
from check_cells import compare, digest
from turnip_metrics import COLUMNS


def manifest(payload):
    names = sorted(p for p in payload.rglob("*") if p.is_file() and p.name != "sums")
    (payload / "sums").write_text(
        "".join(f"{digest(p)}  {p.relative_to(payload).as_posix()}\n" for p in names), encoding="utf8")


def fixture(root, direct):
    root.mkdir()
    payload = root / "payload"
    (payload / "npu_sr/ctx").mkdir(parents=True)
    (payload / "npu_sr/ctx/zerosr20_opt3.ctx").write_bytes(b"model")
    (payload / "npu_sr/zsr_npud").write_bytes(b"worker")
    (payload / "srnpu60.conf").write_text("grid=npu\n", encoding="utf8")
    (payload / "turnip_replay").write_bytes(b"b" if direct else b"a")
    for i in range(4):
        with (payload / f"in_{i:02d}.rgba").open("wb") as f:
            f.truncate(960 * 540 * 4)
    manifest(payload)
    with (root / "srnpu60-real.rgba").open("wb") as f:
        f.truncate(1920 * 1080 * 4)
    (root / "driver.txt").write_text("driver/DD-Turnip_v1.6.0/libvulkan_freedreno.so " + "1"*64,
                                     encoding="utf8")
    lines = [
        "driver=18 name=turnip Mesa driver info=test gpu=Turnip test",
        "profile=srnpu60 frames=4 paced=1 depth=1 phase_fixture=0",
        "input=960x540 output=1920x1080 temporal_detail=0",
        COLUMNS, "0,1,0,1,2,0,1,2,1,1,16,2,0", "1,1,0,3,4,0,1,3,2,2,16,4,0",
        "grid=2 drains=0 skips_including_warmup=0", "sample=3 grid=1 locked=0"
    ]
    if direct:
        lines += ["ZeroSR direct R8 active=1", "ZeroSR direct R8 draws=2 conflicts=0"]
    (root / "srnpu60.log").write_text("\n".join([*lines, "PASS frames=2", ""]), encoding="utf8")


class ComparisonTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.base = Path(temp.name) / "image"
        self.cells = Path(temp.name) / "direct"
        fixture(self.base, False)
        fixture(self.cells, True)

    def test_compares_and_reports_pixel_differences(self):
        row = compare(self.base, self.cells)["profiles"]["srnpu60"]
        self.assertTrue(row["equal"])
        self.assertEqual((row["cells"]["output"], row["cells"]["total"]), (2, 3))
        with (self.cells / "srnpu60-real.rgba").open("r+b") as output:
            output.write(b"\x01")
        row = compare(self.base, self.cells)["profiles"]["srnpu60"]
        self.assertFalse(row["equal"])
        self.assertNotEqual(row["image_sha256"], row["cells_sha256"])

    def test_rejects_wrong_or_unproved_coverage(self):
        log = self.cells / "srnpu60.log"
        before = log.read_text(encoding="utf8")
        for old, new in (("active=1", "active=0"), ("draws=2", "draws=1"),
                         ("conflicts=0", "conflicts=1"), ("1,3,2,2,16", "1,3,1,2,16"),
                         ("grid=1 locked", "grid=0 locked")):
            with self.subTest(before=old), self.assertRaises(ValueError):
                log.write_text(before.replace(old, new), encoding="utf8")
                compare(self.base, self.cells)

    def test_rejects_changed_payload_even_with_new_manifest(self):
        payload = self.cells / "payload"
        (payload / "npu_sr/zsr_npud").write_bytes(b"changed")
        with self.assertRaisesRegex(ValueError, "changed payload"):
            compare(self.base, self.cells)
        manifest(payload)
        with self.assertRaisesRegex(ValueError, "identical inputs"):
            compare(self.base, self.cells)

    def test_rejects_conflicting_driver_or_untrusted_manifest_entry(self):
        driver = self.cells / "driver.txt"
        text = driver.read_text(encoding="utf8")
        driver.write_text(text.replace("1.6.0", "1.7.0"), encoding="utf8")
        with self.assertRaisesRegex(ValueError, "driver mismatch"):
            compare(self.base, self.cells)
        driver.write_text(text, encoding="utf8")
        sums = self.cells / "payload/sums"
        original = sums.read_text(encoding="utf8")
        for extra in (original, f"{digest(driver)}  ../driver.txt\n"):
            sums.write_text(original + extra, encoding="utf8")
            with self.assertRaisesRegex(ValueError, "invalid or repeated"):
                compare(self.base, self.cells)


if __name__ == "__main__":
    unittest.main()
