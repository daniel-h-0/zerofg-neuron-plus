"""Check the Lab 13 viewer at source resolution, prior to display magnification."""

import json
import shutil
import subprocess
import unittest
from pathlib import Path

try:
    import numpy as np
except ImportError:
    np = None

NODE = shutil.which("node")
BENCH = Path(__file__).resolve().parents[2] / "temporal_bench"
SCRIPT = BENCH / "tracking_error.js"


@unittest.skipUnless(NODE, "Node is needed to run the gallery calculations")
class ErrorView(unittest.TestCase):
    def javascript(self, code, data=None):
        result = subprocess.run(
            [NODE, "-e", SCRIPT.read_text(encoding="utf-8") + "\n" + code],
            input=json.dumps(data),
            text=True,
            capture_output=True,
            check=False,
            timeout=15,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        return json.loads(result.stdout)

    def test_pixel_centers_and_limits(self):
        actual = self.javascript(
            """
const path=new Float32Array([1,4,9,16,25,36])
const crop=(...args)=>visibleRms(path,3,...args)
function invalid(fn){try{fn()}catch{return true}return false}
const img=()=>({width:3,height:2,data:new Uint8ClampedArray(24)})
const a=img(),b=img()
const draw=(other=b,mode='luma',gain=8,energy=path)=>errorMap(a,other,mode,gain,energy)
console.log(JSON.stringify([
 crop(1.5,.5,1,1),crop(1.501,.501,1,1),crop(-3,-3,4,4),
 invalid(()=>crop(0,0,.5,.5)),invalid(()=>crop(0,0,NaN,1)),
 invalid(()=>visibleRms(path,4,0,0,1,1)),
 invalid(()=>draw(a)),invalid(()=>draw({...b,width:2,height:3})),
 invalid(()=>draw(b,'unknown')),invalid(()=>draw(b,'fine',17)),
 invalid(()=>draw(b,'fine-color',16,new Float32Array(7)))
]))
"""
        )
        self.assertEqual(actual[:3], [2, 6, 1])
        self.assertEqual(actual[3:], [True] * 8)

    @unittest.skipIf(np is None, "NumPy needed for independent checks")
    def test_pixels_and_unclipped_energy(self):
        rng = np.random.default_rng(4213)
        a, b = rng.integers(0, 256, (2, 5, 7, 4), dtype=np.uint8)
        a[0, :3, :3] = [[145, 145, 145], [132, 128, 124], [128] * 3]
        b[0, :3, :3] = 128
        result = self.javascript(
            """
const read=data=>({width:7,height:5,data:new Uint8ClampedArray(data)})
const [raw,t]=JSON.parse(require('fs').readFileSync(0,'utf8')),truth=read(t)
const rows=[]
for(const mode of ['luma','color','fine','fine-color']){
 for(const gain of [4,8,16,32]){
   const img=read(raw),energy=new Float32Array(35)
   errorMap(img,truth,mode,gain,energy)
   rows.push([mode,gain,[...img.data],[...energy],visibleRms(energy,7,1.2,.6,4.4,3.9)])
 }
}
console.log(JSON.stringify([[...truth.data],rows]))
""",
            [im.ravel().tolist() for im in (a, b)],
        )
        self.assertEqual(result[0], b.ravel().tolist())
        self.assertEqual(len(result[1]), 16)
        for mode, gain, rgba, energy, rms in result[1]:
            with self.subTest(mode=mode, gain=gain):
                delta = (a.astype(float) - b)[..., :3]
                if mode.startswith("fine"):
                    extended = np.pad(delta, ((1, 1), (1, 1), (0, 0)), mode="edge")
                    delta -= np.mean(
                        [
                            extended[1:-1, 2:],
                            extended[1:-1, :-2],
                            extended[2:, 1:-1],
                            extended[:-2, 1:-1],
                        ],
                        axis=0,
                    )
                y = delta @ [0.25, 0.5, 0.25]
                if mode.endswith("color"):
                    rgb = delta - y[..., None]
                    co = delta @ [0.5, 0, -0.5]
                    cg = delta @ [-0.25, 0.5, -0.25]
                    expected = (co**2 + cg**2) / 2
                else:
                    rgb = np.repeat(y[..., None], 3, axis=2)
                    expected = y**2
                pixels = np.full_like(a, 255)
                pixels[..., :3] = np.rint(128 + gain * rgb).clip(0, 255)
                self.assertEqual(rgba, pixels.ravel().tolist())
                np.testing.assert_array_equal(energy, expected.ravel())
                self.assertAlmostEqual(rms, np.sqrt(expected[1:4, 1:6].mean()))


if __name__ == "__main__":
    unittest.main()
