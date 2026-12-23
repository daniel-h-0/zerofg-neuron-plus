"""Exercise receipt gates with tiny synthetic files, without an Android device."""
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from score import WORKER, sha, verify_runs
from turnip_metrics import COLUMNS


class Receipts(unittest.TestCase):
    def setUp(self):
        temp=TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root=Path(temp.name)
        self.manifest=dict(files={})
        self.args=SimpleNamespace(kit=self.root)
        for arm in "AB":
            worker=self.root/arm/WORKER
            worker.parent.mkdir(parents=True)
            worker.write_bytes(arm.encode())
            (self.root/arm/"payload").mkdir()

    def fixture(self,layout):
        pair=layout=="pair"
        phase=layout=="single"
        family="pair" if pair else "rgss" if phase else "plain"
        case="3-2-70" if pair else "npu60j" if phase else "npu60"
        self.args.layout=layout
        for arm in "AB":
            run=self.root/arm
            files={WORKER:sha(run/WORKER)}
            for i in range(32):
                name=f"frame{i}" if pair else f"in_{i:02d}.rgba"
                files[name]=self.manifest["files"][family+"/"+name]=str(i)
            (run/"payload/sums").write_text("".join(f"{v}  {k}\n" for k,v in files.items()))
            if pair:
                log="both open height=720 mode=70 cache=3 pipeline=2 frames=32\n"
            else:
                lock=int(phase)
                log=("driver=18 name=turnip Mesa driver info=test gpu=Turnip simulated\n"
                     f"profile={case} frames=32 paced=1 depth=2 phase_fixture={lock}\n"
                     f"input=1280x720 output=1920x1080 temporal_detail=0\n{COLUMNS}\n"
                     f"0,1,2,3,6,0,1,2,1,1,16,10,{lock}\n"
                     f"1,1,2,3,6,0,1,3,2,2,16,10,{lock}\n"
                     f"sample=15 grid=1 locked={lock}\n"
                     "grid=2 drains=0 skips_including_warmup=0\n")
                if not phase:
                    log+="sequence=12 first=12 grid_bits=4095\n"
                (run/"driver.txt").write_text("test")
                (run/(case+"-real.rgba")).write_bytes(bytes(4 if phase else 48))
            (run/(case+".log")).write_text(log+"PASS pairs=2\n")
            setattr(self.args,arm.lower(),run/(case+(".rgba" if pair else "-mid.rgba")))

    def verify(self):
        with patch.multiple("score",H=1,W=1,SHAPE=(1,1,4)):
            return verify_runs(self.args,self.manifest)

    def test_pair(self):
        self.fixture("pair")
        self.assertIsNone(self.verify())
        self.args.a,self.args.b=self.args.b,self.args.a
        with self.assertRaisesRegex(ValueError,"wrong worker"):
            self.verify()

    def test_sequence(self):
        self.fixture("sequence")
        self.assertTrue(self.verify()["matched"])
        (self.root/"B/npu60-real.rgba").write_bytes(bytes([1])+bytes(47))
        self.assertFalse(self.verify()["matched"])
        log=self.root/"B/npu60.log"
        log.write_text(log.read_text().replace("4095","4094"))
        with self.assertRaisesRegex(ValueError,"mismatched payload"):
            self.verify()

    def test_phase(self):
        self.fixture("single")
        self.assertTrue(self.verify()["matched"])
        self.manifest["files"]["rgss/in_03.rgba"]="wrong"
        with self.assertRaisesRegex(ValueError,"input mismatch"):
            self.verify()


if __name__=="__main__":
    unittest.main()
