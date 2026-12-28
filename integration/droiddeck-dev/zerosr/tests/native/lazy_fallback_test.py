"""Run the actual label and fallback decisions without a GPU or Android device."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2] / "compositor"

STUBS = r"""
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "jitter_verify.h"
#define droiddeck_log(...) ((void)0)
static struct {
    int enable, temporal, tsr, mode, verify, phase_lag, auto_flip_y, post_motion;
    float sign;
} g_jsr_cfg;
static struct { int state; } g_acc_prog;
static struct { unsigned count; } g_jsr_history;
static struct jsr_verify g_verify;
static struct { uint32_t pattern; } shm, g_acc_label[1];
static struct { int view; } target = {17}, *dst = &target;
static int g_temporal_state, g_jsr_pipe, g_mot_pipe, g_cam_pipe;
static int want_any, direct, resident, htp, knots_route, shm_active;
static int attempts, failure, refused, busy, calls, request, invalidations;
static int scene_w=960, scene_h=540, cw=1920, ch=1080, i0=0;
static int g_dev, g_rp, g_jsr_pl, g_mot_pl, g_cam_pl;
static int upscale_vert_code, jitter_sr_code, jitter_motion_code, jitter_cam_code;
typedef int VkShaderModule;
static int shader(int code, size_t n) {
    (void)code; (void)n;
    ++attempts;
    return failure != 1;
}
static int jsr_single_pipeline(int vert, int code, size_t n, int rp, const char *name, int pl) {
    (void)code; (void)n; (void)rp; (void)pl;
    assert(vert && name);
    if (!strcmp(name,"thor_jitter_sr_grid")) return failure != 2;
    if (!strcmp(name,"thor_jitter_motion")) return failure != 3;
    assert(!strcmp(name,"thor_jitter_cam"));
    return failure != 4;
}
static void drop(int d, int vert, const void *custom) {
    assert(!d && vert && !custom);
}
static struct { void (*DestroyShaderModule)(int, int, const void *); } g_vk = {drop};
#if JSR_POST_SHARED_LAYOUT
static struct { int dsl; } g_zsr = {1};
static int g_dsl = 1;
static int jsr_pipeline_active(void) { return 1; }
#endif
static int jsr_acc_ensure(int iw, int ih, int ow, int oh, int route) {
    assert(iw==scene_w && ih==scene_h && ow==cw && oh==ch);
    ++calls;
    request=route;
    g_acc_prog.state=refused ? -1 : 1;
    return !refused;
}
static int jsr_acc_draws_into(int view) { assert(view==17); return !busy; }
static void jsr_acc_invalidate(void) { ++invalidations; }
static void reset(void) {
    attempts=failure=refused=busy=calls=invalidations=0;
    request=-1;
    g_temporal_state=g_jsr_pipe=g_mot_pipe=g_cam_pipe=g_acc_prog.state=0;
    shm_active=want_any=1;
    direct=resident=htp=knots_route=0;
    shm.pattern=g_acc_label[0].pattern=1;
    g_jsr_history.count=JITTER_SHM_RING;
    memset(&g_verify,0,sizeof(g_verify));
    g_verify.seen=g_verify.run=JITTER_SHM_RING;
    for (unsigned i=0; i<JITTER_SHM_RING; ++i) g_verify.run_draws[i]=120;
    g_jsr_cfg.enable=g_jsr_cfg.temporal=g_jsr_cfg.tsr=g_jsr_cfg.mode=1;
    g_jsr_cfg.verify=g_jsr_cfg.auto_flip_y=g_jsr_cfg.post_motion=1;
    g_jsr_cfg.sign=1.f;
    g_jsr_cfg.phase_lag=0;
}
"""

CASES = r"""
    if (locked && !use_acc)
        assert(g_temporal_state==1 && g_jsr_pipe && g_mot_pipe && g_cam_pipe);
    return use_acc ? 2 : locked;
}
int main(void) {
    /* Every guard independently and in combination. An absent label
     * never prompts a fallback build, even with the feature disabled. */
    for (int i=0; i<(1<<15); ++i) {
        reset();
        shm_active=!(i&1); want_any=!(i&2); direct=!!(i&4); resident=!!(i&8);
        htp=!!(i&16); knots_route=!!(i&32); g_jsr_cfg.enable=!(i&64);
        g_jsr_cfg.temporal=!(i&128); g_jsr_cfg.tsr=!(i&256);
        if (i&512) g_jsr_cfg.mode=2;
        if (i&1024) g_jsr_cfg.verify=0;
        if (i&2048) g_jsr_cfg.phase_lag=1;
        if (i&4096) g_jsr_cfg.sign=-1.f;
        if (i&8192) g_jsr_cfg.auto_flip_y=0;
        if (i&16384) shm.pattern=5;
        assert(draw(0)==0 && !calls && invalidations==1);
        assert(attempts==(shm_active && !(EXPECT_LAZY && i==0)));
    }
    reset();
    g_verify.verdict=JSR_VERIFY_SKIP;
    assert(!draw(1) && !calls && attempts==!EXPECT_LAZY);
    g_verify.verdict=JSR_VERIFY_NONE;
    g_verify.flags=JITTER_SHM_FLAG_FLAT;
    assert(!draw(1) && !calls);
    g_verify.flags=0;
    g_verify.candidate=4;
    assert(!draw(1) && !calls);
    g_verify.candidate=0;
    assert(draw(1)==2 && calls==1);
    reset();
    g_jsr_cfg.verify=2;
    assert(draw(0)==0 && attempts==1);
    for (int post=0; post<=1; ++post) {
        reset();
        g_jsr_cfg.post_motion=post;
        for (int count=1; count<8; ++count) {
            g_jsr_history.count=count;
            assert(!draw(0) && !calls && g_verify.need);
        }
        g_jsr_history.count=8;
        assert(draw(1)==2 && calls==1);
        assert(request==(post ? ACC_MOTION : JSR_POST_SHARED_LAYOUT ? ACC_SHARED_LAYOUT : ACC_ORDINARY));
        assert(attempts==!EXPECT_LAZY);
        /* A lost label or a cancelled verification stays spatial. */
        shm_active=0;
        assert(draw(1)==0 && calls==1);
        shm_active=1;
        assert(draw(0)==0 && calls==1 && attempts==!EXPECT_LAZY);
        assert(draw(1)==2 && calls==2);
        busy=1;
        assert(draw(1)==1 && attempts==1);
        busy=0;
        assert(draw(1)==2 && attempts==1);
        g_jsr_cfg.tsr=0;
        assert(draw(1)==1 && attempts==1 && !g_verify.need);
    }
    for (int count=1; count<=8; ++count) {
        reset();
        busy=1;
        g_jsr_history.count=count;
        assert(draw(1)==(count==8));
        assert(attempts==(!EXPECT_LAZY || count==8));
        assert(calls==1 && invalidations==1);
    }
    for (int f=0; f<=4; ++f) {
        reset();
        failure=f;
        refused=1;
        assert(draw(1)==!f && attempts==1);
        assert(draw(1)==!f && attempts==1 && invalidations==2);
        assert(g_temporal_state==(f ? -1 : 1));
        assert(calls==(EXPECT_LAZY || !f));
        assert(draw(1)==!f && attempts==1);
    }
    reset();
    g_acc_prog.state=-1;
    assert(draw(1)==1 && attempts==1 && !calls);
    reset();
    g_temporal_state=-1;
    assert(draw(1)==0 && !attempts && !calls);
    reset();
    assert(draw(0)==0 && attempts==!EXPECT_LAZY);
    g_jsr_cfg.tsr=0;
    assert(draw(1)==1 && attempts==1);
}
"""


def section(text, first, end):
    start = text.index(first)
    return text[start:text.index(end, start)]


def fixture():
    hook = (ROOT / "jitter_sr_hook.h").read_text()
    acc = (ROOT / "jsr_acc.h").read_text()
    return "\n".join([
        STUBS,
        section(acc, "enum { ACC_ORDINARY,", "static int jsr_acc_program_ensure("),
        section(hook, "static int jsr_temporal_ensure(", "/* For spatial Grid alone"),
        "static int draw(int ready) { int hold=JSR_HOLD_NONE, g_jsr_reset_pending=!ready;",
        section(hook, "#if defined(JSR_POST_LAZY_FALLBACK)", "    /* The probe reads"),
        section(hook, "    const int want_acc =", "    if (hold == JSR_HOLD_UNVERIFIED"),
        section(hook, "    const int use_acc = locked", "    /* The cells of this source"),
        CASES,
    ])


class LazyFallback(unittest.TestCase):
    def test_admission_and_fallback(self):
        code = fixture()
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "probe"
            for shared in (0, 1):
                for option in (None, 0, 1, 2):
                    with self.subTest(shared=shared, option=option):
                        defines = [f"-DJSR_POST_SHARED_LAYOUT={shared}", f"-DEXPECT_LAZY={int(option == 1)}"]
                        if option is not None:
                            defines.append(f"-DJSR_POST_LAZY_FALLBACK={option}")
                        subprocess.run([os.environ.get("HOST_CC", "cc"), "-std=gnu11", "-O2", "-Wall",
                                        "-Wextra", "-Werror", *defines, "-I", ROOT, "-I", ROOT.parent / "layer",
                                        "-x", "c", "-", "-lm", "-o", exe],
                                       input=code, text=True, cwd=tmp, check=True)
                        subprocess.run([exe], cwd=tmp, check=True, timeout=10)


if __name__ == "__main__":
    unittest.main()
