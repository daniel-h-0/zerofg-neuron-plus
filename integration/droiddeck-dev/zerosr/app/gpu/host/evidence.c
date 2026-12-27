/* CPU-only negative controls. The Android target has no test switches. */
#define main probe_main
#include "../check.c"
#undef main
#include "../driver_name.h"

int main(int argc,char **argv) {
    start_watchdog();
    NEED(argc==2,BAD_ARGS);
    if (!strcmp(argv[1],"names")) {
        NEED(gpu_driver_name("vulkan.ad08XX.so") && gpu_driver_name("vulkan.ad07xx.so") &&
             gpu_driver_name("libvulkan_freedreno.so"),BAD_ARGS);
        const char *invalid[]={"libvulkan.so","libvulkan_.so","libquest_turnip.so","vulkan.adXXYY.so",
            "vulkan.ad075.so","../libvulkan_freedreno.so","libvulkan_foo/bar.so",
            "libvulkan_:foo.so","vulkan.ad08XX.so.so","libvulkan_a..b.so","libvulkan_\n.so"};
        for (unsigned i=0;i<sizeof invalid/sizeof *invalid;++i) NEED(!gpu_driver_name(invalid[i]),BAD_ARGS);
        finish(PASS);
    }
    if (!strcmp(argv[1],"timeout")) raise(SIGALRM);
    if (!strcmp(argv[1],"turnip-timeout")) {
        requested_turnip=1;
        raise(SIGALRM);
    }
    if (!strcmp(argv[1],"fence")) checked(VK_TIMEOUT);
    if (!strcmp(argv[1],"guard")) {
        uint8_t bytes[PADDING*2+8];
        memset(bytes,0x5a,PADDING);
        memset(bytes+PADDING+8,0xa5,PADDING);
        struct guarded b={.pixels=bytes+PADDING,.size=8};
        verify_guards(&b);
        b.pixels[b.size]=0;
        verify_guards(&b);
        finish(PASS);
    }
    /* Each swatch matches. A featureless Grid or a copy of B must fail on
     * the texture comparisons, even after the fast color test succeeds. */
    real.pixels=calloc(1,OUT_BYTES);
    NEED(real.pixels,ALLOCATION);
    for (int c=0;c<3;++c) real.pixels[4*(32*OUT_W+OUT_W*(2*c+1)/6)+c]=210;
    /* A denser grid would overrun both arrays before a final count check.
     * A sparser grid must fail even on the warmup frame. */
    if (!strcmp(argv[1],"dense")) {
        /* The first excess position is deliberately unwritten. A late guard
         * would report GRID_CONTENT here instead of GUARD. */
        const int step=STEP-1, columns=(OUT_W-1-step/2)/step+1;
        const int x=step/2+(SAMPLE_COUNT%columns)*step, y=step/2+(SAMPLE_COUNT/columns)*step;
        NEED(x<OUT_W && y<OUT_H,BAD_ARGS);
        memset(real.pixels+4*(y*OUT_W+x),0xcb,4);
        score_grid(-1,0,step);
        finish(PASS);
    }
    if (!strcmp(argv[1],"sparse")) {
        score_grid(-1,0,STEP+1);
        finish(PASS);
    }
    score_grid(-1,0,STEP);
    if (!strcmp(argv[1],"unwritten")) {
        memset(real.pixels+96*OUT_W*4,0xcb,OUT_BYTES-96*OUT_W*4);
        score_grid(0,0,STEP);
        finish(PASS);
    } else if (!strcmp(argv[1],"unchanged")) score_grid(0,0,STEP);
    else if (!strcmp(argv[1],"endpoint")) {
        memset(real.pixels+96*OUT_W*4,80,OUT_BYTES-96*OUT_W*4);
        score_grid(0,0,STEP);
        memset(real.pixels+96*OUT_W*4,160,OUT_BYTES-96*OUT_W*4);
        generated.pixels=real.pixels;
        score_grid(1,1,STEP);
    } else finish(BAD_ARGS);
    finish(PASS);
}
