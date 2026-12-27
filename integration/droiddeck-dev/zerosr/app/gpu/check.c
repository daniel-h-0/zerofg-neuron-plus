/* Offscreen safety probe. No settings files, app frames, service or presentation. */
#define _GNU_SOURCE
#if defined(__ANDROID__) && (__ANDROID_API__ < 28 || !defined(__aarch64__))
#error "Build the probe for Android arm64 API 28+"
#endif
#define JSR_CONF_PATH ""
#include "effects_chain.c"
#include "framegen_zerofg.h"
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>

enum {
    WIDTH=1280, HEIGHT=720, OUT_W=1920, OUT_H=1080, PADDING=1024,
    IN_BYTES=WIDTH*HEIGHT*4, OUT_BYTES=OUT_W*OUT_H*4,
    STEP=8, SAMPLE_COUNT=OUT_W/STEP*(OUT_H/STEP), TIMEOUT_S=15
};
enum result {
    PASS, BAD_ARGS, TIMEOUT, LOADER, DEVICE, TURNIP, GRID_UNSUPPORTED,
    VULKAN, ALLOCATION, FENCE_TIMEOUT, GUARD, GRID_CONTENT,
    FG_UNSUPPORTED, FG_ENGINE, FG_CONTENT
};
static struct {
    unsigned turnip, api, driver, grid, fg, backend, samples, changed, mid, left, right;
} stats;
static volatile sig_atomic_t report_fd = STDOUT_FILENO;
static volatile sig_atomic_t requested_turnip;
static uint64_t started;

/* The watchdog avoids formatting and all potentially held process locks. */
static void timeout_handler(int sig) {
    (void)sig;
#define DEADLINE(request) \
    "{\"v\":1,\"code\":2,\"turnip\":" request ",\"api\":0,\"driver\":0,\"grid\":0,\"fg\":0," \
    "\"backend\":0,\"samples\":0,\"changed\":0,\"mid\":0,\"left\":0,\"right\":0,\"ms\":15000}\n"
    static const char normal[] = DEADLINE("0"), turnip[] = DEADLINE("1");
#undef DEADLINE
    ssize_t ignored = write(report_fd, requested_turnip ? turnip : normal, sizeof normal-1);
    (void)ignored;
    _exit(TIMEOUT);
}
static _Noreturn void finish(enum result code) {
    char line[384];
    const unsigned ms = (unsigned)((jsr_now_ns()-started)/1000000);
    int n = snprintf(line, sizeof line,
        "{\"v\":1,\"code\":%d,\"turnip\":%u,\"api\":%u,\"driver\":%u,\"grid\":%u,\"fg\":%u,"
        "\"backend\":%u,\"samples\":%u,\"changed\":%u,\"mid\":%u,\"left\":%u,\"right\":%u,\"ms\":%u}\n",
        (int)code, stats.turnip, stats.api, stats.driver, stats.grid, stats.fg, stats.backend,
        stats.samples, stats.changed, stats.mid, stats.left, stats.right, ms);
    alarm(0);
    if (n <= 0 || n >= (int)sizeof line || write(report_fd,line,(size_t)n) != n) _exit(LOADER);
    _exit(code);
}
#define NEED(expr,err) do { if (!(expr)) finish(err); } while(0)
static void checked(VkResult r) {
    if (r == VK_ERROR_OUT_OF_DEVICE_MEMORY || r == VK_ERROR_OUT_OF_HOST_MEMORY) finish(ALLOCATION);
    if (r == VK_TIMEOUT) finish(FENCE_TIMEOUT);
    NEED(r == VK_SUCCESS, VULKAN);
}

/* No asynchronous presenter, compositor, service, ledger or side-channel files. */
void droiddeck_log(const char *tag,const char *fmt,...) { (void)tag; (void)fmt; }
int vkp_completion_unknown(void) { return 0; }
int vkp_framegen_wait_idle(void) { checked(g_vk.DeviceWaitIdle(g_dev)); return 1; }
void vkp_queue_settle(void) { /* Single flight. Each submission waits on its own fence. */ }
uint64_t vkp_queue_mark(void) { return 0; }
void blendp_forget_image(VkImage image) { (void)image; }
const char *vkp_gpu_name(void) { return "offscreen"; }
int vkp_framegen_queues(void) { return 0; }
int vkp_framegen_lsfg_npu(void) { return 0; }
int vkp_pass_can_queue(void) { return 0; }
int vkp_pass_wait_source(VkCommandBuffer cmd, VkSemaphore sem, uint64_t value, uint64_t *reader) {
    (void)cmd; (void)sem; (void)value; (void)reader; return 0;
}
VkFence vkp_pass_fold_now(VkCommandBuffer cmd, void (*motion)(VkCommandBuffer)) {
    (void)cmd; (void)motion; abort();
}
VkCommandBuffer vkp_pass_fold(VkCommandBuffer cmd) { return cmd; }
int fge_neuron_conf_mode(void) { return FGE_FG_GPU; }
int fge_neuron_accepts_size(uint32_t w, uint32_t h) { (void)w; (void)h; return 1; }
int fge_neuron_can_pair(void) { return 1; }
int fge_dsp_begin(void) { finish(GRID_UNSUPPORTED); }
void fge_dsp_retire(int fd) { (void)fd; finish(GRID_UNSUPPORTED); }
void fge_dsp_end(void) { finish(GRID_UNSUPPORTED); }
void sc_layer_cadence_info(int64_t *gap_ns, int *group_frames) { *gap_ns=0; *group_frames=0; }

static VkInstance instance;
static VkQueue queue;
static VkCommandPool pool;
static VkCommandBuffer cmd;
static VkFence fence;
static struct jsr_img scene, midpoint;
static int can_generate;
static void setup(void) {
    PFN_vkGetInstanceProcAddr gipa = vk_loader_gipa();
    PFN_vkEnumerateInstanceVersion version = (PFN_vkEnumerateInstanceVersion)gipa(NULL,"vkEnumerateInstanceVersion");
    uint32_t api=0;
    NEED(version && version(&api)==VK_SUCCESS && api>=VK_API_VERSION_1_1,DEVICE);
    if (api > VK_API_VERSION_1_3) api=VK_API_VERSION_1_3;
    VkApplicationInfo app = {.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO,.apiVersion=api,
        .pApplicationName="ZeroGpuCheck"};
    VkInstanceCreateInfo ci = {.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,.pApplicationInfo=&app};
    checked(g_vk.CreateInstance(&ci,NULL,&instance));
    vk_loader_load_instance(instance);
    NEED(g_vk.DestroyInstance && g_vk.EnumeratePhysicalDevices && g_vk.GetPhysicalDeviceProperties &&
         g_vk.GetPhysicalDeviceProperties2 && g_vk.GetPhysicalDeviceMemoryProperties &&
         g_vk.GetPhysicalDeviceQueueFamilyProperties && g_vk.CreateDevice && g_vk.GetDeviceProcAddr,LOADER);
    VkPhysicalDevice devices[16];
    uint32_t n=16;
    checked(g_vk.EnumeratePhysicalDevices(instance,&n,devices));
    NEED(n>0,DEVICE);
    VkPhysicalDevice pd=devices[0];
    VkPhysicalDeviceProperties props;
    g_vk.GetPhysicalDeviceProperties(pd,&props);
    if (props.apiVersion<api) api=props.apiVersion;
    stats.api=10*VK_API_VERSION_MAJOR(api)+VK_API_VERSION_MINOR(api);
    NEED(api>=VK_API_VERSION_1_1,DEVICE);
    if (api>=VK_API_VERSION_1_2) {
        VkPhysicalDeviceDriverProperties driver = {.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
        VkPhysicalDeviceProperties2 prop = {.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,.pNext=&driver};
        g_vk.GetPhysicalDeviceProperties2(pd,&prop);
        stats.driver=driver.driverID;
    }
    NEED(!stats.turnip || stats.driver==VK_DRIVER_ID_MESA_TURNIP,TURNIP);
    VkQueueFamilyProperties families[64];
    uint32_t count=64, family=0;
    g_vk.GetPhysicalDeviceQueueFamilyProperties(pd,&count,families);
    NEED(count<=sizeof families/sizeof *families,DEVICE);
    const VkQueueFlags flags=VK_QUEUE_GRAPHICS_BIT|VK_QUEUE_COMPUTE_BIT;
    while (family<count && (!families[family].queueCount || (families[family].queueFlags & flags)!=flags)) ++family;
    NEED(family<count,DEVICE);
    PFN_vkGetPhysicalDeviceFeatures2 query=(PFN_vkGetPhysicalDeviceFeatures2)gipa(instance,"vkGetPhysicalDeviceFeatures2");
    NEED(query,DEVICE);
    VkPhysicalDeviceSynchronization2Features sync={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES};
    VkPhysicalDeviceFeatures2 have={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
        .pNext=api>=VK_API_VERSION_1_3?&sync:NULL};
    query(pd,&have);
    NEED(have.features.shaderStorageImageExtendedFormats,GRID_UNSUPPORTED);
    can_generate=api>=VK_API_VERSION_1_3 && sync.synchronization2;
    VkPhysicalDeviceFeatures2 enable={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
        .features.shaderStorageImageExtendedFormats=VK_TRUE,.pNext=can_generate?&sync:NULL};
    float priority=1.0f;
    VkDeviceQueueCreateInfo q={.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex=family,.queueCount=1,.pQueuePriorities=&priority};
    VkDeviceCreateInfo di={.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.pNext=&enable,
        .queueCreateInfoCount=1,.pQueueCreateInfos=&q};
    VkDevice dev;
    checked(g_vk.CreateDevice(pd,&di,NULL,&dev));
    vk_loader_load_device(dev);
    NEED(g_vk.GetDeviceQueue,LOADER);
    g_vk.GetDeviceQueue(dev,family,0,&queue);
    VkPhysicalDeviceMemoryProperties memory;
    g_vk.GetPhysicalDeviceMemoryProperties(pd,&memory);
    vkp_effects_bind_device(dev,pd,&memory);
    vkp_effects_device_features(&enable);
    zfg_device_ready(gipa,instance,pd,dev,api,can_generate,1);

    VkCommandPoolCreateInfo pc={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,.queueFamilyIndex=family};
    checked(g_vk.CreateCommandPool(dev,&pc,NULL,&pool));
    VkCommandBufferAllocateInfo ai={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool=pool,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
    checked(g_vk.AllocateCommandBuffers(dev,&ai,&cmd));
    VkFenceCreateInfo fi={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    checked(g_vk.CreateFence(dev,&fi,NULL,&fence));
    const VkImageUsageFlags use=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
    NEED(!jsr_img_create(&scene,WIDTH,HEIGHT,FX_FORMAT,use),ALLOCATION);
    NEED(!objects_ensure(),GRID_UNSUPPORTED);
    NEED(!scene_ensure(scene.img,WIDTH,HEIGHT),ALLOCATION);
    NEED(!target_ensure(&g_t[0],OUT_W,OUT_H,FX_TARGET_USAGE,"offscreen"),ALLOCATION);
    g_jsr_cfg.enable=1;
    g_jsr_cfg.temporal=0;
    g_jsr_cfg.auto_skip_taa=0;
    g_jsr_cfg.grid_mode=JSR_GRID_LITE;
}

struct guarded {
    VkBuffer buffer;
    VkDeviceMemory memory;
    uint8_t *pixels;
    size_t size;
};
static struct guarded upload, real, generated;
static void create_guarded(struct guarded *b, size_t bytes, VkBufferUsageFlags use) {
    uint8_t *base=host_buffer(bytes+2*PADDING,use,&b->buffer,&b->memory);
    NEED(base,ALLOCATION);
    b->pixels=base+PADDING;
    b->size=bytes;
    memset(base,0x5A,PADDING);
    memset(b->pixels+bytes,0xA5,PADDING);
}
static void verify_guards(const struct guarded *b) {
    for (int i=0; i<PADDING; ++i)
        NEED(b->pixels[i-PADDING]==0x5A && b->pixels[b->size+i]==0xA5,GUARD);
}
static void free_guarded(struct guarded *b) {
    if (!b->pixels) return;
    g_vk.UnmapMemory(g_dev,b->memory);
    g_vk.DestroyBuffer(g_dev,b->buffer,NULL);
    g_vk.FreeMemory(g_dev,b->memory,NULL);
}

/* Translating deterministic color texture with isolated high-frequency edges.
 * Eight source texels are 12 output texels, giving an exact 6-texel midpoint.
 * The flat swatches let us reject a channel swap or a uniform output. */
static void fill(int frame) {
    uint8_t *p=upload.pixels;
    for (int y=0; y<HEIGHT; ++y) for (int x=0; x<WIDTH; ++x) {
        unsigned u=(unsigned)(x+64-8*frame), v=(unsigned)y;
        unsigned key=(u/23)*0x85ebca6bu+(v/17)*0xc2b2ae35u;
        key=(key^(key>>16))*0x7feb352du;
        unsigned fine=((u^v)&4u)?15u:0u;
        for (int c=0; c<3; ++c)
            *p++=y<48 ? ((3*x/WIDTH)==c?210:40) : 24+((key>>(c*8))&191u)+fine;
        *p++=255;
    }
}
static unsigned distance3(const unsigned char *a,const unsigned char *b) {
    return abs(a[0]-b[0])+abs(a[1]-b[1])+abs(a[2]-b[2]);
}
static int swatches(const uint8_t *p) {
    for (int c=0; c<3; ++c) {
        const uint8_t *q=p+4*(OUT_W*32+OUT_W*(2*c+1)/6);
        if (q[c]<170 || q[(c+1)%3]>80 || q[(c+2)%3]>80) return 0;
    }
    return 1;
}
static unsigned mae100(uint64_t total,unsigned n) {
    return (unsigned)((100*total+n*3/2)/(n*3));
}
/* A fence alone does not prove the driver wrote this readback. The fixture
 * produces opaque RGB and cannot contain the four-byte sentinel. */
static int unwritten(const uint8_t *p) {
    return p[0]==0xcb && p[1]==0xcb && p[2]==0xcb && p[3]==0xcb;
}
static void score_grid(int frame, int have_fg, int step) {
    /* Keep a sparse sample of B for the next A. Never keep or export a capture. */
    static uint8_t previous[SAMPLE_COUNT][3], half[SAMPLE_COUNT][3];
    unsigned n=0, changed=0, interior=0;
    uint64_t left=0,right=0,mid=0;
    NEED(swatches(real.pixels),GRID_CONTENT);
    if (have_fg) NEED(swatches(generated.pixels),FG_CONTENT);
    NEED(step>0 && step<=OUT_H,GUARD);
    for (int y=step/2; y<OUT_H; y+=step) for (int x=step/2; x<OUT_W; x+=step,++n) {
        NEED(n<SAMPLE_COUNT,GUARD);
        const int offset=(y*OUT_W+x)*4;
        const uint8_t *b=real.pixels+offset;
        NEED(!unwritten(b),GRID_CONTENT);
        if (have_fg) NEED(!unwritten(generated.pixels+offset),FG_CONTENT);
        if (distance3(b,previous[n])>0) ++changed;
        if (have_fg && x>=32 && x<OUT_W-32 && y>=96 && y<OUT_H-32) {
            const uint8_t *out=generated.pixels+offset;
            left+=distance3(out,previous[n]);
            right+=distance3(out,b);
            mid+=distance3(out,half[n]);
            ++interior;
        }
        memcpy(previous[n],b,3);
        if (x>=6) memcpy(half[n],b-6*4,3);
    }
    NEED(n==SAMPLE_COUNT,GUARD);
    if (frame<0) return;
    if (!frame) {
        stats.samples=n;
        stats.changed=changed;
        NEED(changed>=n/100,GRID_CONTENT);
    } else NEED(changed>=n/4,GRID_CONTENT);
    ++stats.grid;
    if (have_fg) {
        NEED(interior>0,GUARD);
        stats.left=mae100(left,interior);
        stats.right=mae100(right,interior);
        stats.mid=mae100(mid,interior);
        NEED(stats.left>250 && stats.right>250 && stats.mid<stats.left && stats.mid<stats.right,FG_CONTENT);
        ++stats.fg;
    }
}
static void transition(VkImage image,VkImageLayout from,VkImageLayout to) {
    const VkAccessFlags rw=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
    barrier(cmd,image,from,to,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,from==VK_IMAGE_LAYOUT_UNDEFINED?0:rw,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,rw);
}
static void start_fg(void) {
    NEED(can_generate && zfg_caps_ok() && zfg_format_ok(FX_FORMAT),FG_UNSUPPORTED);
    NEED(zfg_start(),FG_ENGINE);
    zfg_configure(2,120);
    const float phase=0.5f;
    zfg_set_phases(&phase,1);
    NEED(zfg_prepare(OUT_W,OUT_H,FX_FORMAT),FG_ENGINE);
    stats.backend=!strcmp(zfg_backend_name(),"Compat")?2:1;
    const VkImageUsageFlags use=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|
        VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_STORAGE_BIT;
    NEED(!jsr_img_create(&midpoint,OUT_W,OUT_H,FX_FORMAT,use),ALLOCATION);
    create_guarded(&generated,OUT_BYTES,VK_BUFFER_USAGE_TRANSFER_DST_BIT);
}
static void draw(int frame,int use_fg,int expected_model) {
    const int generate=frame>0 && use_fg;
    fill(frame<0?0:frame);
    memset(real.pixels,0xcb,OUT_BYTES);
    if (generate) memset(generated.pixels,0xcb,OUT_BYTES);
    checked(g_vk.ResetCommandBuffer(cmd,0));
    VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    checked(g_vk.BeginCommandBuffer(cmd,&begin));
    VkBufferImageCopy cp={.bufferOffset=PADDING,.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},
        .imageExtent={WIDTH,HEIGHT,1}};
    transition(scene.img,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    g_vk.CmdCopyBufferToImage(cmd,upload.buffer,scene.img,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&cp);
    int side=0, locked=0;
    const uint64_t before=g_jsr_frames_grid;
    g_jsr_cfg.grid_str=frame<0?0.0f:1.0f;
    struct fx_target *dst=&g_t[0];
    /* Call the actual DD Grid recorder, bypassing only the configuration file,
     * unrelated screen filters and optional dump/presenter logic. */
    NEED(!jsr_run(&cmd,scene.img,WIDTH,HEIGHT,OUT_W,OUT_H,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                  dst,NULL,&locked,&side,NULL,NULL,NULL,NULL),GRID_UNSUPPORTED);
    NEED(!locked && side==3 && g_jsr_grid_cached==expected_model &&
         g_hd15_pipe && g_jsr_frames_grid==before+1,GRID_UNSUPPORTED);
    transition(dst->img,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL);
    if (use_fg) {
        zfg_process(cmd,dst->img,dst->view,OUT_W,OUT_H,FX_FORMAT,frame+1,generate);
        if (generate) {
            transition(midpoint.img,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL);
            zfg_generate(cmd,0,1,midpoint.img,midpoint.view,OUT_W,OUT_H);
            NEED(zfg_group_complete(1),FG_CONTENT);
            transition(midpoint.img,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        }
    }
    transition(dst->img,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    cp.imageExtent=(VkExtent3D){OUT_W,OUT_H,1};
    g_vk.CmdCopyImageToBuffer(cmd,dst->img,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,real.buffer,1,&cp);
    if (generate) g_vk.CmdCopyImageToBuffer(cmd,midpoint.img,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,generated.buffer,1,&cp);
    VkMemoryBarrier host={.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT,.dstAccessMask=VK_ACCESS_HOST_READ_BIT};
    g_vk.CmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                            0,1,&host,0,NULL,0,NULL);
    checked(g_vk.EndCommandBuffer(cmd));
    checked(g_vk.ResetFences(g_dev,1,&fence));
    VkSubmitInfo si={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&cmd};
    checked(g_vk.QueueSubmit(queue,1,&si,fence));
    checked(g_vk.WaitForFences(g_dev,1,&fence,VK_TRUE,3000000000ull));
    if (use_fg) zfg_commit_history_update();
    verify_guards(&upload);
    verify_guards(&real);
    if (generate) verify_guards(&generated);
    score_grid(frame,generate,STEP);
}

static void start_watchdog(void) {
    started=jsr_now_ns();
#ifdef __ANDROID__
    /* Use one private descriptor for the protocol. Ignore inherited layer,
     * game and driver options. The spawning app also uses a clean environment. */
    int out=dup(STDOUT_FILENO);
    NEED(out>=0,LOADER);
    report_fd=out;
    int quiet=open("/dev/null",O_WRONLY|O_CLOEXEC);
    NEED(quiet>=0 && dup2(quiet,STDOUT_FILENO)>=0 && dup2(quiet,STDERR_FILENO)>=0,LOADER);
    close(quiet);
    NEED(!clearenv(),LOADER);
    NEED(!setenv("MESA_SHADER_CACHE_DISABLE","true",1),LOADER);
#endif
    struct sigaction action={.sa_handler=timeout_handler};
    sigemptyset(&action.sa_mask);
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set,SIGALRM);
    NEED(!sigaction(SIGALRM,&action,NULL) && !sigprocmask(SIG_UNBLOCK,&set,NULL),LOADER);
    alarm(TIMEOUT_S);
}

static void teardown(void) {
    checked(g_vk.DeviceWaitIdle(g_dev));
    zfg_device_lost();
    scene_release();
    jsr_img_destroy(&scene);
    jsr_img_destroy(&midpoint);
    free_guarded(&generated);
    free_guarded(&real);
    free_guarded(&upload);
    g_vk.DestroyFence(g_dev,fence,NULL);
    g_vk.DestroyCommandPool(g_dev,pool,NULL);
    VkDevice dev=g_dev;
    vkp_effects_destroy();
    g_vk.DestroyDevice(dev,NULL);
    g_vk.DestroyInstance(instance,NULL);
    vk_loader_close();
}

int main(int argc,char **argv) {
    start_watchdog();
    int grid_only=0;
    const char *profile=NULL,*lib=NULL,*hooks=NULL;
    for (int i=1; i<argc; ++i) {
        if (!strcmp(argv[i],"--grid-only") && !grid_only) grid_only=1;
        else if (!strcmp(argv[i],"--turnip") && !profile && i+3<argc) {
            stats.turnip=1;
            profile=argv[++i]; lib=argv[++i]; hooks=argv[++i];
            NEED(*profile && *lib && *hooks,BAD_ARGS);
        } else finish(BAD_ARGS);
    }
    requested_turnip=profile!=NULL;
    NEED(vk_loader_open(profile,lib,hooks)==0,profile?TURNIP:LOADER);
    setup();
    create_guarded(&upload,IN_BYTES,VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    create_guarded(&real,OUT_BYTES,VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    draw(-1,0,GRID_MODEL_15_LITE); /* same texture, zero residual blend */
    const int use_fg=!grid_only && can_generate && zfg_caps_ok() && zfg_format_ok(FX_FORMAT);
    if (use_fg) start_fg();
    for (int i=0;i<3;++i) draw(i,use_fg,GRID_MODEL_15_LITE);
    teardown();
    finish((!grid_only && !use_fg)?FG_UNSUPPORTED:PASS);
}
