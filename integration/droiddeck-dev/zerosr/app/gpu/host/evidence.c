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
    score(-1,0);
    if (!strcmp(argv[1],"unwritten")) {
        memset(real.pixels+96*OUT_W*4,0xcb,OUT_BYTES-96*OUT_W*4);
        score(0,0);
        finish(PASS);
    } else if (!strcmp(argv[1],"unchanged")) score(0,0);
    else if (!strcmp(argv[1],"endpoint")) {
        memset(real.pixels+96*OUT_W*4,80,OUT_BYTES-96*OUT_W*4);
        score(0,0);
        memset(real.pixels+96*OUT_W*4,160,OUT_BYTES-96*OUT_W*4);
        generated.pixels=real.pixels;
        score(1,1);
    } else finish(BAD_ARGS);
    finish(PASS);
}
