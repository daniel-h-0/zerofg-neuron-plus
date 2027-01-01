"""Exercise the Kestrel startup estimator against the actual source ring."""

import importlib.util
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

HERE = Path(__file__).resolve().parent
COMP = HERE.parent / "compositor"
NUMPY = importlib.util.find_spec("numpy")
CC = shutil.which("cc")
if NUMPY:
    with patch.object(sys, "path", [str(HERE), *sys.path]):
        import kestrel_angle as angle
        import kestrel_window as window


@unittest.skipUnless(NUMPY, "requires NumPy")
class KestrelWindow(unittest.TestCase):
    def setUp(self):
        self.before = angle.sources()
        self.files = self.before.copy()
        window.compose(self.files)

    def test_sources(self):
        base = (COMP / "jsr_acc.h").read_text()
        self.assertEqual(
            window.ring(angle.layout.layout(base, slots=7)), self.files["jsr_acc.h"]
        )
        h = self.files["jsr_acc.h"]
        self.assertIn("(8u + 3u * (uint32_t)post) + 2u * ACC_LEVELS + 1u + 2u * 8u;", h)
        self.assertIn("tally[2][JSR_HIST_N]", h)
        self.assertIn("ACC_TAPS = 10", h)
        declaration = h.index("ACC_SET(&t->tally[b][head]")
        args = h[declaration : h.index(");", declaration)]
        self.assertEqual(args.count("&m->"), 7)
        self.assertIn("&m->raw[b], cur,", args)
        self.assertEqual(args.count("&g_jsr_hist["), 2)
        self.assertIn("head, 1)", args)
        self.assertIn("head, 5)", args)
        self.assertIn("t->tally[b][head]);\n            pc.st[2] = 0.0f;", h)
        for bad in (base, h, self.before["jsr_acc.h"] * 2):
            with self.assertRaises(ValueError):
                window.ring(bad)
        with self.assertRaises(ValueError):
            window.compose(self.files)

    def test_old_and_new_passes(self):
        # No reads from the new range in the data collection shader.
        before = self.before[angle.layout.TALLY]
        self.assertNotIn("u_repeat", before)
        tally = self.files[angle.layout.TALLY]
        self.assertEqual(
            tally.split("float readY(")[0].replace(window.SOURCES, "").strip(),
            before.split("void main() {")[0].strip(),
        )
        self.assertEqual(
            tally.split("return;\n    }\n")[-1], before.split("return;\n    }\n")[-1]
        )
        self.assertIn("pc.st.z<.5", tally)
        self.assertIn("track.z+.45<pc.st.z-1.", tally)
        self.assertIn("t->c.depth < 5 ? t->c.depth + 1 : 5;", self.files["jsr_acc.h"])
        self.assertLess(tally.index("pc.st.z<.5"), tally.index("measureStep(u_before"))
        self.assertIn("dot(flow,v)", tally)
        self.assertIn("centered(fine.xy", tally)
        phase = self.files[angle.core.PHASE]
        self.assertIn("int opening(out vec2 nominal, bool faster)", phase)
        self.assertLess(
            phase.index("int decision=opening(nominal, pulse==(FIRM|CLEAR))"),
            phase.index("// Learn pace"),
        )
        for key in (angle.core.FRAG, angle.core.QUAD):
            self.assertEqual(self.files[key], self.before[key])

    @unittest.skipUnless(CC and os.name == "posix", "requires a native C compiler")
    def test_projection_guard(self):
        seq = (COMP / "jitter_sequence.h").read_text()
        segment = seq[
            seq.index("static inline int jsr_history_slot(") : seq.index(
                "\n}", seq.index("static inline int jsr_source_cycle(")
            )
            + 2
        ]
        h = self.files["jsr_acc.h"]
        begin = h.index("pc.st[2] = (float)(any && jsr_has_sources")
        check = h[begin : h.index(";", begin) + 1]
        text = (
            "#include <stdint.h>\n#include <assert.h>\n"
            + segment
            + """
static int accepts(int g_jsr_slots, int g_jsr_head, int head, int n,
                   int depth, int any, struct jsr_acc_label *g_acc_label) {
    struct {unsigned count;} g_jsr_history = {(unsigned)n};
    struct {struct {int depth;} c;} state = {{depth}}, *t=&state;
    struct {float st[4];} pc = {{0}};
    """
            + check
            + """
    assert(pc.st[2] == 0.f || pc.st[2] == (float)depth);
    return pc.st[2] > 0.f;
}
int main(void) {
    struct jsr_acc_label lab[12];
    for(int slots=1;slots<=12;slots++) for(int h=0;h<slots;h++)
    for(int lag=0;lag<slots;lag++) for(int pattern=1;pattern<=5;pattern+=2) {
        int newest=(h+lag)%slots;
        for(int j=0;j<slots;j++) {
            lab[(h+slots-j)%slots]=(struct jsr_acc_label){pattern,(unsigned)(27-j),1,2};
        }
        for(int available=0;available<=slots;available++) for(int d=0;d<=5;d++) {
            int possible = pattern!=3 && d>=3 && available >= lag+6;
            assert(accepts(slots,newest,h,available,d,1,lab)==possible);
            assert(!accepts(slots,newest,h,available,d,0,lab));
        }
        if(slots<6) continue;
        for(int j=0;j<6;j++) {
            struct jsr_acc_label *p=&lab[(h+slots-j)%slots],saved=*p;
            for(int fault=0;fault<4;fault++) {
                if(fault==0) p->yflip^=1;
                if(fault==1) p->rotation+=1;
                if(fault==2) p->pid+=1;
                if(fault==3) p->pattern=9;
                assert(!accepts(slots,newest,h,slots,5,1,lab));
                *p=saved;
            }
        }
    }
    return 0;
}
"""
        )
        with tempfile.TemporaryDirectory() as folder:
            dest = Path(folder) / "test"
            subprocess.run(
                [
                    CC,
                    "-std=c11",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-x",
                    "c",
                    "-",
                    "-o",
                    dest,
                ],
                input=text,
                check=True,
                text=True,
            )
            subprocess.run([dest], check=True)


if __name__ == "__main__":
    unittest.main()
