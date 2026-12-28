"""Verify the scorer without private clips, DSP tools or a game installation."""
import csv
import hashlib
from itertools import groupby
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest

HERE = Path(__file__).resolve().parent

# One row flips exactly on the severe threshold. The candidate instead
# misses every pixel of the eight-row strip. The disabled arm is exact.
STUB = r"""
#include <cstdio>
#include <cstdint>
#include <cstring>
using I=uint8_t;
constexpr int size=72*128*4;
extern "C" int before(const I* a,const I* b,int,int count,int,I* out,I* off,const char*,FILE*,I** stages){
    for(int k=0;k<count;k++){std::memcpy(out+k*size,a,size);std::memcpy(off+k*size,b,size);}
    if(stages){
        std::memcpy(stages[0],off,count*size);
        std::memcpy(stages[1],out,count*size);
        std::memcpy(stages[2],off,count*size);
    }
    return 1;
}
extern "C" int after(const I* a,const I* b,int,int count,int,I* out,I*,const char* clip,FILE*,I** stages){
    // Deliberately change alpha as well. It is not an error channel.
    std::memset(out,0,count*size);
    for(int k=0;k<count;k++)for(int i=0;i<size;i+=4)out[k*size+i]=(i/4>=128*64?255:0);
    if(stages && std::strcmp(clip,"fixture")){
        std::memcpy(stages[0],a,size);
        std::memcpy(stages[1],b,size);
        std::memcpy(stages[2],a,size);
        std::memcpy(stages[3],b,size);
        if(!std::strcmp(clip,"layers"))return 256;
        if(!std::strcmp(clip,"strokes"))return 3072;
        if(!std::strcmp(clip,"exposure"))return 129;
        if(!std::strcmp(clip,"ordinary"))return 64;
    }
    return 0;
}
"""


class ScorerTest(unittest.TestCase):
    def test_occlusion_controls(self):
        import sweep

        expected = {
            3: ("023badd392a11ebc75523291c7b94b42a6cc311694b00266b68db72a72df5c06",
                "ac264456927c1d35b3bd3209e1c95cac75533f520cdf610c84b797180030186c"),
            4: ("d395bf0c9b443022bf1738bc83b149e3d783046c52e127324aa9e9f8f19a61c0",
                "ae27b150402e9b1351495d0205db04949ec492701bd1cb6b17f7aeb401803b47"),
        }
        with TemporaryDirectory() as temp:
            root = Path(temp)
            create = sweep.generate_occlusion(root, 720)
            for variant, pins in expected.items():
                files = root / 'rgba', root / 'ids'
                cmd = [create, 'slats', str(variant), str(sweep.STEPS), *files]
                subprocess.run(cmd, check=True)
                # Repeating a run cannot overwrite an existing input.
                self.assertNotEqual(subprocess.run(cmd).returncode, 0)
                for path, digest in zip(files, pins):
                    with path.open('rb') as stream:
                        self.assertEqual(hashlib.file_digest(stream, 'sha256').hexdigest(), digest)
                    path.unlink()
            for args in (['slats', '8', '12'], ['glass', '0', '11'], ['other', '0', '12']):
                self.assertEqual(subprocess.run([create, *args, *files]).returncode, 2)
                self.assertFalse(any(p.exists() for p in files))

            table = root / 'data.csv'
            header = 'clip,height,gap,start,phase,arm,zone\n'
            rows = [f'test_slats_720_4,720,4,{t},{p},candidate,-1\n'
                    for t in (0, 4, 8) for p in (1, 2, 3)]
            table.write_text(header + ''.join(rows))
            sweep.validate(table, [720], [], [4], ['slats'], [4])
            rows[-1] = rows[0]
            table.write_text(header + ''.join(rows))
            with self.assertRaises(RuntimeError):
                sweep.validate(table, [720], [], [4], ['slats'], [4])

    def test_shared_observations(self):
        import sweep

        with TemporaryDirectory() as temp:
            src = Path(temp) / 'clip'
            known = {}
            for middle in (b'b', b'c', b'd'):
                src.write_bytes(b'a' + middle + b'e')
                sweep.remember(known, (1, 2), src, 1, 2)
            for invalid in (b'abe', b'fge', b'agh', b'bf', b'beef'):
                with self.subTest(invalid=invalid):
                    src.write_bytes(invalid)
                    with self.assertRaises(RuntimeError):
                        sweep.remember(known, (1, 2), src, 1, 2)
            src.write_bytes(b'abe')
            sweep.remember(known, (2, 2), src, 1, 2)

    def test_device_inventory(self):
        from device import report

        for lattice, stripes, frames in ((False, False, 114), (True, False, 162), (True, True, 234)):
            fixtures = [(height, name, split, k) for height in (720, 1080)
                        for name, split, count in report.cases(height, lattice, stripes)
                        for k in range(count)]
            self.assertEqual(len(fixtures), len(set(fixtures)))
            self.assertEqual(2 * len(fixtures), frames)

    def test_paired_errors(self):
        with TemporaryDirectory() as temp:
            base = Path(temp)
            exe, stub = base / "score", base / "stub.cpp"
            stub.write_text(STUB)
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Werror", "-Wall",
                            "-Wextra", "-DRESIDENT_HEIGHT=72", HERE / "score.cpp", stub,
                            "-o", exe], check=True)
            image, labels, tiles = base / "images", base / "labels", base / "tiles"
            truth = bytes([0, 0, 0, 255]) * (128 * 72)
            source = bytes([0, 64, 0, 255]) * 128 + truth[128 * 4:]
            image.write_bytes(source + truth * 4)
            labels.write_bytes((bytes(128 * 64) + bytes([6]) * (128 * 8)) * 5)
            command = [exe, "fixture", "5", "4", "70", image, labels, "-", tiles]
            result = subprocess.run(command, capture_output=True, text=True, check=True)
            probe = subprocess.run([*command[:-1], "-", "reference"], capture_output=True, text=True, check=True)
            variants = list(csv.reader(probe.stdout.splitlines()))
            self.assertEqual(len(variants), 3 * 6 * 3)
            changes = {r[7]: int(r[10]) for r in variants if r[8] == "-1"}
            self.assertEqual(changes["reference_no_repaint"], 128)
            self.assertEqual(changes["reference_no_projection_mask"], 0)
            self.assertEqual(changes["reference_stationary_repaint"], 128)
            rows = list(csv.reader(result.stdout.splitlines()))
            self.assertEqual(len(rows), 3 * 3 * 3)
            groups = set()
            for key, group in groupby(rows, key=lambda x: (x[4], x[7])):
                whole, sky, hud = group
                groups.add(key)
                self.assertEqual([whole[8], sky[8], hud[8]], ["-1", "0", "6"])
                old = 0 if key[1] == "vs_disabled" else 128
                new = 0 if key[1] == "disabled" else 1024
                self.assertEqual(list(map(int, whole[10:19])), [
                    old + new, 64 * old, 255 * new, 64**2 * old, 255**2 * new, old, new, old, new])
                self.assertEqual(int(sky[17]), old)
                self.assertEqual(int(hud[18]), new)
                if new:
                    self.assertEqual(float(whole[20]), 85)
                    self.assertEqual(whole[21:], ["0", "64"])
            self.assertEqual(groups, {(step, arm) for step in ("1", "2", "3")
                                      for arm in ("candidate", "disabled", "vs_disabled")})
            with tiles.open() as src:
                for key, group in groupby(csv.reader(src), key=lambda x: (x[4], x[5])):
                    rows = list(group)
                    groups.remove(key)
                    old = 0 if key[1] == "vs_disabled" else 128
                    new = 0 if key[1] == "disabled" else 1024
                    self.assertEqual([sum(int(row[i]) for row in rows) for i in range(9, 13)],
                                     [old + new, 255 * new - 64 * old, old, new])
            self.assertFalse(groups)
            # Policy comparisons must detect any disagreement when both
            # changes are switched off, even when the RGB scorer ignores it.
            for policy in ("layers", "strokes"):
                mismatch = [exe, "fixture", "3", "2", "70", image, labels, "-", "-", policy]
                self.assertEqual(subprocess.run(mismatch, capture_output=True).returncode, 7)
            self.assertEqual(subprocess.run([*command[:-1], "-", "layers"], capture_output=True).returncode, 7)

            def arms(clip, policy):
                args = [exe, clip, "3", "2", "70", image, labels, "-", "-", policy]
                scored = subprocess.run(args, capture_output=True, text=True, check=True)
                return {r[7]: int(r[10]) for r in csv.reader(scored.stdout.splitlines()) if r[8] == "-1"}

            layers = arms("layers", "layers")
            self.assertEqual((layers["scroll_only"], layers["veto_only"]), (0, 128))
            self.assertEqual(arms("strokes", "strokes")["candidate"], 1152)
            self.assertEqual(arms("exposure", "candidate")["candidate_no_exposure"], 1024)
            self.assertEqual(arms("ordinary", "candidate")["candidate_ordinary_vote"], 1152)
            labels.write_bytes(bytes([9]) * labels.stat().st_size)
            self.assertEqual(subprocess.run(command, capture_output=True).returncode, 5)

    def test_fit_uses_training_only(self):
        # Eight valid samples on the 16-row tail. A single feature predicts
        # the useful fallback in training but fails on the held-out clip.
        with TemporaryDirectory() as temp:
            root = Path(temp)
            table, probes = root / "tiles.csv", root / "landings.csv"
            arm = "reference_no_repaint"
            with table.open("w") as tiles, probes.open("w") as trace:
                fields = ("clip tree height gap start x y gradient camera_ab camera_ba "
                          "fg_ab fg_ba local_ab local_ba other_ab other_ba mask overlay_region "
                          "vote ordinary fg_x16 fg_y16 still").split()
                points = csv.DictWriter(trace, fieldnames=fields)
                points.writeheader()
                rows = csv.writer(tiles)
                rows.writerow("clip height gap start phase arm x y pixels changed delta fixed added".split())
                for i in range(130):
                    name = "test" if i >= 128 else "train"
                    helps = i < 64
                    gradient = 20 if helps or i == 128 else 40
                    for phase in (1, 2):
                        rows.writerow([name, 720, 3, 3 * i, phase, arm, 0, 704, 512, 5,
                                       -18 if helps else 40, int(helps), int(not helps)])
                    for k in range(8):
                        points.writerow(dict.fromkeys(fields, 0) | dict(
                            clip=name, tree="before", height=720, gap=3, start=i * 3,
                            x=k % 4 * 8, y=704 + k // 4 * 8, gradient=gradient))
            result = subprocess.run([sys.executable, HERE / "fit.py", table, probes, arm, "--test", "test"],
                                    text=True, capture_output=True, check=True)
            self.assertIn("rule gradient <= 20", result.stdout)
            self.assertIn("train 128 128 1 128 0 -2304 128 0", result.stdout)
            self.assertIn("test 2 2 1 0 2 80 0 2", result.stdout)


if __name__ == "__main__":
    unittest.main()
