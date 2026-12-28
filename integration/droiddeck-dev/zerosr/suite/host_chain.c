/* Exercise the patched DD effects chain offscreen in a temporary directory.
 * Use host_chain.py, or build ZERO_GRID_RETRY for Android (TURNIP.md). */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <time.h>
#include "zsr_npu_proto.h"

#ifdef ZERO_GRID_RETRY
#define DD_ZERO_REPLAY 1
#define VK_NO_PROTOTYPES
#include "vk_loader.h"
#include <dlfcn.h>
#ifdef __ANDROID__
#include <adrenotools/driver.h>
#endif
#ifdef NDEBUG
#error "The host fixture requires assertions"
#endif

/* Bind the host fixture's raw calls and g_vk to the same driver. */
#define HOST_VK_EXTRA(X) X(GetPhysicalDeviceFeatures) X(GetPhysicalDeviceFeatures2) X(CmdDispatch) \
    X(CmdWaitEvents) X(CreateEvent) X(DestroyEvent) X(GetEventStatus) X(GetFenceStatus) \
    X(InvalidateMappedMemoryRanges) X(ResetEvent) X(SetEvent)
#define DECLARE(n) static PFN_vk##n vk##n;
DECLARE(CreateInstance) VK_INSTANCE_FUNCS(DECLARE) VK_DEVICE_FUNCS(DECLARE) HOST_VK_EXTRA(DECLARE)
#undef DECLARE
static PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
#endif

#define JSR_CONF_PATH "compositor.conf"
/* The standard private ledger. The older cases keep shm=ledger.bin. */
#define JSR_SHM_DEFAULT "receipt.bin"
#ifndef ZERO_GRID_RETRY
#define JSR_FOCUS_PATH "focus.bin"
#endif
static _Atomic uint64_t test_time = 1000000000ull;
static int simulated_time(clockid_t id, struct timespec *ts) {
    if (id != CLOCK_MONOTONIC) return clock_gettime(id, ts);
    const uint64_t ns = test_time;
    *ts = (struct timespec){ns / 1000000000, ns % 1000000000};
    return 0;
}
/* The app rejects a whole record that reports detail without its flag (ZeroLive.upscale). */
#define ZERO_LIVE_METRICS 1
enum { ZERO_HOLD_UNMATCHED = 64 };
static unsigned live_records, live_locked, live_detail;
static void zero_live_sr(unsigned iw, unsigned ih, unsigned ow, unsigned oh,
                         unsigned route, unsigned flags, int grid, int locked, int detail) {
    (void)iw; (void)ih; (void)ow; (void)oh; (void)route; (void)grid;
    assert((!locked || (flags & 2u)) && (!detail || (locked && (flags & 16u))));
    ++live_records;
    live_locked += locked != 0;
    live_detail += detail != 0;
}
static void zero_live_hold(unsigned hold, unsigned verdict, unsigned low, unsigned game) {
    (void)hold; (void)verdict; (void)low; (void)game;
}
#define clock_gettime simulated_time
static struct zsr_npu_client *feature_client(uint32_t, uint32_t, uint32_t, uint32_t);
#define zsr_npu_open_cells feature_client
#include "effects_chain.c"
#undef zsr_npu_open_cells
#undef clock_gettime
#include "zero_fold.h"
#include "../npu_sr/grid_q8.h"
struct vk_api g_vk;
#ifdef ZSR_KNOT_BUFFER
#include "host_packet.h"
#endif
static int fg_mode = FGE_FG_OFF;
static int unbound_input;
static int can_pair = 1;
static VkQueue queue;
static VkCommandBuffer single;
static VkCommandPool fold_pool;
static struct zero_fold_slot fold_slot;
static struct zero_fold_pass split;
static VkFence full;
static VkEvent hold_resolve;
static unsigned early_reads, early_logs;
static VkBuffer readback, patterned;
enum { DISPLAY_DIRECT=-1, DISPLAY_GENERATED=-2 };
static VkDeviceMemory readback_mem;
static unsigned char *output;
static struct jsr_img scene;
static unsigned checks;
static VkBuffer phase_pixels;
static VkDeviceSize phase_offset;

#define OK(call) do { VkResult result_=(call); if (result_ != VK_SUCCESS) { \
    fprintf(stderr, "Vulkan error %d at line %d\n", result_, __LINE__); abort(); } } while(0)

void droiddeck_log(const char *tag, const char *fmt, ...) {
    if (!strncmp(fmt,"ZeroSR early_fold active",24)) ++early_logs;
    va_list args;
    va_start(args, fmt);
    fprintf(stderr, "%s: ", tag);
    vfprintf(stderr, fmt, args);
    fputc('\n', stderr);
    va_end(args);
}
static int framegen_waits;
int vkp_framegen_wait_idle(void) { ++framegen_waits; OK(vkDeviceWaitIdle(g_dev)); return 1; }
void vkp_queue_settle(void) { OK(vkQueueWaitIdle(queue)); }
int vkp_completion_unknown(void) { return 0; }
uint64_t vkp_queue_mark(void) { return 0; }
void blendp_forget_image(VkImage image) { (void)image; }
const char *vkp_gpu_name(void) { return "host replay"; }
int vkp_framegen_queues(void) { return 0; }
int vkp_framegen_lsfg_npu(void) { return 0; }
int vkp_pass_can_queue(void) { return fg_mode == FGE_FG_NEURON; }
int fge_neuron_conf_mode(void) { return fg_mode; }
static int accept_canvas = 1;
int fge_neuron_accepts_size(uint32_t w, uint32_t h) {
    assert(w && h);
    return accept_canvas;
}
int fge_neuron_can_pair(void) { return can_pair; }
/* Only the packed current-source fixture has a private socket pair. */
static atomic_int feature_lease;
int fge_dsp_begin(void) { return atomic_load(&feature_lease); }
void fge_dsp_retire(int fd) { (void)fd; abort(); }
void fge_dsp_end(void) { assert(atomic_load(&feature_lease)); }

int vkp_pass_wait_source(VkCommandBuffer cmd, VkSemaphore sem, uint64_t value, uint64_t *reader) {
    /* draw() retires each tail before recording the next one. */
    return zero_fold_wait(&split,cmd,sem,value,value,reader);
}
/* Change the ledger after submission but before the presenter or
 * current-source fold acknowledges it. */
static void (*before_submitted)(void);
static uint64_t last_display;

VkFence vkp_pass_fold_now(VkCommandBuffer cmd, void (*motion)(VkCommandBuffer)) {
    int submitted=0;
    assert(cmd==split.tail && split.first==single);
    OK(zero_fold_kick(g_dev,queue,fold_pool,&fold_slot,&split,&submitted,motion));
    /* Freeze the simulated clock while software Vulkan runs the prefix. */
    OK(vkWaitForFences(g_dev,1,&split.ready,VK_TRUE,1000000000ull));
    if (before_submitted) before_submitted();
    return split.ready;
}
VkCommandBuffer vkp_pass_fold(VkCommandBuffer cmd) {
    assert(cmd == single && !split.first);
    VkCommandBuffer tail = zero_fold_begin(g_dev,fold_pool,&fold_slot,full,&split,cmd);
    assert(split.first == cmd && tail == split.tail && tail != cmd);
    if (g_jsr_cfg.same_source) return tail;
    OK(vkResetEvent(g_dev,hold_resolve));
    vkCmdWaitEvents(tail,1,&hold_resolve,VK_PIPELINE_STAGE_HOST_BIT,
                    VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,NULL,0,NULL,0,NULL);
    return tail;
}

static void settings(const char *grid, const char *extra) {
    FILE *file = fopen(JSR_CONF_PATH, "w");
    assert(file);
    fprintf(file, "enable=1\ngrid=%s\nshm=ledger.bin\nauto_skip_taa=0\ntemporal_detail=0\n%s\n", grid, extra);
    assert(!fclose(file));
    g_jsr_last_poll_ns = 0;
    g_jsr_conf_size = -1;
    vkp_effects_sync();
}

static void phase_at(int frame, int width, int height) {
    static struct jitter_shm_state s = {.magic = JITTER_SHM_MAGIC, .version = JITTER_SHM_VERSION,
        .mode = 2, .pattern = 1, .game_pid = 71, .target_w = 128, .target_h = 80,
        .flags = JITTER_SHM_FLAG_ACTIVE};
    const int x[]={-2,6,-6,2}, y[]={-6,-2,2,6};
    s.target_w = width;
    s.target_h = height;
    s.head_frame_idx = frame;
    s.seq_begin = s.seq_end = 2*(frame+1);
    s.slots[frame % JITTER_SHM_RING] = (struct jitter_shm_slot){frame, test_time, frame%4,
        4, x[frame%4], y[frame%4], 1, 80};
    FILE *file = fopen("ledger.bin","wb");
    assert(file && fwrite(&s,1,sizeof(s),file)==sizeof(s) && !fclose(file));
}

static void phase(int frame) { phase_at(frame,128,80); }

static void record(VkCommandBuffer cmd, int w, int h, int ow, int oh, int value,
                   int expected_grid, VkEvent gate, VkDeviceSize offset) {
    if (scene.w != w || scene.h != h) {
        jsr_img_destroy(&scene);
        VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
            VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        assert(jsr_img_create(&scene, w, h, FX_FORMAT, usage) == 0);
    }
    test_time += 16666667;
    OK(vkResetCommandBuffer(cmd,0));
    VkCommandBufferBeginInfo begin = {.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    OK(vkBeginCommandBuffer(cmd,&begin));
    if (gate) {
        /* Mark the boundary between two submissions reusing the test scene.
         * Host events hold each resolve until the test releases its reader. */
        vkCmdWaitEvents(cmd,1,&gate,VK_PIPELINE_STAGE_HOST_BIT,
                        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,NULL,0,NULL,0,NULL);
        VkMemoryBarrier prior={.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .srcAccessMask=VK_ACCESS_MEMORY_WRITE_BIT,
            .dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT};
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,1,&prior,0,NULL,0,NULL);
    }
    vkp_effects_input_begin(unbound_input ? VK_NULL_HANDLE : cmd,fg_mode != FGE_FG_OFF);
    barrier(cmd,scene.img,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,0,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT);
    const float v = (float)value / 255.f;
    VkClearColorValue color = {.float32 = {v,v,v,1.f}};
    VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    if (phase_pixels || patterned) {
        assert(!(phase_pixels && patterned));
        VkBufferImageCopy upload = {.bufferOffset=phase_pixels ? phase_offset : 0,
            .imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, .imageExtent={w,h,1}};
        vkCmdCopyBufferToImage(cmd,phase_pixels ? phase_pixels : patterned,scene.img,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&upload);
    } else vkCmdClearColorImage(cmd,scene.img,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&color,1,&all);
    int rw=0,rh=0;
    uint64_t prior = g_jsr_frames_run, uses = g_jsr_frames_grid;
    VkImage real;
#ifdef ZERO_DISPLAY_FILTER
    if (expected_grid==DISPLAY_GENERATED) {
        barrier(cmd,scene.img,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL,
                VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_ACCESS_MEMORY_READ_BIT);
        real=vkp_effects_run_generated(cmd,scene.img,w,h,ow,oh,0,&rw,&rh);
        assert(real && real!=scene.img);
        barrier(cmd,real,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_ACCESS_MEMORY_WRITE_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_READ_BIT);
    } else
#endif
    real=vkp_effects_run(cmd,scene.img,w,h,ow,oh,&rw,&rh);
    if (split.tail) cmd = split.tail;
    assert(real && rw==ow && rh==oh && g_jsr_frames_run==prior+(expected_grid>=0));
    assert(g_jsr_frames_grid==uses+(g_async_draw || expected_grid<0 ? 0 : expected_grid));
    VkBufferImageCopy cp={.bufferOffset=offset,.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},
        .imageExtent={ow,oh,1}};
    vkCmdCopyImageToBuffer(cmd,real,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback,1,&cp);
    VkMemoryBarrier host={.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER,.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask=VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&host,0,NULL,0,NULL);
    if (!split.tail) OK(vkEndCommandBuffer(cmd));
    ++checks;
}

static void complete(VkCommandBuffer cmd, uint64_t ticket) {
    if (ticket) jsr_pair_complete(ticket,1,16666667);
    vkp_effects_input_complete(cmd);
    pthread_mutex_lock(&g_npu_mu);
    while(g_npu_req_pending) pthread_cond_wait(&g_npu_done_cv,&g_npu_mu);
    pthread_mutex_unlock(&g_npu_mu);
}

static const uint8_t *read_fold(uint64_t ticket) {
    assert(ticket);
    const int slot = ticket & 1;
    const uint8_t *bytes = g_npu_in_ptr[slot];
    assert(bytes);
    if (g_npu_in_invalidate[slot]) {
        const VkMappedMemoryRange r={.sType=VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
            .memory=g_npu_in_mem[slot],.size=VK_WHOLE_SIZE};
        OK(vkInvalidateMappedMemoryRanges(g_dev,1,&r));
    }
    return bytes;
}

static int draw(int w, int h, int ow, int oh, int value, int expected_grid) {
    assert(!split.first);
    record(single,w,h,ow,oh,value,expected_grid,VK_NULL_HANDLE,0);
    uint64_t display = 0;
    if (split.sent) {
        assert(g_npu_same && split.sent==1 && !!split.host_signal==!!g_async_draw);
        int unsettled=0;
        OK(zero_fold_submit(g_dev,queue,&split,full,&unsettled));
        vkp_effects_input_submitted(single);
        assert(!jsr_pair_claim(split.tail,&display) && display==g_npu_source);
        OK(vkWaitForFences(g_dev,1,&full,VK_TRUE,1000000000ull));
        OK(vkp_effects_source_drain());
        jsr_source_collect();
        assert((g_npu_uploaded==display)==expected_grid);
        complete(split.tail,0);
        split=(struct zero_fold_pass){0};
    } else if (split.tail) {
        int unsettled = 0;
        OK(zero_fold_submit(g_dev,queue,&split,full,&unsettled));
        vkp_effects_input_submitted(single); /* As vkp_pass_queue_neuron does. */
        assert(unsettled && !jsr_pair_claim(single,&display));
        uint64_t ticket = jsr_pair_claim(split.tail,&display);
        assert(ticket && !jsr_pair_claim(split.tail,&display));
        OK(vkWaitForFences(g_dev,1,&split.ready,VK_TRUE,1000000000ull));
        /* The resolve is blocked. Only the current source's input may be
         * read, even if the previous correction was consumed in this draw. */
        assert(vkGetEventStatus(g_dev,hold_resolve)==VK_EVENT_RESET);
        assert(vkGetFenceStatus(g_dev,full)==VK_NOT_READY);
        const uint8_t *bytes = read_fold(ticket);
        for (int i=0;i<w*h;i++) assert(abs(bytes[i]-value)<=1);
        ++early_reads;
        complete(split.tail,ticket);
        OK(vkSetEvent(g_dev,hold_resolve));
        OK(vkWaitForFences(g_dev,1,&full,VK_TRUE,1000000000ull));
        split=(struct zero_fold_pass){0};
    } else {
        VkSubmitInfo si={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,
            .commandBufferCount=1,.pCommandBuffers=&single};
        OK(vkQueueSubmit(queue,1,&si,VK_NULL_HANDLE));
        if (before_submitted) before_submitted();
        vkp_effects_input_submitted(single);
        uint64_t ticket = fg_mode == FGE_FG_NEURON ? jsr_pair_claim(single,&display) : 0;
        OK(vkQueueWaitIdle(queue));
        complete(single,ticket);
    }
    last_display = display;
    return output[(oh/2*ow + ow/2)*4];
}

static void fill_features(uint8_t *dest,int w,int h) {
    /* Distinguish both channel banks and every row including odd tails. */
    for (int y=0; y<h; ++y) for (int x=0; x<w; ++x)
        for (int c=0; c<8; ++c) dest[8*(y*w+x)+c] = 10+(83*x+37*y+53*c)%89;
}

/* Use the exact CPU publication format to check the source selected by
 * the shader. A real network's correction would vary with the scene. */
static int knot_value(int i,int j);
static void publish_correction(int wrong_source, int wrong_time) {
    assert(g_npu_thr_alive && !g_npu_req_pending && g_npu_delay.pending.source);
    pthread_mutex_lock(&g_npu_mu);
    g_npu_out_ready_idx = 1 - g_npu_out_ready_idx;
    g_npu_out_iw = g_npu_buf_iw; g_npu_out_ih = g_npu_buf_ih;
    g_npu_out_ow = g_npu_buf_ow; g_npu_out_oh = g_npu_buf_oh;
    g_npu_out_side = jsr_npu_want_side(g_npu_out_iw, g_npu_out_ih, g_npu_out_ow, g_npu_out_oh);
    uint8_t *dest = g_npu_out_ptr[g_npu_out_ready_idx];
    if (g_npu_out_side == ZSR_KNOTS) {
        for (int y=0; y<g_npu_out_ih; ++y) for (int x=0; x<g_npu_out_iw; ++x)
            for (int c=0; c<4; ++c)
                *dest++ = 128 + knot_value(2*x+(c&1),2*y+(c>>1));
    } else if (g_npu_out_side == ZSR_FEATURES) fill_features(dest,g_npu_out_iw,g_npu_out_ih);
    else memset(dest, 160, 1920*1080);
    g_npu_out_source = g_npu_delay.pending.source - wrong_source;
    g_npu_out_ns = g_npu_delay.pending.time - wrong_time;
    g_npu_out_valid = 1;
    pthread_mutex_unlock(&g_npu_mu);
}

static unsigned folds;

static void VKAPI_CALL count_folds(VkCommandBuffer command, uint32_t x, uint32_t y, uint32_t z) {
    ++folds;
    vkCmdDispatch(command,x,y,z);
}

/* A negotiating Neuron worker cannot own a queued SR completion. The
 * compositor must keep presenting the current source until pairing works. */
static void test_pair_refusal(int grid_supported) {
    const int w = grid_supported ? 1280 : 960, h = grid_supported ? 720 : 540;
    fg_mode = FGE_FG_NEURON;
    can_pair = 0;
    const unsigned prior = early_reads;
    const unsigned logs = early_logs;
    settings("npu","temporal=0\nearly_fold=1");
    assert(g_jsr_cfg.early_fold);
    assert(abs(draw(w,h,1920,1080,55,0)-55)<=1);
    assert(g_npu_thr_alive && g_npu_paired && !g_npu_delay.pending.source);
    PFN_vkCmdDispatch original = g_vk_cmd_dispatch;
    g_vk_cmd_dispatch = count_folds;
    folds = 0;
    assert(abs(draw(w,h,1920,1080,100,0)-100)<=1);
    assert(!folds && !g_npu_delay.display.source && !g_npu_delay.pending.source);

    can_pair = 1;
    assert(abs(draw(w,h,1920,1080,70,0)-70)<=1);
    assert(folds==1 && g_npu_delay.pending.source);
    assert(early_reads==prior+1 && early_logs==logs+1);
    publish_correction(0,0);
    settings("npu","temporal=0\nearly_fold=0");
    assert(!g_jsr_cfg.early_fold);
    assert(abs(draw(w,h,1920,1080,120,1)-100)<=2);
    assert(folds==2 && early_reads==prior+1);
    publish_correction(0,0);
    settings("npu","temporal=0\nearly_fold=1");
    assert(abs(draw(w,h,1920,1080,135,1)-150)<=2);
    assert(folds==3 && early_reads==prior+2);
    publish_correction(0,0);
    can_pair = 0;
    assert(abs(draw(w,h,1920,1080,155,0)-155)<=1);
    assert(folds==3 && !g_npu_delay.pending.source && !g_npu_delay.display.source);
    assert(!g_npu_recorded && !g_npu_command && !g_npu_uploaded);
    can_pair = 1;
    assert(abs(draw(w,h,1920,1080,90,0)-90)<=1);
    assert(folds==4 && early_reads==prior+3 && early_logs==logs+2 && g_npu_delay.pending.source);
    g_vk_cmd_dispatch = original;
    fg_mode = FGE_FG_OFF;
    settings("off","temporal=0");
    assert(!g_jsr_cfg.early_fold);
    draw(128,80,192,120,75,0);
    assert(!g_npu_thr_alive);
}

static PFN_vkMapMemory original_map;
static unsigned probe_map_calls;

static VkResult VKAPI_CALL fail_second_mapping(VkDevice device, VkDeviceMemory memory,
        VkDeviceSize offset, VkDeviceSize size, VkMemoryMapFlags flags, void **data) {
    if (++probe_map_calls == 2) return VK_ERROR_MEMORY_MAP_FAILED;
    return original_map(device,memory,offset,size,flags,data);
}

static VkResult VKAPI_CALL reject_module(VkDevice device, const VkShaderModuleCreateInfo *info,
        const VkAllocationCallbacks *allocator, VkShaderModule *module) {
    (void)device; (void)info; (void)allocator;
    *module = VK_NULL_HANDLE;
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
}

#include "host_motion.h"

static int scene_blits, scene_refused;
static void VKAPI_CALL trace_blit(VkCommandBuffer cmd, VkImage src, VkImageLayout src_layout,
        VkImage dst, VkImageLayout dst_layout, uint32_t count, const VkImageBlit *blit, VkFilter filter) {
    if (src == scene.img && dst == g_jsr_hist[g_jsr_head].img) ++scene_blits;
    vkCmdBlitImage(cmd,src,src_layout,dst,dst_layout,count,blit,filter);
}

static VkResult VKAPI_CALL refuse_scene_layout(VkDevice dev, const VkPipelineLayoutCreateInfo *ci,
        const VkAllocationCallbacks *alloc, VkPipelineLayout *layout) {
    if (ci->setLayoutCount == 2 && ci->pSetLayouts[0] == g_jsr_dsl && ci->pSetLayouts[1] == g_grid_src_dsl) {
        ++scene_refused;
        *layout = (VkPipelineLayout)(uintptr_t)1;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    return vkCreatePipelineLayout(dev,ci,alloc,layout);
}

static int draw_scene(int ow, int oh, int value, int grid, int expect_copy) {
    const int before = scene_blits;
    const int result = draw(128,80,ow,oh,value,grid);
    assert(scene_blits==before+expect_copy);
    return result;
}

static void test_scene(int grid_supported) {
    settings("lite","temporal=0");
    assert(!g_scene_pipe && !g_scene_pl && !g_scene_attempted);
    scene_blits = scene_refused = 0;
    g_vk.CmdBlitImage = trace_blit;
    g_vk.CreatePipelineLayout = refuse_scene_layout;
    const int copied = draw_scene(192,120,75,grid_supported,1);
    g_vk.CreatePipelineLayout = vkCreatePipelineLayout;
    assert(!g_scene_pipe && !g_scene_pl && g_scene_attempted==grid_supported);
    assert(scene_refused==grid_supported);
    assert(draw_scene(192,120,75,grid_supported,1)==copied);
    assert(scene_refused==grid_supported);
    g_scene_attempted = 0; /* Re-arm after an injected failure without a live handle. */
    assert(draw_scene(192,120,75,grid_supported,!grid_supported)==copied);
    assert(!!g_scene_pipe==grid_supported && !!g_scene_pl==grid_supported);
    assert(g_jsr_slots==1 && !g_jsr_hist[1].img && g_mot_img.w==1 && !g_jsr_history.count);
    assert(draw_scene(192,120,110,grid_supported,!grid_supported)>copied+20);
    assert(!!g_grid_first_pipe==grid_supported && !!g_hd15_pipe==grid_supported);
    assert(!!g_grid_ubo_buf==grid_supported && !g_hd20_pipe && !g_fold_pipe);
    g_scene_is_pq = 1;
    assert(draw_scene(192,120,75,grid_supported,1)==copied);
    g_scene_is_pq = 0;
    settings("full","temporal=0");
    assert(draw_scene(256,160,110,grid_supported,!grid_supported)>copied+20);
    settings("full","temporal=1");
    draw_scene(256,160,75,grid_supported,1);
    assert(!!g_hd20_pipe==grid_supported && !g_fold_pipe);
    /* Both spatial passes read DD's current descriptor. A second write to
     * the same image must be visible. History and format conversion still
     * require their copy, including on a GPU without storage-image R8. */
    settings("any","temporal=0");
    const int direct = draw_scene(193,121,75,1,0);
    assert(draw_scene(193,121,110,1,0)>direct+20);
    const int idle = framegen_waits;
    VkImage cells = VK_NULL_HANDLE;
    for (int i=0;i<20;++i) {
        int w = 127+i%3, h = 79+(i/3)%3;
        assert(abs(draw(w,h,192+i%2,120,80+i,1)-(80+i))<=1);
        assert(!g_jsr_slots && !g_jsr_hist[0].img && !g_res_img.img);
        assert(!g_mot_img.img && !g_cam_img.img && !g_jsr_history.count);
        const struct fx_target *t = &g_zsr.feat[g_context];
        assert(t->img && t->w>=w && t->h>=h);
        if (i==2) cells=t->img;  /* largest width visited, height still fits */
        if (i>=2) assert(cells==t->img && t->w==192 && t->h==96);
    }
    assert(framegen_waits == idle);
    g_scene_is_pq = 1;
    assert(draw_scene(193,121,75,1,1)==direct);
    assert(g_jsr_slots==1 && g_jsr_hist[0].img);
    g_scene_is_pq = 0;
    settings("any","temporal=1");
    assert(draw_scene(193,121,75,1,1)==direct);
    assert(g_jsr_slots==JITTER_SHM_RING && g_jsr_hist[0].img);
    g_vk.CmdBlitImage = vkCmdBlitImage;
}

/* Check the actual shader blocks against the unfused model on both the
 * packed HTP path and the GPU path, including refreshes after a resize. */
static void check_projection(int w, int h, int ow, int oh) {
    assert(g_grid_continuous);
    double x=(double)w/ow, y=(double)h/oh;
    for (unsigned m=0;m<2;m++) {
        float block[72];
        memcpy(block,g_grid_continuous+m*GRID_UBO_HEAD_BYTES,sizeof(block));
        const float *a=kGridContinuous[m];
        for (unsigned i=0;i<72;i++) {
            double ref=a[i]+(1-fmax(.0625,x*x))*a[i+72]+(1-fmax(.0625,y*y))*a[i+144];
            assert(fabs(block[i]-ref)<1e-5*(1+fabs(ref)));
        }
    }
}

/* Evaluate the original 216 coefficients at a destination sample, without
 * mirroring the shader's projection, texel packing or separable math. */
static int packed_luma(const uint8_t *data, int w, int h, int ow, int oh, int x, int y) {
    const double qx=(double)w/ow, qy=(double)h/oh;
    const double px=(x+.5)*qx-.5, py=(y+.5)*qy-.5;
    const double footprint[]={1,1-fmax(.0625,qx*qx),1-fmax(.0625,qy*qy)};
    const double encoding[]={GRID_ACT1};
    double delta=0;
    for (int j=0;j<2;j++) for (int i=0;i<2;i++) {
        int ix=(int)floor(px)+i, iy=(int)floor(py)+j;
        double dx=px-ix, dy=py-iy;
        const double bx[]={1,dx,dx*dx}, by[]={1,dy,dy*dy};
        double bilinear=(1-fabs(dx))*(1-fabs(dy));
        ix=ix<0?0:ix>=w?w-1:ix;
        iy=iy<0?0:iy>=h?h-1:iy;
        const float *weight=kGridContinuous[0];
        for (int f=0;f<3;f++) for (int b=0;b<3;b++) for (int a=0;a<3;a++) for (int c=0;c<8;c++) {
            double z=(data[8*(iy*w+ix)+c]+encoding[1])*encoding[0];
            delta+=bilinear*footprint[f]*by[b]*bx[a]*z*(*weight++);
        }
    }
    double correction=fmax(-128,fmin(127,round(delta*127/.46)));
    return (int)round(128+correction*255*.46/127);
}

static void check_packed_pixels(const uint8_t *features,int w,int h,int ow,int oh) {
    int changed=0;
    for (int j=0;j<=16;j++) for (int i=0;i<=16;i++) {
        int x=i*(ow-1)/16, y=j*(oh-1)/16;
        int expected=packed_luma(features,w,h,ow,oh,x,y);
        for (int c=0;c<3;c++) assert(abs(output[4*(y*ow+x)+c]-expected)<=2);
        changed+=abs(expected-128)>2;
    }
    assert(changed>10);
}

static void test_packed(int w,int h,int ow,int oh,int paired) {
    fg_mode=paired || !accept_canvas ? FGE_FG_NEURON : FGE_FG_OFF;
    settings("npu","temporal=0");
    assert(abs(draw(w,h,ow,oh,128,0)-128)<=1);
    assert(g_q8_img.w==2*w && g_q8_img.h==h && !g_grid_fb[0]);
    assert(g_npu_paired==paired && g_npu_thr_alive && g_npu_delay.pending.source);
    check_projection(w,h,ow,oh);
    uint64_t token=g_npu_delay.pending.source;
    publish_correction(0,0);
    const uint8_t *features=g_npu_out_ptr[g_npu_out_ready_idx];
    draw(w,h,ow,oh,190,1);
    assert(g_npu_uploaded==token && g_q8_img.initialized && g_res_img.initialized);
    check_packed_pixels(features,w,h,ow,oh);
    publish_correction(1,0);
    assert(abs(draw(w,h,ow,oh,200,0)-190)<=1); // Ignore stale response.
    fg_mode=FGE_FG_OFF;
}

/* The real SR thread submits and reads DONE as usual. Stand in for the
 * model only, with the packed tensor used by the delayed-path test. */
static int feature_peer=-1;
static uint8_t *feature_plane;
static struct zsr_npu_client *feature_client(uint32_t w,uint32_t h,uint32_t ow,uint32_t oh) {
    assert(zsr_side(w,h,ow,oh)==ZSR_FEATURES && feature_peer==-1);
    int fd[2];
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,fd));
    feature_peer=fd[1];
    struct zsr_npu_client *c=calloc(1,sizeof(*c));
    assert(c);
    c->ready=1;
    c->fd=fd[0];
    c->lay.side=ZSR_FEATURES;
    c->lay.pad=ZSR_CELLS;
    c->lay.raw_out_off=w*h;
    c->mem=feature_plane;
    for (int i=1;i<=3;++i) {
        struct zsr_npu_msg done={.magic=ZSR_NPU_MAGIC,.version=ZSR_NPU_VERSION,
            .type=ZSR_MSG_DONE,.pad=ZSR_CELLS,.seq=i};
        assert(write(feature_peer,&done,sizeof(done))==sizeof(done));
    }
    return c;
}

static void test_feature_timing(int w,int h,int ow,int oh,int parallel) {
    jsr_npu_stop();
    struct timespec now;
    assert(!clock_gettime(CLOCK_MONOTONIC,&now));
    /* Keep the real pthread deadline in the future. The clock in the
     * compositor is simulated, so this is an ownership and pixel test. */
    test_time=(uint64_t)now.tv_sec*1000000000ull+now.tv_nsec+5000000000ull;
    feature_plane=malloc((size_t)w*h*9);
    assert(feature_plane);
    uint8_t *features=feature_plane+w*h;
    fill_features(features,w,h);
    fg_mode=FGE_FG_NEURON;
    atomic_store(&feature_lease,1);
    settings("npu","temporal=0\nearly_fold=1\nsame_source=1");
    draw(w,h,ow,oh,128,1);
    assert(g_npu_same && !g_async_draw);
    check_packed_pixels(features,w,h,ow,oh);
    settings("npu","temporal=0\nearly_fold=1\nsame_source=1\nasync_source=1");
    for (int i=0;i<3;++i) {
        /* A refused lease must select the base, even when the slot
         * contains an earlier valid neural answer. */
        atomic_store(&feature_lease,i!=2);
        int v=draw(w,h,ow,oh,i==2?171:128,i!=2);
        assert(g_npu_same && !!g_async_draw==parallel);
        if (i==2) {
            assert(abs(v-171)<=1);
            for (int p=0;p<ow*oh;++p)
                for (int c=0;c<3;++c) assert(abs(output[4*p+c]-171)<=1);
        } else {
            for (int p=0;p<w*h;++p) assert(abs(feature_plane[p]-128)<=1);
            check_packed_pixels(features,w,h,ow,oh);
        }
    }
    if (parallel) assert(g_async.applied==2 && g_async.missed==1);
    jsr_npu_stop();
    for (int i=1;i<=3;++i) {
        struct zsr_npu_msg run;
        assert(read(feature_peer,&run,sizeof(run))==sizeof(run));
        assert(run.type==ZSR_MSG_RUN && run.pad==ZSR_CELLS && run.seq==(unsigned)i);
    }
    assert(!close(feature_peer));
    feature_peer=-1;
    free(feature_plane);
    fg_mode=FGE_FG_OFF;
    printf("PASS packed current and %s %dx%d->%dx%d\n",parallel?"parallel":"fallback",w,h,ow,oh);
}

/* The five bilinear samples sometimes round in opposite directions.
 * Include these gate-sensitive points even when a random sample misses
 * them. Expected bytes from check_continuous.predict with check_continuous.keep
 * for the monochrome input below. Apply the same absolute and offset bounds. */
static void check_grid_gate(int w, int h, int ow, int oh, int m, const uint8_t *base) {
    static const struct { int x,y,off,lite,full; } points[]={
        {35,290,135,120,128},             /* 97x67 -> 486x353 */
        {1209,382,110,106,106},           /* both 75% inputs */
        {1122,420,107,110,93},
        {1122,832,118,121,104},
        {1133,834,101,107,74},
    };
    const int small=w==97 && h==67 && ow==486 && oh==353;
    if (!small && !(w==1440 && h==810 && ow==1920 && oh==1080) &&
                  !(w==1536 && h==864 && ow==2048 && oh==1152)) return;
    for (unsigned i=0;i<sizeof(points)/sizeof(points[0]);i++) {
        if ((i==0)!=small) continue;
        int x=points[i].x, y=points[i].y;
        assert(x>=0 && x<ow && y>=0 && y<oh);
        int p=y*ow+x, target=m==1 ? points[i].lite : points[i].full;
        int err=output[4*p]-target, offset=err-(base[p]-points[i].off);
        if (abs(err)>5 || abs(offset)>3)
            fprintf(stderr,"Grid %dx%d %s pixel (%d,%d) error=%d offset=%d\n",
                    w,h,m==1 ? "lite" : "full",x,y,err,offset);
        assert(abs(err)<=5 && abs(offset)<=3);
    }
}

static void test_continuous(int grid_supported) {
    settings("full","temporal=1");
    assert(!g_hd_cont_pipe);
    assert(jsr_select_grid_model(128,80,128,80)<0 && jsr_select_grid_model(128,80,160,70)<0);
    assert(jsr_select_grid_model(128,80,192,120)==GRID_MODEL_15_FULL);
    assert(jsr_select_grid_model(128,80,256,160)==GRID_MODEL_20_FULL);
    assert(jsr_select_grid_model(128,80,200,120)==JSR_CONT_FULL);
    assert(abs(draw(128,80,200,120,75,grid_supported)-75)<=1);
    assert(!!g_hd_cont_pipe==grid_supported && !!g_grid_fb[0]==grid_supported);
    assert(g_res_img.w==(grid_supported?200:1));
    settings("npu","temporal=0");
    assert(jsr_select_grid_model(1536,864,2048,1152)<0 && jsr_npu_want_side(1536,864,2048,1152)==ZSR_FEATURES);
    assert(abs(draw(128,80,200,120,75,0)-75)<=1);
    assert(g_res_img.w==(grid_supported?200:1) && !!g_q8_img.img==grid_supported && !g_grid_fb[0]);
    if (!grid_supported) return;

    check_projection(128,80,200,120);

    /* Resolve the same nonuniform scene with and without each learned head.
     * Include irregular edges, a panel larger than 1080p and a one-axis change. */
    const int sizes[][4]={{1536,864,2048,1152},{1440,810,1920,1080},{131,219,197,327},
                          {129,81,129,151},{97,67,486,353},{197,109,201,110}};
    const char *modes[]={"off","lite","full"};
    for (unsigned k=0;k<sizeof(sizes)/sizeof(sizes[0]);k++) {
        const int w=sizes[k][0], h=sizes[k][1], ow=sizes[k][2], oh=sizes[k][3];
        if (k==0) {
            /* NPU pair on a 1152p panel, fitting disabled. Only direct SR
             * may consume the fold. Opting in to a canvas must pair again. */
            accept_canvas=can_pair=0;
            test_packed(w,h,ow,oh,0);
            accept_canvas=can_pair=1;
            test_packed(w,h,ow,oh,1);
        }
        test_packed(w,h,ow,oh,k%2);
        VkDeviceMemory mem;
        unsigned char *src=host_buffer(w*h*4,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,&patterned,&mem);
        assert(src);
        for (int y=0;y<h;y++) for (int x=0;x<w;x++) {
            unsigned char *p=src+(y*w+x)*4;
            p[0]=p[1]=p[2]=24+((17*x+31*y+(x*y)%103)%208);
            p[3]=255;
        }
        /* Packed inputs cross row boundaries. After the queue fence every
         * byte, including the partial final word, must be in raster order. */
        draw(w,h,ow,oh,0,0);
        const uint8_t *folded=read_fold(g_npu_delay.pending.source);
        for (int i=0;i<w*h;i++) assert(abs(folded[i]-src[4*i])<=1);

        unsigned char *base=malloc(ow*oh);
        assert(base);
        for (int m=0;m<3;m++) {
            settings(modes[m],"temporal=0");
            draw(w,h,ow,oh,0,m!=0);
            int changed=0;
            for (int i=0;i<ow*oh;i++) {
                if (!m) base[i]=output[4*i];
                else changed+=abs(base[i]-output[4*i])>1;
            }
            if (m) {
                check_projection(w,h,ow,oh);
                assert(g_jsr_grid_cached==(m==1?JSR_CONT_LITE:JSR_CONT_FULL));
                assert(g_res_img.w==ow && g_res_img.h==oh && g_jsr_hist_w==w && g_jsr_hist_h==h);
                assert(changed>ow*oh/30);
            }
            if (getenv("ZERO_CHECK_GRID")) {
                if (m) check_grid_gate(w,h,ow,oh,m,base);
                char name[128];
                snprintf(name,sizeof(name),"grid-%d-%d-%d-%d-%s.rgba",w,h,ow,oh,modes[m]);
                FILE *f=fopen(name,"wb");
                assert(f && fwrite(output,4,ow*oh,f)==(size_t)(ow*oh) && !fclose(f));
            }
        }
        free(base);
        vkUnmapMemory(g_dev,mem);
        vkDestroyBuffer(g_dev,patterned,NULL);
        vkFreeMemory(g_dev,mem,NULL);
        patterned=VK_NULL_HANDLE;
    }
    /* A repeated temporal source reuses its residual. A head or output
     * change must not reuse it, even if the source did not advance. */
    settings("lite","temporal=1");
    for (int f=0;f<10;f++) {
        phase(f);
        assert(abs(draw(128,80,171,107,75,1)-75)<=1);
    }
    assert(g_jsr_history.count==8 && g_jsr_grid_cached==JSR_CONT_LITE);
    assert(abs(draw(128,80,171,107,75,0)-75)<=1);
    settings("full","temporal=1");
    assert(abs(draw(128,80,171,107,75,1)-75)<=1);
    assert(g_jsr_grid_cached==JSR_CONT_FULL);
    assert(abs(draw(128,80,177,111,75,1)-75)<=1);
    assert(g_res_img.w==177 && g_res_img.h==111);
    puts("PASS packed HTP fold, delayed decode and stale rejection");
    puts("PASS continuous Grid Lite/Full");
}

static void run(int grid_supported) {
    assert(!g_grid_ubo_buf && !g_grid_first_pipe && !g_fold_pipe);
    settings("off","temporal=0\ntemporal_detail=1");
    assert(abs(draw(128,80,192,120,75,0)-75)<=1);
    assert(g_spatial_pipe && !g_jsr_pipe && !g_cam_pipe && !g_mot_pipe && !g_temporal_state);
    assert(!g_detail_attempted && jsr_resolve_pipeline(0)==g_spatial_pipe);
    if (!grid_supported) {
        /* Refusing optional temporal modules must leave a drawable image. */
        PFN_vkCreateShaderModule create = g_vk.CreateShaderModule;
        g_vk.CreateShaderModule = reject_module;
        assert(!jsr_temporal_ensure());
        g_vk.CreateShaderModule = create;
        settings("off","temporal_detail=1");
        for(int i=0;i<10;i++) {
            phase(i);
            assert(abs(draw(128,80,192,120,75,0)-75)<=1);
        }
        assert(g_temporal_state<0 && !g_mot_pipe && !g_jsr_pipe && !g_detail_attempted);
        assert(jsr_resolve_pipeline(1)==g_spatial_pipe);
        jsr_destroy();
    }
    settings("off","");
    for(int i=0;i<10;i++) {
        phase(i);
        assert(abs(draw(128,80,192,120,75,0)-75)<=1);
        assert(g_jsr_history.count==(uint32_t)(i<7?i+1:8));
    }
    assert(!g_grid_first_pipe && !g_fold_pipe && g_res_img.w==1);
    assert(g_jsr_pipe && g_mot_pipe && g_cam_pipe && !g_probe_buf[0] && !g_probe_buf[1]);
    assert(g_jsr_slots==8 && !g_jsr_hist[8].img && g_mot_img.w==64);
    int head = g_jsr_head;
    settings("off","sharp=0.18");
    draw(128,80,192,120,75,0);
    assert(g_jsr_head==head && g_jsr_history.count==8 && !g_detail_attempted);
    /* The accumulator draws this one: no filter to compile. */
    settings("off","temporal_detail=1");
    assert(abs(draw(128,80,192,120,75,0)-75)<=1);
    assert(g_jsr_head==head && g_jsr_history.count==8 && !g_detail_attempted);
    settings("off","temporal_detail=1\ntsr=0");
    assert(abs(draw(128,80,192,120,75,0)-75)<=1);
    assert(g_jsr_head==head && g_jsr_history.count==8 && g_detail_pipe);
    assert(jsr_resolve_pipeline(1)==g_detail_pipe && jsr_resolve_pipeline(0)==g_spatial_pipe);
    VkPipeline detail = g_detail_pipe;
    settings("off","temporal_detail=0");
    draw(128,80,192,120,75,0);
    assert(g_jsr_head==head && g_jsr_history.count==8 && g_detail_pipe==detail);
    assert(jsr_resolve_pipeline(1)==g_jsr_pipe);
    /* On by default, and never in the accumulator's way. */
    settings("off","temporal_detail=1\ntsr=0");
    assert(jsr_detail());
    settings("off","temporal_detail=1\ntsr=1");
    assert(jsr_detail()==(g_acc_prog.state<0));
    settings("off","temporal_detail=0");
    phase(12);
    draw(128,80,192,120,75,0);
    assert(g_jsr_history.count==1);
    test_scene(grid_supported);
    test_continuous(grid_supported);
    for (int i=0;i<2;i++) {
        settings("npu",i?"temporal=1":"temporal=0");
        const int w=i?960:1280, h=i?540:720;
        fg_mode = i ? FGE_FG_GPU : FGE_FG_OFF;
        assert(abs(draw(w,h,1920,1080,40,0)-40)<=1);
        assert(g_fold_pipe && g_res_img.w==1920 && !g_grid_fb[0]);
        assert(g_jsr_slots==(i?9:2));
        publish_correction(0,0);
        /* 40 + (160 - 128) * 0.46 / 127 * 255, while recording 100. */
        assert(abs(draw(w,h,1920,1080,100,1)-70)<=2);
        publish_correction(1,0);
        assert(abs(draw(w,h,1920,1080,170,0)-100)<=1);
        publish_correction(0,1);
        assert(abs(draw(w,h,1920,1080,210,0)-170)<=1);
        publish_correction(0,0);
        test_time += 200000000;
        assert(abs(draw(w,h,1920,1080,25,0)-25)<=1);
        settings("npu",i?"temporal=0":"temporal=1");
        assert(abs(draw(w,h,1920,1080,55,0)-55)<=1);
        assert(g_jsr_slots==(i?2:9));
    }
    settings("off","enable=0");
    assert(!g_npu_thr_alive && !jsr_is_enabled());
    fg_mode = FGE_FG_OFF;
    settings("off","");
    assert(abs(draw(128,80,192,120,45,0)-45)<=1);
    assert(!g_probe_state);
    if (!grid_supported) {
        /* Reject a half-initialized probe while leaving the effects chain live. */
        original_map = g_vk.MapMemory;
        g_vk.MapMemory = fail_second_mapping;
        assert(!jsr_probe_ensure() && !jsr_probe_ensure() && probe_map_calls==2);
        g_vk.MapMemory = original_map;
        assert(!g_probe_ptr[0] && !g_probe_ptr[1] && !g_probe_buf[0] && !g_probe_buf[1]);
        assert(abs(draw(128,80,192,120,90,0)-90)<=1);
        return;
    }
    assert(jsr_probe_ensure() && g_probe_ptr[0] && g_probe_ptr[1]);
    VkBuffer cached = g_probe_buf[0];
    assert(jsr_probe_ensure() && g_probe_buf[0] == cached);
}

#if defined(ZERO_HTP_DIRECT_R8) && ZERO_HTP_DIRECT_R8
#include "host_cells.h"
#define READBACK_COPIES 2
#else
#define READBACK_COPIES 1
#endif

/* A queue request on a temporal route without an NPU grid is answered after
 * the submission that carries the new source, never on a repeat. */
static struct jitter_shm_state requested;

static void write_ledger(const char *path) {
    FILE *file = fopen(path,"wb");
    assert(file && fwrite(&requested,1,sizeof(requested),file)==sizeof(requested) && !fclose(file));
}

static void request_at(const char *path, uint64_t frame, int width, int height) {
    const int x[]={-2,6,-6,2}, y[]={-6,-2,2,6};
    requested.magic = JITTER_SHM_MAGIC;
    requested.version = JITTER_SHM_VERSION;
    requested.mode = 2;
    requested.pattern = 1;
    requested.game_pid = 83;
    requested.target_w = width;
    requested.target_h = height;
    requested.flags = JITTER_SHM_FLAG_ACTIVE;
    requested.pad0 = JITTER_QUEUE_REQUEST;
    requested.head_frame_idx = frame;
    requested.seq_begin = requested.seq_end = 2*(uint32_t)(frame+1);
    requested.slots[frame % JITTER_SHM_RING] = (struct jitter_shm_slot){frame, test_time, frame%4,
        4, x[frame%4], y[frame%4], 1, 80};
    write_ledger(path);
}

static void request_next(void) {
    request_at(JSR_SHM_DEFAULT,requested.head_frame_idx+1,128,80);
}

static long ledger_size(const char *path) {
    struct stat st;
    return stat(path,&st) ? -1 : (long)st.st_size;
}

/* Checked through the producer's own predicate for its last present. */
static unsigned receipts_written, receipts_withheld;
static unsigned receipt_period(void) {
    const long size = ledger_size(JSR_SHM_DEFAULT);
    assert(size == (long)sizeof(struct jitter_shm_state) ||
           size == (long)(sizeof(struct jitter_shm_state) + sizeof(struct jitter_queue_ack)));
    if (size == (long)sizeof(struct jitter_shm_state)) return 0;
    struct jitter_queue_ack got;
    FILE *file = fopen(JSR_SHM_DEFAULT,"rb");
    assert(file && !fseek(file,sizeof(struct jitter_shm_state),SEEK_SET) &&
           fread(&got,1,sizeof(got),file)==sizeof(got) && !fclose(file));
    const uint64_t head = requested.head_frame_idx;
    const struct jitter_queue_ack want = {requested.slots[head % JITTER_SHM_RING].timestamp_ns, head,
        requested.game_pid, requested.seq_begin, 0, requested.seq_end};
    assert(jitter_queue_state(want,got) == 1);
    return got.interval_us;
}

static int receipt_written(void) {
    const unsigned period = receipt_period();
    if (!period) { ++receipts_withheld; return 0; }
    assert(period == 16667);
    ++receipts_written;
    return 1;
}

static int receipt_draw(void (*hook)(void), int expected_grid) {
    before_submitted = hook;
    draw(128,80,192,120,75,expected_grid);
    before_submitted = NULL;
    return receipt_written();
}

static void supersede(void) { request_next(); }
static void expire(void) { test_time += 100000000; }
static void other_process(void) { ++requested.game_pid; write_ledger(JSR_SHM_DEFAULT); }
static void deactivate(void) { requested.flags = 0; write_ledger(JSR_SHM_DEFAULT); }
static void rerecord(void) { vkp_effects_input_begin(single,0); }
static void other_command(void) {
    vkp_effects_input_submitted((VkCommandBuffer)(uintptr_t)0x123);
    assert(!receipt_written());
}
static void none_offered(void) {
    assert(!g_jsr_submit.receipt.seq);
    assert(ledger_size(JSR_SHM_DEFAULT) == (long)sizeof(struct jitter_shm_state));
}

/* Exercise the actual file exchange with a simulated worker and clock. */
static void test_feedback_receipt(void) {
    for (int i = 0; i < 5; ++i) {
        test_time += 25000000;
        request_at(JSR_SHM_DEFAULT,500+i,1280,720);
        if (i != 3) requested.flags |= JITTER_SHM_FLAG_FEEDBACK;
        if (i == 4) requested.game_pid++;
        write_ledger(JSR_SHM_DEFAULT);
        jsr_submit_begin(single);
        jsr_submit_record(single,&requested,JSR_ADVANCE,requested.head_frame_idx);
        assert(!jsr_feedback_arm(single));
        g_jsr_submit.eligible = 1;
        assert(!jsr_feedback_arm((VkCommandBuffer)(uintptr_t)0x123));
        assert(jsr_feedback_arm(single));
        jsr_feedback_ready(test_time-12000000,test_time);
        vkp_effects_input_submitted(single);
        FILE *file = fopen(JSR_SHM_DEFAULT,"rb");
        struct jitter_queue_ack got;
        assert(file && !fseek(file,sizeof(requested),SEEK_SET) &&
            fread(&got,1,sizeof(got),file)==sizeof(got) && !fclose(file));
        assert(got.seq == requested.seq_begin && got.game_pid == requested.game_pid);
        assert(got.interval_us == (i == 3 ? 16667 : (i == 0 || i == 4) ? 25000 : 25750));
        assert(!jsr_feedback_arm(single));
    }
}

static int feedback_armed;
static void simulate_lite_worker(void) {
    if (jsr_feedback_arm(single)) {
        ++feedback_armed;
        jsr_feedback_ready(test_time-12000000,test_time);
    }
}

static void test_lite_path(void) {
    /* Let the real 720p Grid Lite recording decide when it can arm. */
    feedback_armed = 0;
    fg_mode = FGE_FG_NEURON;
    before_submitted = simulate_lite_worker;
    for (int i = 0; i < 10; ++i) {
        request_at(JSR_SHM_DEFAULT,600+i,1280,720);
        requested.flags |= JITTER_SHM_FLAG_FEEDBACK;
        write_ledger(JSR_SHM_DEFAULT);
        draw(1280,720,1920,1080,75,1);
    }
    before_submitted = NULL;
    fg_mode = FGE_FG_OFF;
    assert(feedback_armed >= 2);
    FILE *file = fopen(JSR_SHM_DEFAULT,"rb");
    struct jitter_queue_ack got;
    assert(file && !fseek(file,sizeof(requested),SEEK_SET) &&
        fread(&got,1,sizeof(got),file)==sizeof(got) && !fclose(file));
    assert(got.seq == requested.seq_begin && got.interval_us == 25750);
    printf("PASS adaptive Lite receipts armed=%d\n", feedback_armed);
}

/* Display buffers may run out after recording and before queue submit.
 * A reset drops those writes. Retry the same source, then skip one. */
static void test_abandoned_input(const char *grid, int w, int h, int ow, int oh, int use_grid, int tsr) {
    const int old_mode = fg_mode;
    fg_mode = FGE_FG_GPU;
    settings(grid,tsr ? "temporal=1\nshm=" JSR_SHM_DEFAULT : "temporal=1\ntsr=0\nshm=" JSR_SHM_DEFAULT);
    request_at(JSR_SHM_DEFAULT,100,w,h);
    record(single,w,h,ow,oh,207,use_grid,VK_NULL_HANDLE,0);
    assert(!receipt_written());
    /* Cold-start layout transitions were never submitted. */
    assert(abs(draw(w,h,ow,oh,207,use_grid)-207)<=1);
    assert(receipt_written() && g_jsr_history.count==1);
    for (int i=101;i<110;i++) {
        request_at(JSR_SHM_DEFAULT,i,w,h);
        draw(w,h,ow,oh,24,use_grid);
    }
    assert(g_jsr_history.count==8 && g_jsr_history.frame==109);
    const int head=g_jsr_head, probe=g_probe_wr, bank=g_motion_history.bank;
    const struct jsr_acc_cursor acc=g_acc.c;
    if (tsr) assert(acc.valid && acc.head==head);
    else assert(g_motion_history.valid && g_motion_history.frame==109);
    const uint32_t run_pos=g_verify.run_pos;
    request_at(JSR_SHM_DEFAULT,110,w,h);
    record(single,w,h,ow,oh,207,use_grid,VK_NULL_HANDLE,0);
    other_command(); /* unrelated success cannot commit this input */
    vkp_effects_input_begin(single,1);
    assert(g_jsr_history.frame==109 && g_jsr_history.count==8 && g_jsr_head==head);
    assert(g_verify.run_pos==run_pos && g_probe_wr==probe && !g_probe_armed[probe]);
    if (tsr) assert(!memcmp(&acc,&g_acc.c,sizeof(acc)));
    else assert(g_motion_history.valid && g_motion_history.frame==109 && g_motion_history.bank==bank);
    vkp_effects_input_submitted(single); /* no draw, no stale receipt */
    assert(!receipt_written());
    assert(abs(draw(w,h,ow,oh,207,use_grid)-207)<=1);
    assert(receipt_written() && g_jsr_history.frame==110 && g_jsr_history.count==8);
    write_ledger(JSR_SHM_DEFAULT);
    assert(abs(draw(w,h,ow,oh,207,0)-207)<=1 && !receipt_written());
    request_at(JSR_SHM_DEFAULT,111,w,h);
    record(single,w,h,ow,oh,58,use_grid,VK_NULL_HANDLE,0);
    request_at(JSR_SHM_DEFAULT,112,w,h);
    assert(abs(draw(w,h,ow,oh,151,use_grid)-151)<=1);
    assert(receipt_written() && g_jsr_history.frame==112 && g_jsr_history.count==1);
    fg_mode=old_mode;
    printf("PASS discarded input %s %dx%d->%dx%d grid=%d tsr=%d\n",grid,w,h,ow,oh,use_grid,tsr);
}

/* grid=any: every ratio, by both ways out, through changes of size, of the slider and of the network. A flat picture stays as
 * it is, a repaint of the same source keeps the cells, and shrinking has no use for them. */
static void test_any(int grid_supported) {
    int frame=1000;
    const int size[][4] = {{128,80,192,120},{128,80,193,121},{128,80,256,160},{100,80,333,200},{190,118,192,120},{128,120,192,120}};
    for (int temporal=0; temporal<2; ++temporal) {
        for (int k=0; k<8; ++k) {
            const int *z=size[k%6]; char extra[64];
            snprintf(extra,sizeof(extra),"temporal=%d\nsharp=%d.5\ngrid_strength=0.%d",temporal,k%3,k);
            settings("any",extra);
            phase_at(++frame,z[0],z[1]);
            assert(abs(draw(z[0],z[1],z[2],z[3],75+k,1)-75-k)<=1);
        }
        settings(temporal?"lite":"off",temporal?"temporal=1":"temporal=0");
        assert(abs(draw(128,80,192,120,90,temporal && grid_supported)-90)<=1);
        settings("any",temporal?"temporal=1":"temporal=0");
        assert(abs(draw(192,120,192,120,61,0)-61)<=1);
        assert(abs(draw(192,120,128,80,62,0)-62)<=1);
    }
    /* A moving size still gets a GPU correction for every frame.
     * The old phases must not survive the first transition back. */
    fg_mode=FGE_FG_OFF;
    settings("any","temporal=1\ntsr=1\nsharp=0.20");
    for (int i=0; i<16; ++i) {
        int w=128+(i&1);
        phase_at(++frame,w,80);
        assert(abs(draw(w,80,192,120,91+i,1)-91-i)<=1);
        if (i) assert(!g_jsr_slots && !g_jsr_history.count);
    }
    for (int i=1; i<=8; ++i) {
        phase_at(++frame,129,80);
        draw(129,80,192,120,108,1);
        assert(g_jsr_slots && g_jsr_history.count==(unsigned)i);
    }
    puts("PASS one network for every ratio");
}

#ifdef ZERO_DISPLAY_FILTER
/* Feature targets use alloc_ds, just like the five original scene
 * and scratch views per context. Keep room for all of them even if
 * switching away from a filter leaves its targets alive. */
static void test_filter_capacity(void) {
    enum { OLD_SETS=5*FX_CONTEXTS+6+VKP_QUEUE_FRAMES };
    VkDescriptorSet other[OLD_SETS];
    assert(g_context==0 && objects_ensure()==0);
    for (g_context=0; g_context<FX_CONTEXTS; ++g_context)
        assert(zsr_ensure(64+g_context,48)==0);
    g_context=0;
    for (int i=0; i<OLD_SETS; ++i) {
        other[i]=alloc_ds(g_zsr.feat[0].view);
        assert(other[i]);
    }
    OK(vkFreeDescriptorSets(g_dev,g_dpool,OLD_SETS,other));
    zsr_destroy();
    printf("PASS ZeroSR descriptor capacity for %d contexts and %d other views\n",FX_CONTEXTS,OLD_SETS);
}

/* A failure in the requested scaler must not invoke another network,
 * or retire a target another recording could still reference. */
static PFN_vkCreateShaderModule original_module;
static VkResult VKAPI_CALL reject_first_module(VkDevice device, const VkShaderModuleCreateInfo *info,
        const VkAllocationCallbacks *allocator, VkShaderModule *module) {
    g_vk.CreateShaderModule = original_module;
    return reject_module(device,info,allocator,module);
}

static void test_scaler_startup(void) {
    fg_mode=FGE_FG_OFF;
    original_module=g_vk.CreateShaderModule;
    for (int warm=0; warm<2; ++warm) {
        settings("npu","temporal=0\nnpu_knots=1");
        vkp_effects_set_scaling(9);
        VkPipeline cells=g_zsr.cells, decoder=g_zsr.out;
        assert(!g_spatial_pipe && !!cells==warm);
        g_vk.CreateShaderModule=reject_first_module;
        assert(abs(draw(138,86,240,140,101,DISPLAY_DIRECT)-101)<=1);
        assert(g_vk.CreateShaderModule==original_module && !g_npu_thr_alive);
        assert(g_zsr.cells==cells && g_zsr.out==decoder);

        vkp_effects_set_scaling(4);
        vkp_effects_set_upscale_sharpness(75);
        settings("any","temporal=0");
        assert(abs(draw(131,83,192,120,120,1)-120)<=1);
        assert(g_zsr.out && g_zsr.cells && !g_jsr_slots);
        assert(!g_spatial_pipe && !g_pipe[P_EASU] && !g_mid.img);
    }
    vkp_effects_set_scaling(0);
    puts("PASS cold and warm scaler isolation");
}

/* Resize both ways through the same command pool. The ordinary upscaler
 * handles both a direct frame and the output of the generation stage.
 * No generation worker is needed to check those entry points. */
static void test_display_filter(void) {
    enum { OW=257, OH=161, BYTES=OW*OH*4 };
    static const int sizes[][2]={{128,80},{129,81},{171,107},{172,108},{257,108},{256,160},{128,80}};
    VkDeviceMemory memory;
    uint8_t *src=host_buffer(BYTES,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,&patterned,&memory);
    uint8_t *reference=malloc(BYTES);
    assert(src && reference);
    fg_mode=FGE_FG_OFF;
    for (unsigned i=0;i<sizeof(sizes)/sizeof(sizes[0]);++i) {
        int w=sizes[i][0], h=sizes[i][1];
        for (int j=0;j<w*h;++j) {
            src[4*j]=j*17u+i;
            src[4*j+1]=j*3u;
            src[4*j+2]=j/w*13u;
            src[4*j+3]=255;
        }
        int level=i%3==0 ? 10 : i%3==1 ? 0 : 75;
        char options[64];
        snprintf(options,sizeof(options),"temporal=0\nsharp=%.2f",level*.01);
        vkp_effects_set_scaling(0);
        settings("any",options);
        draw(w,h,OW,OH,0,1);
        memcpy(reference,output,BYTES);
        settings("off","enable=0");
        vkp_effects_set_scaling(9);
        vkp_effects_set_upscale_sharpness(level);
        assert(vkp_effects_prepare_generated(w,h,OW,OH));
        draw(w,h,OW,OH,0,DISPLAY_DIRECT);
        assert(!memcmp(reference,output,BYTES));
        draw(w,h,OW,OH,0,DISPLAY_GENERATED);
        assert(!memcmp(reference,output,BYTES));
    }
    vkp_effects_set_scaling(0);
    vkp_effects_set_upscale_sharpness(75);
    vkUnmapMemory(g_dev,memory);
    vkDestroyBuffer(g_dev,patterned,NULL);
    vkFreeMemory(g_dev,memory,NULL);
    patterned=VK_NULL_HANDLE;
    free(reference);
    puts("PASS ZeroSR display filter direct and generated");
}
#endif

/* Hand the real fragment shader a non-symmetric packed correction. Check
 * the half-pixel layout independently by indexing the doubled lattice.
 * Exercise both sides of the quiet-region taper on a constant scene. */
static int knot_value(int i,int j) { return 3*((i*11+j*19)%15-7); }

static float knot_expected(int w,int h,int ow,int oh,int x,int y) {
    double u = fmin(w-1,fmax(0,(x+.5)*w/ow-.5));
    double v = fmin(h-1,fmax(0,(y+.5)*h/oh-.5));
    int i = (int)u, j = (int)v;
    u -= i;
    v -= j;
    const double wx[] = {(1-u)*(1-2*u), 4*u*(1-u), u*(2*u-1)};
    const double wy[] = {(1-v)*(1-2*v), 4*v*(1-v), v*(2*v-1)};
    double fx = fmax(.25, (double)w/ow), fy = fmax(.25, (double)h/oh);
    double fade = fmax(0., fmax(fx,fy)+.5*(fx+fy)-1.);
    const double gains[] = {pow(1.-fade,3), 1.-fade*.5, 1.-fade*.25};
    double delta = 0;
    for (int a=0; a<3; ++a) for (int b=0; b<3; ++b)
        delta += wx[a]*wy[b]*gains[(a%2)+(b%2)]*knot_value(i*2+a,j*2+b);
    /* Uniform grey has zero local covariance. Only the predicted
     * correction supplies evidence of a stroke, before the RGB clamp. */
    double residual = delta*.31/127;
    double t = fmin(1., fmax(0., (6.*fabs(residual)-.035)/(.39-.035)));
    double s = fmin(1., fmax(0., ((double)w*h/((double)ow*oh)-.50)/(.94-.50)));
    double detail = 1. - (1. - s*s*(3.-2.*s)) * (1. - t*t*(3.-2.*t));
    return 128 + fmin(5.,fmax(-5.,255*residual*detail));
}

static void test_knots(int grid_supported) {
    const int sizes[][4] = {{1280,720,1920,1080},{960,540,1920,1080},
                            {131,219,197,327},{129,81,129,151},{97,67,486,353},
                            {159,121,193,146}};
    /* Start cold with a dormant GPU display setting. No GPU feature
     * target or neural pipeline should be needed to run the NPU.
     * Older DD has no intervening display-filter test after test_any.
     * Let its moving-size window expire before the first cold draw. */
    test_time += JSR_KNOT_GAP_NS;
    OK(vkDeviceWaitIdle(g_dev));
    zsr_destroy();
#ifdef ZERO_DISPLAY_FILTER
    vkp_effects_set_scaling(9);
#endif
    fg_mode = FGE_FG_OFF;
    for (unsigned k=0; k<sizeof(sizes)/sizeof(sizes[0]); ++k) {
        const int w=sizes[k][0], h=sizes[k][1], ow=sizes[k][2], oh=sizes[k][3];
        settings("npu","temporal=0\nnpu_knots=1\nsharp=0.20");
        assert(abs(draw(w,h,ow,oh,128,0)-128)<=1);
        assert(g_q8_img.w==w && g_q8_img.h==h && g_res_img.w==1);
        assert(!g_grid_fb[0] && g_npu_knot_pct==20 && g_npu_thr_alive);
        uint64_t token=g_npu_delay.pending.source;
        publish_correction(0,0);
        draw(w,h,ow,oh,190,1);
        assert(g_npu_uploaded==token && g_q8_img.initialized);
        assert(g_zsr.out && !g_zsr.cells && !g_zsr.feat[g_context].img);
        int dark=0, light=0, quiet=0;
        for (int j=0;j<=23;j++) for (int i=0;i<=23;i++) {
            int x=i*(ow-1)/23, y=j*(oh-1)/23;
            float expected = knot_expected(w,h,ow,oh,x,y);
            dark += expected<125;
            light += expected>131;
            quiet += fabs(expected-128)<.5;
            for (int c=0;c<3;c++) assert(fabs(output[4*(y*ow+x)+c]-expected)<=2);
        }
        assert(dark && light && quiet);
        publish_correction(1,0);
        assert(abs(draw(w,h,ow,oh,200,0)-190)<=1);
        /* A slider change creates another graph. Do not borrow the old reply. */
        publish_correction(0,0);
        settings("npu","temporal=0\nnpu_knots=1\nsharp=0.40");
        assert(abs(draw(w,h,ow,oh,147,0)-147)<=1 && g_npu_knot_pct==40);
        settings("npu","temporal=0");
        draw(w,h,ow,oh,90,0);
        assert(g_npu_knot_pct==-1);
        assert(k<2 || !grid_supported ? !g_q8_img.img : g_q8_img.w==2*w);
    }
    /* A moving size cannot have a ready side-7 graph. Drop the old
     * packet once and draw the current base at each new size. */
    settings("npu","temporal=0\nnpu_knots=1\nsharp=0");
    assert(abs(draw(128,80,192,120,112,0)-112)<=1 && g_npu_thr_alive);
    publish_correction(0,0);
    int idle=0;
    for (int i=0;i<24;i++) {
        int w=i&1 ? 129 : 127;
        assert(abs(draw(w,80,192,120,120+i,0)-(120+i))<=1);
        assert(!g_jsr_slots && !g_npu_thr_alive && !g_npu_in_buf[0]);
        assert(!g_npu_uploaded && !g_npu_delay.display.source && !g_q8_img.img);
        assert(!g_zsr.cells && !g_zsr.feat[g_context].img);
        if (!i) idle=framegen_waits;
        assert(framegen_waits==idle);
    }
    /* draw() advances a simulated clock by one sixtieth of a second. */
    for (int i=1;i<=6;i++)
        assert(abs(draw(129,80,192,120,150+i,0)-(150+i))<=1 && !g_npu_thr_alive);
    assert(abs(draw(129,80,192,120,160,0)-160)<=1 && g_npu_thr_alive);
    uint64_t fresh=g_npu_delay.pending.source;
    publish_correction(0,0);
    draw(129,80,192,120,190,1);
    assert(fresh && g_npu_uploaded==fresh && g_npu_delay.display.source==fresh);
    settings("npu","temporal=1\nnpu_knots=1\nsharp=0.20\ntsr=1");
    /* On the changed frame there is no history and no matching packet.
     * Start collecting phases at the next matching size. */
    phase_at(1200,131,83);
    assert(abs(draw(131,83,192,120,132,0)-132)<=1);
    assert(!g_jsr_slots && !g_npu_thr_alive && !g_npu_uploaded && !g_jsr_history.count);
    for (unsigned i=1;i<=15;i++) {
        phase_at(1200+i,131,83);
        if (i>=JITTER_SHM_RING) publish_correction(0,0);
        draw(131,83,192,120,128,i>=JITTER_SHM_RING);
        if (i+1<JITTER_SHM_RING) {
            assert(!g_npu_thr_alive && !g_npu_delay.display.source);
            assert(g_jsr_history.count==(unsigned)i);
        } else assert(!g_npu_knot_pct && g_npu_thr_alive);
    }
    assert(g_jsr_history.count==JITTER_SHM_RING);
#ifdef ZERO_DISPLAY_FILTER
    vkp_effects_set_scaling(0);
#endif
    settings("any","temporal=0");
    const VkPipeline decoder = g_zsr.out;
    assert(abs(draw(131,83,192,120,121,1)-121)<=1);
    assert(decoder && decoder==g_zsr.out && g_zsr.cells && g_zsr.feat[g_context].img);
    puts("PASS NPU shared knots and misses, slider and layout changes");
}

/* A 24 fps input outlasts the geometry timer on draw four. Until
 * the replacement graph can open we still owe the current picture.
 * Capture unique colours so a repeated source cannot pass this test. */
static void test_short_stay(void) {
    fg_mode=FGE_FG_OFF;
    for (int temporal=0;temporal<2;temporal++) {
        settings("npu",temporal ? "temporal=1\nnpu_knots=1\nsharp=0\ntsr=1" :
                                  "temporal=0\nnpu_knots=1\nsharp=0");
        phase_at(2000,129,81);
        draw(129,81,193,121,30,0);
        for (int i=0;i<28;i++) {
            test_time+=25000000;
            int w=(i/7)%2 ? 133 : 131;
            phase_at(2001+i,w,81);
            int value=36+i*6;
            assert(abs(draw(w,81,193,121,value,0)-value)<=1);
            assert(!g_npu_thr_alive && !g_npu_delay.display.source && !g_npu_uploaded);
        }
        /* The eighth draw is eligible. The first correction must
         * still belong to that eighth picture on the next draw. */
        test_time+=25000000;
        phase_at(2029,133,81);
        assert(abs(draw(133,81,193,121,211,0)-211)<=1);
        uint64_t fresh=g_npu_delay.pending.source;
        assert(fresh && g_npu_thr_alive);
        publish_correction(0,0);
        test_time+=25000000;
        phase_at(2030,133,81);
        draw(133,81,193,121,217,1);
        assert(g_npu_uploaded==fresh && g_npu_delay.display.source==fresh);
    }
    puts("PASS current picture throughout short holds below the worker draw count");
}


#if __has_include("zsr_missed_frag.h")
/* The missing-response reconstruction is optional and uses no neural
 * pipeline. Test both draw paths with visible edges, including after
 * a failure to compile the optional shader. */
static void test_missed(void) {
    enum { W=129, H=81, OW=257, OH=161, BYTES=OW*OH*4 };
    VkDeviceMemory memory;
    uint8_t *src=host_buffer(W*H*4,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,&patterned,&memory);
    uint8_t *plain=malloc(BYTES), *edge=malloc(BYTES);
    assert(src && plain && edge);
    fg_mode=FGE_FG_OFF;
    for (int i=0;i<W*H;i++) {
        src[4*i]=(i*3u+(i/W)*7u)%173;
        src[4*i+1]=(i%W+(i/W)*2)%19<5 ? 217 : 75;
        src[4*i+2]=((i%W+i/W)%7)*35;
        src[4*i+3]=255;
    }
    zsr_destroy();
    settings("any","temporal=0\ngrid_strength=0\nsharp=0");
    draw(W,H,OW,OH,0,1);
    assert(g_zsr.out && g_zsr.cells && !g_zsr.missed && !g_zsr.tried_missed);
    memcpy(plain,output,BYTES);
    zsr_destroy();
    assert(!zsr_npu_output(0) && g_zsr.out && !g_zsr.missed && !g_zsr.tried_missed && !g_zsr.cells);
    PFN_vkCreateShaderModule original=g_vk.CreateShaderModule;
    g_vk.CreateShaderModule=reject_module;
    assert(!zsr_npu_output(1) && g_zsr.tried_missed && !g_zsr.missed);
    g_vk.CreateShaderModule=original;
    settings("npu","temporal=0\nnpu_knots=1\ngrid_strength=1\nsharp=0");
    draw(W,H,OW,OH,0,0);
    assert(!g_zsr.missed && !g_zsr.cells && g_zsr.out && !memcmp(plain,output,BYTES));
    settings("any","temporal=0\nsharp=0");
    draw(W,H,OW,OH,0,1);
    zsr_destroy();
    settings("npu","temporal=0\nnpu_knots=1\ngrid_strength=1\nsharp=0");
    draw(W,H,OW,OH,0,0);
    assert(g_zsr.missed && !g_zsr.cells && !g_zsr.feat[g_context].img && g_npu_thr_alive);
    memcpy(edge,output,BYTES);
    int changed=0;
    for (int i=0;i<BYTES;i++) {
        int delta=abs((int)edge[i]-plain[i]);
        changed+=delta>1;
        assert(delta<=26 && (i%4!=3 || edge[i]==255));
    }
    assert(changed>OW*OH/10);
    publish_correction(1,0);
    draw(W,H,OW,OH,0,0);
    assert(!memcmp(edge,output,BYTES) && !g_npu_uploaded);
    publish_correction(0,0);
    draw(W-1,H,OW,OH,0,0);
    draw(W,H,OW,OH,0,0);
    assert(!g_npu_thr_alive && !g_npu_uploaded && !memcmp(edge,output,BYTES));
    settings("npu","temporal=0\nnpu_knots=1\ngrid_strength=0\nsharp=0");
    draw(W-1,H,OW,OH,0,0);
    draw(W,H,OW,OH,0,0);
    assert(!memcmp(plain,output,BYTES) && !g_zsr.cells);
    vkUnmapMemory(g_dev,memory);
    vkDestroyBuffer(g_dev,patterned,NULL);
    vkFreeMemory(g_dev,memory,NULL);
    patterned=VK_NULL_HANDLE;
    free(plain);
    free(edge);
    puts("PASS missed response edges, resize and disabled or unavailable pipeline");
}
#endif


static void test_abandoned_fold(void) {
    /* A direct NPU job starts after the fence. Discard the failed fold
     * without applying a correction or assuming its layouts took effect. */
    const int old_mode = fg_mode;
    fg_mode = FGE_FG_GPU;
    settings("npu","temporal=1");
    phase_at(1,960,540);
    record(single,960,540,1920,1080,40,0,VK_NULL_HANDLE,0);
    vkp_effects_input_complete(single); /* stale completion before submit */
    assert(g_npu_command==single && g_npu_recorded);
    assert(abs(draw(960,540,1920,1080,40,0)-40)<=1);
    assert(!g_npu_command && g_jsr_history.count==1);
    phase_at(2,960,540);
    record(single,960,540,1920,1080,157,0,VK_NULL_HANDLE,0);
    assert(abs(draw(960,540,1920,1080,157,0)-157)<=1);
    assert(g_jsr_history.count==1 && !g_npu_uploaded);
    /* Neuron FG with no matching canvas also uses the direct SR fence. */
    fg_mode=FGE_FG_NEURON;
    accept_canvas=can_pair=0;
    request_at(JSR_SHM_DEFAULT,4,960,540);
    settings("npu","temporal=1\nshm=" JSR_SHM_DEFAULT);
    record(single,960,540,1920,1080,58,0,VK_NULL_HANDLE,0);
    request_at(JSR_SHM_DEFAULT,5,960,540);
    assert(!receipt_written() && abs(draw(960,540,1920,1080,125,0)-125)<=1);
    assert(receipt_written() && g_jsr_history.frame==5 && g_jsr_history.count==1);
    accept_canvas=can_pair=1;
    fg_mode=old_mode;
    puts("PASS discarded direct NPU fold");
}

/* Tier 2 begins without a direct command. SR must still track the
 * recording, but this route cannot acknowledge the producer. */
static void test_unbound_input(int grid_supported) {
    fg_mode=FGE_FG_UI;
    unbound_input=1;
    settings("lite","temporal=1\nshm=" JSR_SHM_DEFAULT);
    request_at(JSR_SHM_DEFAULT,20,320,180);
    assert(abs(draw(320,180,427,240,24,grid_supported)-24)<=1 && !receipt_written());
    request_at(JSR_SHM_DEFAULT,21,320,180);
    record(single,320,180,427,240,207,grid_supported,VK_NULL_HANDLE,0);
    assert(abs(draw(320,180,427,240,207,grid_supported)-207)<=1 && !receipt_written());
    assert(g_jsr_history.count==2 && !g_jsr_submit.provisional);
    unbound_input=0;
    fg_mode=FGE_FG_OFF;
    puts("PASS discarded unbound input");
}

static void test_abandoned_pair(void) {
    fg_mode=FGE_FG_NEURON;
    can_pair=0;
    settings("npu","temporal=1\nearly_fold=1");
    phase_at(1,960,540);
    assert(abs(draw(960,540,1920,1080,24,0)-24)<=1);
    phase_at(2,960,540);
    record(single,960,540,1920,1080,207,0,VK_NULL_HANDLE,0);
    assert(!g_npu_command && !split.first); /* still negotiating */
    assert(abs(draw(960,540,1920,1080,207,0)-207)<=1 && g_jsr_history.count==2);

    /* Drop the very first input, so every missing layout transition is
     * visible to validation. A current-source prefix has already run. */
    can_pair=1;
    const char *modes[]={"early_fold=0","early_fold=1","early_fold=1\nsame_source=1"};
    for (int i=0;i<3;i++) {
        jsr_hist_destroy();
        settings("npu",modes[i]);
        phase_at(10+i,960,540);
        record(single,960,540,1920,1080,207,0,VK_NULL_HANDLE,0);
        assert(g_npu_command && !!split.tail==(i>0) && !!split.sent==(i==2));
        uint64_t display=0;
        assert(!jsr_pair_claim(g_npu_command,&display) && !display && g_npu_command);
        if (split.sent) assert(vkp_framegen_wait_idle());
        if (split.tail) OK(vkResetCommandBuffer(split.tail,0));
        split=(struct zero_fold_pass){0};
        assert(abs(draw(960,540,1920,1080,207,0)-207)<=1);
        assert(!g_jsr_submit.provisional && g_jsr_history.count==1);
        assert(abs(draw(960,540,1920,1080,207,0)-207)<=1);
    }
    fg_mode=FGE_FG_OFF;
    puts("PASS discarded paired inputs");
}

/* FG can decline after SR recorded a fold. The presenter still submits
 * the real image and waits for its fence, without claiming a paired job. */
static void test_declined_pair(void) {
    fg_mode=FGE_FG_NEURON;
    can_pair=1;
    for (int early=0;early<2;early++) {
        jsr_hist_destroy();
        settings("npu",early ? "early_fold=1" : "early_fold=0");
        phase_at(30,960,540);
        assert(abs(draw(960,540,1920,1080,24,0)-24)<=1);
        publish_correction(0,0);
        phase_at(31,960,540);
        record(single,960,540,1920,1080,207,1,VK_NULL_HANDLE,0);
        assert(!!split.tail==early && !split.sent && g_npu_recorded);
        VkCommandBuffer last=early ? split.tail : single;
        if (early) {
            OK(vkSetEvent(g_dev,hold_resolve));
            OK(vkEndCommandBuffer(single));
            OK(vkEndCommandBuffer(last));
        }
        VkCommandBuffer batch[]={single,last};
        VkSubmitInfo si={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,
            .commandBufferCount=1u+early,.pCommandBuffers=batch};
        OK(vkQueueSubmit(queue,1,&si,VK_NULL_HANDLE));
        vkp_effects_input_submitted(last);
        OK(vkQueueWaitIdle(queue));
        complete(last,0);
        assert(!g_npu_command && !g_npu_recorded && !g_jsr_submit.provisional);
        split=(struct zero_fold_pass){0};
        const uint64_t source=g_npu_delay.display.source;
        assert(source && g_npu_uploaded==source && g_jsr_history.count==2);
        const int shown=output[(540*1920+960)*4];
        assert(abs(shown-54)<=2);
        assert(draw(960,540,1920,1080,207,1)==shown);
        assert(g_npu_delay.display.source==source && g_jsr_history.count==2);
        phase_at(32,960,540);
        assert(abs(draw(960,540,1920,1080,149,0)-207)<=1);
    }
    fg_mode=FGE_FG_OFF;
    puts("PASS declined pair repeats");
}

#ifndef ZERO_GRID_RETRY
/* Exercise the guarded branch through the actual configuration, recording,
 * shader cache, claim and receipt paths. A successful submit is the only
 * point at which the fixture can see an acknowledgment. */
static void publish_tag(unsigned frame, int acknowledged) {
    test_time += 25000000;
    request_at(JSR_SHM_DEFAULT,frame,1440,810);
    requested.swap_w = requested.target_w;
    requested.swap_h = requested.target_h;
    requested.flags |= JITTER_SHM_FLAG_FEEDBACK;
    unsigned shift = 3*(frame % JITTER_SHM_RING);
    if (!(requested.pad1 & JITTER_CHAIN_MASK)) requested.pad1 |= 1u << 24;
    requested.pad1 = (requested.pad1 & ~((7u << shift) | JITTER_PREVIOUS_ACK)) |
        JITTER_IMAGES_PRESENT | ((1u + frame % 3) << shift) |
        (acknowledged ? JITTER_PREVIOUS_ACK : 0u);
    write_ledger(JSR_SHM_DEFAULT);
}

static void draw_tag(unsigned frame, unsigned serial, unsigned owner, int fresh, int ack) {
    const uint64_t stamp = requested.slots[frame % JITTER_SHM_RING].timestamp_ns;
    const struct jitter_attachment a = {4,serial,stamp,50 + frame % 3,1440,810};
    jsr_attach_source(&a,owner,0);
    write_ledger(JSR_SHM_DEFAULT);
    draw(1440,810,1920,1080,75,g_jsr_cfg.grid_mode == JSR_GRID_LITE && fresh);
    const long bytes = ledger_size(JSR_SHM_DEFAULT);
    assert(bytes == (long)sizeof(requested) + (ack ? (long)sizeof(struct jitter_queue_ack) : 0));
    if (ack) {
        struct jitter_queue_ack got;
        FILE *file = fopen(JSR_SHM_DEFAULT,"rb");
        assert(file && !fseek(file,sizeof(requested),SEEK_SET) &&
               fread(&got,1,sizeof(got),file)==sizeof(got) && !fclose(file));
        const struct jitter_queue_ack want = {stamp,frame,requested.game_pid,
            requested.seq_begin,0,requested.seq_end};
        assert(jitter_queue_state(want,got)==1);
        if (g_jsr_cfg.grid_mode == JSR_GRID_LITE) assert(got.interval_us==16667);
    }
}

/* The DD reader uses a sequence around the focus fields and a separate
 * count for game frames. Rewrite in place while it holds a read-only map. */
static void publish_focus(uint32_t game, uint32_t width, int steam, int torn, uint64_t stamp) {
    static uint64_t count;
    uint32_t header[32] = {0x46484444,1,1,game,++count,0,2+torn,width,810,120000,steam};
    uint64_t entry[2] = {25000000, stamp};
    FILE *file = fopen(JSR_FOCUS_PATH,count==1?"wb":"r+b");
    assert(file && fwrite(header,1,sizeof(header),file)==sizeof(header) &&
           fwrite(entry,1,sizeof(entry),file)==sizeof(entry) && !fclose(file));
}

static void test_proxy_phase(void) {
    requested.pad1 = 5u << 24;
    publish_tag(1030,0);
    struct jitter_attachment a = {11,1,test_time,57,1440,810};
    jsr_attach_source(&a,72,1);
    publish_focus(83,1440,0,0,test_time-100000001);
    assert(!jsr_proxy_focus(83,test_time));
    publish_focus(83,1440,1,0,test_time);
    assert(!jsr_proxy_focus(83,test_time));  /* Steam */
    publish_focus(83,1440,0,1,test_time);
    assert(!jsr_proxy_focus(83,test_time));  /* incomplete update */
    publish_focus(83,1439,0,0,test_time);
    assert(!jsr_proxy_focus(83,test_time));
    publish_focus(70,1440,0,0,test_time);
    draw(1440,810,1920,1080,75,1);
    assert(!g_jsr_history.count && ledger_size(JSR_SHM_DEFAULT)==sizeof(requested));
    publish_focus(83,1440,0,0,test_time);
    draw(1440,810,1920,1080,75,1);
    assert(g_jsr_identity.owner==72 && g_jsr_history.game==83 && g_jsr_history.surface==11);
    assert(ledger_size(JSR_SHM_DEFAULT)==sizeof(requested)+sizeof(struct jitter_queue_ack));
    assert(!jsr_proxy_focus(83,test_time+100000000)); /* stalled publisher */
    publish_tag(1031,1);
    publish_focus(83,1440,0,0,test_time);
    ++a.serial;
    a.commit_ns = test_time;
    uint64_t pick;
    jsr_attach_source(&a,71,1);
    assert(jsr_guarded_commit(&requested,test_time,&pick)==JSR_NO_MATCH);
    ++a.surface;
    jsr_attach_source(&a,72,1);
    assert(jsr_guarded_commit(&requested,test_time,&pick)==JSR_NO_MATCH);
    requested.pad1 = 6u << 24;
    publish_tag(1032,0);
    a.commit_ns = test_time;
    jsr_attach_source(&a,72,1);
    assert(jsr_guarded_commit(&requested,test_time,&pick)==JSR_LATEST && pick==1032);
    jsr_focus_close();
}

/* A matching PID cannot make a 720p publication describe an 810p
 * composition. Exercise target, swapchain and attachment independently. */
static void test_mismatched_scene(void) {
    const uint64_t locks = g_jsr_frames_locked;
    for (int i=0;i<4;++i) {
        requested.pad1 = (10u+i)<<24;
        publish_tag(1060+i,0);
        if (i==0 || i==1) { requested.target_w=1280; requested.target_h=720; }
        if (i!=1) { requested.swap_w=1280; requested.swap_h=720; }
        struct jitter_attachment a = {20,1,test_time,57,1440,810};
        if (i==3) { a.width=1280; a.height=720; } /* stretched to fill */
        jsr_attach_source(&a,83,0);
        write_ledger(JSR_SHM_DEFAULT);
        uint64_t previous = last_display;
        draw(1440,810,1920,1080,75,g_jsr_cfg.grid_mode==JSR_GRID_LITE);
        assert(!g_jsr_history.count && locks==g_jsr_frames_locked);
        assert(ledger_size(JSR_SHM_DEFAULT)==sizeof(requested));
        assert(last_display && (!previous || last_display!=previous+1));
    }
    requested.pad1 = 14u<<24;
    publish_tag(1064,0);
    requested.target_w += 5;
    draw_tag(1064,1,83,1,0);
    assert(!g_jsr_history.count);
    requested.target_w -= 1;
    draw_tag(1064,1,83,1,1);
    assert(g_jsr_history.count==1);
}

/* Model a slow first-use pipeline after identity selection. Delay the
 * dispatch thread once. Driver work and queue submission stay real. */
static PFN_vkCmdDraw normal_draw;
static void VKAPI_CALL slow_record(VkCommandBuffer cmd, uint32_t vertices,
                                   uint32_t instances, uint32_t first, uint32_t start) {
    g_vk.CmdDraw = normal_draw;
    test_time += 2000000000ull;
    normal_draw(cmd,vertices,instances,first,start);
}

static void test_commit_phase(void) {
    const char *trial = "shm=" JSR_SHM_DEFAULT "\ntemporal=1\ncommit_phase=1";
    fg_mode = FGE_FG_NEURON;
    settings("lite",trial);
    assert(g_jsr_cfg.commit_phase);
    /* Simulate a long cap transition. The new commit itself is fresh,
     * the previous producer receipt was missed and the ring is full.
     * Throw the first recovery away before submitting the retry. */
    requested = (struct jitter_shm_state){.pad1=6u<<24};
    for (int i=0;i<10;++i) {
        publish_tag(988+i,i!=0);
        draw_tag(988+i,70+i,83,1,1);
    }
    assert(g_jsr_history.count==8);
    const uint64_t history_display = last_display;
    test_time+=96000000;
    publish_tag(998,0);
    const struct jitter_attachment resumed = {4,80,test_time,50+998%3,1440,810};
    jsr_attach_source(&resumed,83,0);
    record(single,1440,810,1920,1080,75,1,VK_NULL_HANDLE,0);
    assert(g_jsr_identity.frame==998 && g_jsr_history.count==1 && !receipt_written());
    other_command();
    vkp_effects_input_begin(single,1);
    assert(g_jsr_identity.frame==997 && g_jsr_history.count==8 && !receipt_written());
    draw_tag(998,80,83,1,1);
    assert(g_jsr_history.count==1 && last_display>history_display+1);
    publish_tag(999,1);
    draw_tag(999,81,83,1,1);
    assert(g_jsr_history.count==2);
    publish_tag(1000,1);
    normal_draw = g_vk.CmdDraw;
    g_vk.CmdDraw = slow_record;
    draw_tag(1000,82,83,1,0);
    assert(g_vk.CmdDraw==normal_draw && g_jsr_identity.recorded==test_time);
    publish_tag(1001,0);
    publish_tag(1002,0);
    publish_tag(1003,0);
    draw_tag(1003,85,83,1,1);
    assert(g_jsr_identity.frame==1003 && !g_jsr_identity.recorded && g_jsr_history.count==1);
    publish_tag(1004,1);
    const struct jitter_attachment slow = {4,86,test_time,50+1004%3,1440,810};
    jsr_attach_source(&slow,83,0);
    g_vk.CmdDraw = slow_record;
    record(single,1440,810,1920,1080,75,1,VK_NULL_HANDLE,0);
    assert(g_jsr_identity.recorded && !receipt_written());
    vkp_effects_input_begin(single,1);
    assert(g_jsr_identity.frame==1003 && !g_jsr_identity.recorded && !receipt_written());
    /* The driver stalls after choosing a proven image. The next
     * attachment trails publication by one. Exercise the extended
     * image map, discard, retry and eventual return to a v1 ledger. */
    requested = (struct jitter_shm_state){.pad1=8u<<24};
    unsigned wide=0;
    for (unsigned frame=1100;frame<=1124;++frame) {
        publish_tag(frame,frame!=1100 && (frame<1112 || frame>1114));
        unsigned shift=3*(frame%JITTER_SHM_RING);
        wide &= ~(7u<<shift);
        if (frame<=1114 && frame%3==2) {
            requested.pad1 &= ~(7u<<shift);
            wide |= 7u<<shift; /* image 13 */
        }
        if (wide) {
            requested.version=JITTER_SHM_EXTENDED;
            requested.flags |= wide<<8;
        }
        assert(jitter_ledger_format(&requested));
        if (frame==1111) g_vk.CmdDraw=slow_record;
        if (frame==1112) continue;
        if (frame==1113) {
            write_ledger(JSR_SHM_DEFAULT);
            assert(g_jsr_identity.recorded && g_jsr_identity.image[14].hits==2);
            const struct jitter_attachment late = {4,102,
                requested.slots[1112%JITTER_SHM_RING].timestamp_ns,50+1112%3,1440,810};
            jsr_attach_source(&late,83,0);
            record(single,1440,810,1920,1080,75,1,VK_NULL_HANDLE,0);
            assert(g_jsr_identity.frame==1112 && g_jsr_identity.resumed &&
                   g_jsr_history.count==1 && !receipt_written());
            other_command();
            vkp_effects_input_begin(single,1);
            assert(g_jsr_identity.frame==1111 && g_jsr_identity.recorded &&
                   g_jsr_history.count==8 && !receipt_written());
            draw_tag(1112,102,83,1,0);
            assert(g_jsr_identity.frame==1112 && g_jsr_identity.resumed && g_jsr_history.count==1);
            continue;
        }
        draw_tag(frame,frame-1010,83,1,frame!=1111);
        if (frame==1114) assert(g_jsr_identity.frame==1114 && !g_jsr_identity.recorded);
        if (frame>=1121) assert(g_jsr_history.count==8);
    }
    assert(requested.version==JITTER_SHM_VERSION && !wide);
    /* Continuous lag, with no acknowledged training frames. Undo
     * the second observation for one binding before submitting it.
     * Only then can a callback following both publications use it. */
    requested = (struct jitter_shm_state){.pad1=9u<<24};
    publish_tag(1150,0);
    draw_tag(1150,120,83,1,1);
    publish_tag(1151,0);
    for (unsigned f=1151; f<=1157; ++f) {
        publish_tag(f+1,0);
        const unsigned key=1+f%3;
        const struct jitter_attachment input = {4,f-1030,
            f==1157 ? test_time : requested.slots[f%8].timestamp_ns+1,50+f%3,1440,810};
        jsr_attach_source(&input,83,0);
        if (f==1154) {
            record(single,1440,810,1920,1080,75,1,VK_NULL_HANDLE,0);
            assert(g_jsr_identity.image[key].hits==2 && !receipt_written());
            other_command();
            vkp_effects_input_begin(single,1);
            assert(g_jsr_identity.image[key].hits==1 && !receipt_written());
            jsr_attach_source(&input,83,0);
        }
        draw(1440,810,1920,1080,75,1);
        assert(!receipt_written() && g_jsr_identity.frame==f && !g_jsr_identity.uncertain);
        assert(g_jsr_identity.image[key].hits==(f<1154?1u:2u));
        assert(g_jsr_history.count==f-1149);
    }
    draw_tag(1158,128,83,1,1);
    assert(g_jsr_identity.frame==1158 && g_jsr_history.count==8);
    requested = (struct jitter_shm_state){0};
    for (int i=0;i<10;++i) {
        publish_tag(1000+i,i!=0);
        draw_tag(1000+i,1+i,83,1,1);
        assert(last_display && g_jsr_history.count==(unsigned)(i<7?i+1:8));
    }
    uint64_t previous = last_display;
    publish_tag(1010,1);
    /* Recording a tagged input is provisional too. Abandon it while
     * a different command completes. The retry still has the prior ID. */
    const struct jitter_attachment retry = {4,11,test_time,50+1010%3,1440,810};
    jsr_attach_source(&retry,83,0);
    record(single,1440,810,1920,1080,75,1,VK_NULL_HANDLE,0);
    assert(g_commit_command == single && g_commit_display == previous+1);
    uint64_t hidden = 0;
    assert(!jsr_pair_claim(single,&hidden) && !hidden);
    other_command();
    vkp_effects_input_begin(single,1);
    assert(!g_commit_command && previous == g_commit_display);
    assert(g_jsr_identity.frame == 1009 && g_jsr_history.frame == 1009 && !receipt_written());
    publish_tag(1011,0);
    draw_tag(1010,11,83,1,0); /* the later head cannot describe this commit */
    assert(g_jsr_history.count==8 && g_jsr_history.frame==1010 && last_display==previous+1);
    draw_tag(1010,11,83,0,0);
    assert(g_jsr_history.count==8 && last_display==previous+1);
    draw_tag(1011,12,83,1,1);
    assert(g_jsr_history.count==8 && last_display==previous+2);
    draw_tag(1011,12,83,0,0);
    assert(last_display==previous+2);
    draw_tag(1011,13,83,1,0); /* new attachment, stale head */
    assert(!g_jsr_history.count && last_display>previous+3);
    previous = last_display;
    publish_tag(1012,1);
    draw_tag(1012,13,83,1,1);
    assert(g_jsr_history.count==1 && last_display>previous+1);
    publish_tag(1013,1);
    draw_tag(1013,14,72,1,0); /* another program */
    assert(!g_jsr_history.count);
    previous = last_display;
    publish_tag(1014,0);
    draw_tag(1014,15,0,1,0); /* no eligible fullscreen draw */
    assert(!g_jsr_history.count && last_display>previous+1);

    /* A missing tag cannot silently disable the guard. A value other than 1 disables it. */
    publish_tag(1015,0);
    requested.pad1 = 0;
    draw_tag(1015,16,0,1,0);
    assert(last_display && !g_jsr_history.count);
    settings("lite","shm=" JSR_SHM_DEFAULT "\ncommit_phase=2");
    publish_tag(1016,1);
    draw_tag(1016,17,0,1,1);
    assert(!g_jsr_cfg.commit_phase && !last_display && !g_jsr_history.surface);

    /* Start cold on a new chain and a full unacknowledged ring. */
    settings("lite",trial);
    for (int i=0;i<8;++i) publish_tag(1017+i,0);
    requested.pad1 ^= 3u << 24;
    draw_tag(1024,25,83,1,0);
    assert(!g_jsr_history.count);
    requested.pad1 = 0;
    publish_tag(1025,0);
    draw_tag(1025,26,83,1,1);
    assert(g_jsr_history.count==1 && g_jsr_history.surface==4);

    fg_mode = FGE_FG_OFF;
    publish_tag(1026,1);
    draw_tag(1026,27,83,1,1);
    assert(!last_display && g_jsr_history.count==2 && g_jsr_history.surface==4);
    draw_tag(1026,27,83,0,0);
    assert(g_jsr_history.count==2);
    fg_mode = FGE_FG_GPU;
    publish_tag(1027,1);
    draw_tag(1027,28,0,1,0);
    assert(!g_jsr_history.count && !last_display);

    /* Apply the same owner test to the fixed-ratio matcher. */
    fg_mode = FGE_FG_NEURON;
    requested.pad1 = 2u << 24; /* new swapchain for the new surface */
    publish_tag(1028,0);
    requested.swap_w = requested.target_w = 1280;
    requested.swap_h = requested.target_h = 720;
    const struct jitter_attachment legacy = {9,1,test_time,56,1280,720};
    jsr_attach_source(&legacy,83,0);
    write_ledger(JSR_SHM_DEFAULT);
    draw(1280,720,1920,1080,75,1);
    assert(last_display && g_jsr_history.surface==9 && g_jsr_history.frame==1028);
    assert(ledger_size(JSR_SHM_DEFAULT)==(long)(sizeof(requested)+sizeof(struct jitter_queue_ack)));

    test_proxy_phase();
    test_mismatched_scene();

    requested.pad1 = 21u << 24;
    publish_tag(1060,0);
    requested.flags &= ~JITTER_SHM_FLAG_FEEDBACK;
    draw_tag(1060,1,83,1,1);
    publish_tag(1061,1);
    requested.flags &= ~JITTER_SHM_FLAG_FEEDBACK;
    requested.seq_begin ^= JITTER_PRESENT_PENDING;
    draw_tag(1061,2,83,1,0);
    assert(g_jsr_identity.frame == 1060 && !g_jsr_history.count);
    requested.seq_begin = requested.seq_end;
    draw_tag(1061,2,83,1,1);
    assert(g_jsr_history.count == 1 && g_jsr_history.frame == 1061);
    draw_tag(1061,2,83,0,0);
    assert(g_jsr_history.count == 1);

    /* The paired fold has a separate receipt and displays its own source.
     * Deny the DSP lease so no model or fallback GPU generation is needed. */
    atomic_store(&feature_lease,0);
    settings("npu",trial);
    test_mismatched_scene();
    /* Paired NPU draws carry the previous display. The gap witness
     * belongs to the current producer even while that display is old. */
    requested.pad1 = 5u << 24;
    for (int i=0;i<10;++i) {
        publish_tag(1070+i,i!=0);
        draw_tag(1070+i,50+i,83,1,1);
    }
    publish_tag(1080,1);
    normal_draw = g_vk.CmdDraw;
    g_vk.CmdDraw = slow_record;
    draw_tag(1080,60,83,1,0);
    assert(g_vk.CmdDraw==normal_draw && g_jsr_identity.frame==1080);
    assert(g_jsr_identity.recorded==test_time);
    for (int i=1;i<=4;++i) {
        test_time -= 5000000; /* four 20 ms publications */
        publish_tag(1080+i,0);
    }
    draw_tag(1084,64,83,1,1);
    assert(g_jsr_identity.frame==1084 && !g_jsr_identity.recorded && g_jsr_history.count==1);
    requested.pad1 = 4u << 24;
    publish_tag(1100,0);
    draw_tag(1100,27,83,1,1);
    previous = last_display;
    assert(g_jsr_receipt.seq && previous && g_npu_paired);
    publish_tag(1101,1);
    publish_tag(1102,0);
    draw_tag(1101,28,83,1,0);
    assert(g_jsr_history.frame==1101 && previous==last_display);
    draw_tag(1102,29,83,1,1);
    assert(g_jsr_history.frame==1102 && previous+1==last_display);
    draw_tag(1102,29,83,0,0);
    assert(previous+1==last_display);
    publish_tag(1103,1);
    before_submitted = supersede;
    draw_tag(1103,30,83,1,0);
    before_submitted = NULL;
    requested.pad1 = 0;
    publish_tag(1105,0);
    draw_tag(1105,32,72,1,0);
    assert(!g_jsr_history.count);
    previous = last_display;
    publish_tag(1106,0);
    draw_tag(1106,33,72,1,0);
    assert(last_display>previous+1 && !g_jsr_history.count);
    can_pair=0;
    requested.pad1 = 7u << 24;
    publish_tag(1107,0);
    draw_tag(1107,34,83,1,0);
    previous = last_display;
    publish_tag(1108,0);
    draw_tag(1108,35,83,1,0);
    assert(previous && last_display>previous+1);
    can_pair=1;
    draw_tag(1108,35,83,0,0);
    assert(last_display>previous+1); /* repeat with no prior paired display */
    jsr_attach_source(NULL,0,0);
    fg_mode=FGE_FG_OFF;
    printf("PASS continuous commit identity, display adjacency and receipts\n");
}

#endif

static void test_submit_receipt(int grid_supported) {
    fg_mode = FGE_FG_OFF;
    settings("off","shm=" JSR_SHM_DEFAULT);
    test_feedback_receipt();
    request_at(JSR_SHM_DEFAULT,300,128,80);
    assert(receipt_draw(NULL,0) && g_jsr_history.count==1);      /* restart */
    request_next();
    assert(receipt_draw(NULL,0) && g_jsr_history.count==2);      /* advance */
    write_ledger(JSR_SHM_DEFAULT);
    assert(!receipt_draw(NULL,0) && g_jsr_history.count==2);     /* repeat */
    request_next();
    assert(!receipt_draw(supersede,0));
    request_next();
    assert(!receipt_draw(expire,0));
    request_next();
    assert(!receipt_draw(other_process,0));
    request_next();
    assert(!receipt_draw(deactivate,0));
    request_next();
    assert(!receipt_draw(rerecord,0));
    request_next();
    assert(receipt_draw(other_command,0));
    /* One receipt per submission. */
    write_ledger(JSR_SHM_DEFAULT);
    vkp_effects_input_submitted(single);
    assert(!receipt_written());
    request_next();
    requested.flags = 0;
    write_ledger(JSR_SHM_DEFAULT);
    assert(!receipt_draw(none_offered,0) && !g_jsr_history.count); /* inactive ledger */
    request_next();
    requested.pad0 = 0;
    write_ledger(JSR_SHM_DEFAULT);
    assert(!receipt_draw(none_offered,0) && g_jsr_history.count);  /* no request */
    request_next();
    assert(receipt_draw(NULL,0));

    /* Only the recording armed by vkp_effects_input_begin can carry one. */
    request_next();
    jsr_submit_begin((VkCommandBuffer)(uintptr_t)0x456);
    jsr_submit_record(single,&requested,JSR_ADVANCE,requested.head_frame_idx);
    assert(!g_jsr_submit.receipt.seq);
    vkp_effects_input_submitted((VkCommandBuffer)(uintptr_t)0x456);
    assert(!receipt_written());

    settings("off","shm=" JSR_SHM_DEFAULT "\nphase_lag=1");
    /* Below the lag the ring lookup falls back to the head itself. */
    request_at(JSR_SHM_DEFAULT,0,128,80);
    assert(!receipt_draw(none_offered,0) && g_jsr_history.count==1);
    for (int i=0;i<3;i++) {
        request_next();
        assert(!receipt_draw(none_offered,0) && g_jsr_history.count);
    }
    settings("off","shm=" JSR_SHM_DEFAULT "\ntemporal=0");
    request_next();
    assert(!receipt_draw(none_offered,0));

    /* Another ledger path never writes the standard one, or its own. */
    settings("off","");
    for (int i=0;i<2;i++) {
        request_next();
        request_at("ledger.bin",requested.head_frame_idx,128,80);
        assert(!receipt_draw(none_offered,0) && g_jsr_history.count);
        assert(ledger_size("ledger.bin") == (long)sizeof(struct jitter_shm_state));
    }

    /* Grid Lite and Full temporal routes. */
    settings("lite","shm=" JSR_SHM_DEFAULT);
    for (int i=0;i<3;i++) {
        request_next();
        assert(receipt_draw(NULL,grid_supported));
    }
    if (grid_supported) test_lite_path();
    settings("full","shm=" JSR_SHM_DEFAULT);
    request_next();
    assert(receipt_draw(NULL,grid_supported));

    /* A refused canvas has no FG ticket. Its direct receipt follows the
     * actual input submission, including the producer identity check. */
    settings("npu","shm=" JSR_SHM_DEFAULT "\ntemporal=1");
    fg_mode = FGE_FG_NEURON;
    accept_canvas=can_pair=0;
    request_at(JSR_SHM_DEFAULT,requested.head_frame_idx+1,128,80);
    assert(receipt_draw(NULL,0));
    if (grid_supported) assert(g_npu_thr_alive && !g_npu_paired);
    else assert(!g_npu_thr_alive);
    request_next();
    assert(!receipt_draw(supersede,0));
    accept_canvas=can_pair=1;

    /* NPU SR with GPU generation offers no receipt. */
    settings("npu","shm=" JSR_SHM_DEFAULT "\ntemporal=1");
    fg_mode = FGE_FG_GPU;
    for (int i=0;i<3;i++) {
        request_at(JSR_SHM_DEFAULT,requested.head_frame_idx+1,960,540);
        before_submitted = none_offered;
        draw(960,540,1920,1080,40,0);
        before_submitted = NULL;
        assert(!receipt_written() && g_jsr_history.count==(uint32_t)i+1);
    }
    /* Paired: only the claim of the incoming fold writes, with its budget. */
    fg_mode = FGE_FG_NEURON;
    can_pair = 1;
    settings("npu","shm=" JSR_SHM_DEFAULT "\ntemporal=1\nearly_fold=0");
    unsigned paired = 0;
    for (int i=0;i<4;i++) {
        request_at(JSR_SHM_DEFAULT,requested.head_frame_idx+1,960,540);
        before_submitted = none_offered;
        draw(960,540,1920,1080,40,0);
        before_submitted = NULL;
        const unsigned period=receipt_period();
        if (!period) continue;
        /* The paired budget starts at 20.833 ms for a new process, then adapts. */
        assert(paired || period==20833);
        ++paired;
    }
    assert(paired);
    printf("PASS paired receipts unchanged=%u\n",paired);

    /* Both paired paths may wait long enough for the producer to change
     * or expire. A request inactive from the outset is still legitimate. */
    void (*changes[])(void)={supersede,other_process,expire,deactivate,NULL,NULL};
    for (int same=0;same<2;same++) {
        settings("npu",same ? "shm=" JSR_SHM_DEFAULT "\nearly_fold=1\nsame_source=1"
                           : "shm=" JSR_SHM_DEFAULT "\nearly_fold=0");
        for (int i=0;i<6;i++) {
            request_at(JSR_SHM_DEFAULT,800+10*same+i,960,540);
            if (i==5) deactivate();
            before_submitted=changes[i];
            draw(960,540,1920,1080,40,0);
            before_submitted=NULL;
            assert(!!receipt_period()==!changes[i]);
        }
    }
    puts("PASS paired receipt recheck");
    fg_mode = FGE_FG_OFF;
    settings("off","temporal=0");
    draw(128,80,192,120,75,0);
    assert(!g_npu_thr_alive);
}

/* The ledger and camera have different clocks. Present the same four
 * textured pictures with each possible starting rotation. Check the actual
 * sampling constants, including all historical taps, after GPU readback. */
static const int jitter[4][2] = {{-2,-6},{6,-2},{-6,2},{2,6}};
static unsigned sample_phase, aligned;
static void VKAPI_CALL trace_phase(VkCommandBuffer cmd, VkPipelineLayout layout,
        VkShaderStageFlags stages, uint32_t offset, uint32_t size, const void *data) {
    if (layout == g_jsr_pl) {
        const struct pc_jsr *pc = data;
        assert(!offset && size == sizeof(*pc));
        if (pc->gates[3]) {
            assert(g_verify.verdict == JSR_VERIFY_PASS);
            const float *taps[] = {pc->j0,pc->j1,pc->j2,pc->j3};
            for (unsigned n=0;n<4;n++)
                for (int axis=0;axis<2;axis++)
                    assert(taps[n][axis] == jitter[(sample_phase+4-n)%4][axis]/16.f);
            ++aligned;
        }
    } else if (layout == g_acc_prog.pl && layout) {
        const struct pc_acc *pc = data;
        assert(!offset && size == sizeof(*pc) && g_verify.verdict == JSR_VERIFY_PASS);
        for (int axis=0;axis<2;axis++) {
            assert(pc->jit[axis] == jitter[sample_phase][axis]/16.f);
            assert(!pc->st[0] || pc->jit[2+axis] == jitter[(sample_phase+3)%4][axis]/16.f);
        }
        ++aligned;
    }
    trace_motion(cmd,layout,stages,offset,size,data);
}

static void test_visible_phase(void) {
    enum { W=256, H=160, bytes=W*H*4 };
    VkDeviceMemory mem;
    uint8_t *pixels=host_buffer(4*bytes,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,&phase_pixels,&mem);
    assert(pixels);
    for (int p=0;p<4;p++) for (int y=0;y<H;y++) for (int x=0;x<W;x++) {
        double u=x-jitter[p][0]/16., v=y-jitter[p][1]/16.;
        int value=(int)lround(128.+52.*sin(.65*u+.42*v)+47.*sin(.31*u-.77*v));
        uint8_t *q=pixels+p*bytes+4*(y*W+x);
        q[0]=q[1]=q[2]=(uint8_t)value;
        q[3]=255;
    }
    g_vk.CmdPushConstants = trace_phase;
    for (int tsr=1;tsr>=0;tsr--) for (unsigned rotation=0;rotation<4;rotation++) {
        settings("off","temporal=0");
        settings("off",tsr ? "temporal=1\nverify_jitter=2\nauto_skip_taa=1" :
                            "temporal=1\ntsr=0\nverify_jitter=2\nauto_skip_taa=1");
        unsigned prior=aligned;
        for (int i=0;i<58;i++) {
            phase_at(i,W,H);
            sample_phase=(i+rotation)%4;
            phase_offset=sample_phase*bytes;
            draw(W,H,384,240,0,0);
            assert(g_verify.verdict != JSR_VERIFY_SKIP);
        }
        assert(g_verify.rotation==(int)rotation && aligned>prior);
        assert(g_acc.c.valid==tsr);
        printf("PASS visible phase rotation=%u tsr=%d verified draws=%u\n",rotation,tsr,aligned-prior);
    }
    g_vk.CmdPushConstants = trace_motion;
    vkUnmapMemory(g_dev,mem);
    vkDestroyBuffer(g_dev,phase_pixels,NULL);
    vkFreeMemory(g_dev,mem,NULL);
    phase_pixels=VK_NULL_HANDLE;
}

#ifdef ZERO_GRID_RETRY
int private_htp(void) { abort(); }
int private_hvx(void) { abort(); }

enum { W=1440,H=810,OW=1920,OH=1080, BYTES=OW*OH*4, SAMPLES=7 };
/* Each control and its retry use separate Vulkan devices. Keep the
 * seven uninterrupted frames in CPU memory for byte comparison. */
static int interrupted;
static unsigned char *reference;

static void grid_retry(void) {
    VkDeviceMemory mem;
    unsigned char *src=host_buffer(W*H*4,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,&patterned,&mem);
    assert(src);
    fg_mode=unbound_input ? FGE_FG_UI : FGE_FG_GPU;
    settings("lite","temporal=1\ntsr=0\nverify_jitter=0");    /* the four-phase route: its histories are counted below */
    int sample=0;
    for (int f=0;f<=13;f++) {
        for (int y=0;y<H;y++) for (int x=0;x<W;x++) {
            unsigned char *p=src+(y*W+x)*4;
            p[0]=24+((27*(x+f)+5*y+((x+f)*y)%131)%208);
            p[1]=30+(((x*y)%29+2*x+3*(f/3)+6*y)%194);
            p[2]=20+(((x*7+y*2+(f<=10?0:9))%35)+((x/17)%2)*148);
            p[3]=255;
        }
        phase_at(f,W,H);
        if (interrupted && (f==0 || f==10 || f==12)) {
            /* No queue submit or callback. The next draw resets this command. */
            uint64_t before=test_time;
            int next=f ? (g_jsr_head+1)%g_jsr_slots : 0;
            struct jsr_acc_label saved=g_acc_label[next];
            record(single,W,H,OW,OH,0,1,VK_NULL_HANDLE,0);
            assert(g_jsr_submit.provisional==single && g_jsr_submit.unbound==unbound_input);
            assert(g_jsr_previous.history.count==(f ? 8 : 0));
            assert(!f || g_jsr_previous.history.frame==(f==10 ? 9u : 11u));
            if (f==10) {
                /* An abandoned command must roll back phase metadata as
                 * well as the source cursor, even across a rotation. */
                assert(g_jsr_head==next);
                g_acc_label[next].rotation=(saved.rotation+1)&3;
                vkp_effects_input_begin(unbound_input ? VK_NULL_HANDLE : single,1);
                struct jsr_acc_label prior=g_acc_label[next];
                assert(prior.rotation==saved.rotation && prior.pid==saved.pid &&
                       prior.pattern==saved.pattern && prior.yflip==saved.yflip);
            }
            test_time=before; /* same accepted timestamps as the control */
        }
        if (f==12) continue; /* skip this source in both arms */
        for (int repeat=0;repeat<1+(f==0 || f==10);repeat++) {
            draw(W,H,OW,OH,0,!repeat);
            assert(g_jsr_grid_cached==JSR_CONT_LITE && g_hd_cont_pipe && !g_npu_thr_alive);
            assert(!g_jsr_submit.provisional && g_jsr_history.frame==(uint64_t)f);
            if (f>1 && f<10) continue;
            const uint32_t depth = f==13 ? 1 : f<2 ? f+1 : 8;
            assert(g_jsr_history.count==depth);
            assert(!!g_motion_history.valid==(f==10 || f==11));
            assert(sample<SAMPLES);
            unsigned char *expected=reference+BYTES*sample++;
            if (!interrupted) {
                int low=255,high=0;
                for (int i=0;i<BYTES;i+=4) {
                    if (output[i]<low) low=output[i];
                    if (output[i]>high) high=output[i];
                }
                assert(high-low>100);
                memcpy(expected,output,BYTES);
            } else {
                int changes=0;
                for (int i=0;i<BYTES;++i) changes+=expected[i]!=output[i];
                printf("f=%d repeat=%d history=%u changed=%d/%d\n",f,repeat,g_jsr_history.count,changes,BYTES);
                assert(!changes);
            }
        }
    }
    assert(sample==SAMPLES);
    vkUnmapMemory(g_dev,mem);
    vkDestroyBuffer(g_dev,patterned,NULL);
    vkFreeMemory(g_dev,mem,NULL);
    patterned=VK_NULL_HANDLE;
}
#endif

static void session(VkInstance instance, VkPhysicalDevice pd, int grid_supported) {
    VkPhysicalDeviceFeatures2 f={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f.features.shaderStorageImageExtendedFormats = grid_supported;
    VkPhysicalDeviceVulkan12Features v12={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    f.pNext=&v12;
    struct zero_fold_features features;
    int timeline=grid_supported && zero_fold_timeline(&features,&f,pd,
        vkGetPhysicalDeviceProperties,vkGetPhysicalDeviceFeatures2);
    if (!timeline) f.pNext=NULL;
    float priority=1;
    VkDeviceQueueCreateInfo qi={.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,.queueFamilyIndex=0,
        .queueCount=1,.pQueuePriorities=&priority};
    VkDeviceCreateInfo di={.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.queueCreateInfoCount=1,
        .pQueueCreateInfos=&qi,.pNext=timeline?&features.root:grid_supported?&f:NULL};
    VkDevice dev;
    OK(vkCreateDevice(pd,&di,NULL,&dev));
    vkGetDeviceQueue(dev,0,0,&queue);
#define LOAD(n) g_vk.n=(PFN_vk##n)vkGetInstanceProcAddr(instance,"vk"#n);
    VK_GLOBAL_FUNCS(LOAD) VK_INSTANCE_FUNCS(LOAD)
#undef LOAD
#define LOAD(n) g_vk.n=(PFN_vk##n)vkGetDeviceProcAddr(dev,"vk"#n);
    VK_DEVICE_FUNCS(LOAD)
#undef LOAD
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(pd,&mp);
    vkp_effects_bind_device(dev,pd,&mp);
    vkp_effects_device_features(di.pNext);
#ifdef ZSR_KNOT_BUFFER
    test_knot_import();
#endif
    assert(g_grid_extended == grid_supported);
    VkCommandPool pool;
    VkCommandPoolCreateInfo pc={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,.queueFamilyIndex=0};
    OK(vkCreateCommandPool(dev,&pc,NULL,&pool));
    VkCommandBufferAllocateInfo ai={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool=pool,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
    OK(vkAllocateCommandBuffers(dev,&ai,&single));
    fold_pool=pool;
    VkFenceCreateInfo fi={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,.flags=VK_FENCE_CREATE_SIGNALED_BIT};
    VkEventCreateInfo ei={.sType=VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
    OK(vkCreateFence(dev,&fi,NULL,&full));
    OK(vkCreateEvent(dev,&ei,NULL,&hold_resolve));
    output=host_buffer(READBACK_COPIES*2048*1152*4,VK_BUFFER_USAGE_TRANSFER_DST_BIT,&readback,&readback_mem);
    assert(output);
#ifdef ZERO_GRID_RETRY
    grid_retry();
#else
    g_vk.CmdPushConstants = trace_motion;
#ifdef ZERO_DISPLAY_FILTER
    test_filter_capacity();
    test_scaler_startup();
#endif
    run(grid_supported);
    test_motion_failures();
    test_accumulator();
    test_pair_refusal(grid_supported);
#if defined(ZERO_HTP_DIRECT_R8) && ZERO_HTP_DIRECT_R8
    run_cells(pool,grid_supported);
#endif
    test_submit_receipt(grid_supported);
    for (int tsr=1;tsr>=0;tsr--) {
        test_abandoned_input("lite",320,180,427,240,grid_supported,tsr);
        test_abandoned_input("full",320,180,480,270,grid_supported,tsr);
        if (tsr) test_abandoned_input("any",320,180,427,240,1,tsr);
    }
    test_abandoned_fold();
    test_unbound_input(grid_supported);
    test_any(grid_supported);
#ifdef ZERO_DISPLAY_FILTER
    test_display_filter();
#endif
    test_knots(grid_supported);
#if __has_include("zsr_missed_frag.h")
    test_missed();
#endif
    test_short_stay();
    test_abandoned_pair();
    test_declined_pair();
    if (grid_supported) {
        test_visible_phase();
        test_commit_phase();
        const int parallel=timeline && !JSR_DIRECT_R8;
        test_feature_timing(1079,607,1440,900,parallel);
        test_feature_timing(1440,810,1920,1080,parallel);
        test_feature_timing(1536,864,2048,1152,parallel);
    }
#endif
    jsr_img_destroy(&scene);
    vkUnmapMemory(dev,readback_mem);
    vkDestroyBuffer(dev,readback,NULL);
    vkFreeMemory(dev,readback_mem,NULL);
    vkp_effects_destroy();
    assert(!g_jsr_pipe && !g_spatial_pipe && !g_detail_pipe && !g_detail_attempted);
    assert(!g_scene_pipe && !g_scene_pl && !g_scene_attempted);
    assert(!g_motion_program.pipe && !g_motion_history.pool);
    assert(!g_acc_prog.state && !g_acc.state && !g_acc.pool);
    assert(!split.first);
    zero_fold_destroy(dev,&fold_slot);
    vkDestroyEvent(dev,hold_resolve,NULL);
    vkDestroyFence(dev,full,NULL);
    vkDestroyCommandPool(dev,pool,NULL);
    vkDestroyDevice(dev,NULL);
}

#ifdef ZERO_GRID_RETRY
int main(int argc,char **argv) {
    setvbuf(stdout,NULL,_IOLBF,0);
    assert(getenv("ZERO_TEMP_TEST"));
#ifdef __ANDROID__
    if (argc!=2 || argv[1][0]!='/' || argv[1][strlen(argv[1])-1]!='/') {
        fputs("usage: grid_retry /absolute/driver/\n",stderr);
        return 2;
    }
    char tmp[]="grid-retry.XXXXXX", cwd[4096];
    assert(mkdtemp(tmp) && !chdir(tmp));
    assert(getcwd(cwd,sizeof(cwd)));
    void *lib=adrenotools_open_libvulkan(RTLD_LOCAL|RTLD_NOW,ADRENOTOOLS_DRIVER_CUSTOM,cwd,
                                        argv[1],argv[1],"libvulkan_freedreno.so",NULL,NULL);
#else
    assert(argc==1);
    void *lib=dlopen("libvulkan.so.1",RTLD_LOCAL|RTLD_NOW);
#endif
    assert(lib);
    vkGetInstanceProcAddr=(PFN_vkGetInstanceProcAddr)dlsym(lib,"vkGetInstanceProcAddr");
    assert(vkGetInstanceProcAddr);
    vkCreateInstance=(PFN_vkCreateInstance)vkGetInstanceProcAddr(NULL,"vkCreateInstance");
    assert(vkCreateInstance);
    VkApplicationInfo app={.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO,.apiVersion=VK_API_VERSION_1_2};
    VkInstanceCreateInfo info={.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,.pApplicationInfo=&app};
    VkInstance instance;
    OK(vkCreateInstance(&info,NULL,&instance));
#define LOAD(n) vk##n=(PFN_vk##n)vkGetInstanceProcAddr(instance,"vk"#n);
    VK_INSTANCE_FUNCS(LOAD) VK_DEVICE_FUNCS(LOAD) HOST_VK_EXTRA(LOAD)
#undef HOST_VK_EXTRA
#undef LOAD
    uint32_t count=1;
    VkPhysicalDevice pd;
    VkResult found=vkEnumeratePhysicalDevices(instance,&count,&pd);
    assert((found==VK_SUCCESS||found==VK_INCOMPLETE) && count);
    VkPhysicalDeviceFeatures features;
    vkGetPhysicalDeviceFeatures(pd,&features);
    assert(features.shaderStorageImageExtendedFormats);
    VkPhysicalDeviceDriverProperties driver={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 props={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,.pNext=&driver};
    vkGetPhysicalDeviceProperties2(pd,&props);
    printf("driver=%d %s %s gpu=%s\n",driver.driverID,driver.driverName,driver.driverInfo,props.properties.deviceName);
#ifdef __ANDROID__
    assert(driver.driverID==VK_DRIVER_ID_MESA_TURNIP);
#endif
    reference=malloc(SAMPLES*BYTES);
    assert(reference);
    for (unbound_input=0;unbound_input<2;unbound_input++) {
        for (interrupted=0;interrupted<2;interrupted++) session(instance,pd,1);
        printf("PASS Grid Lite 1440x810->1920x1080 %s changed=0/%d\n",
               unbound_input ? "unbound":"direct",SAMPLES*BYTES);
    }
    free(reference);
    vkDestroyInstance(instance,NULL);
}
#else
int main(void) {
    assert(getenv("ZERO_TEMP_TEST"));
    VkApplicationInfo app={.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO,.apiVersion=VK_API_VERSION_1_2};
    VkInstanceCreateInfo info={.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,.pApplicationInfo=&app};
    VkInstance instance;
    OK(vkCreateInstance(&info,NULL,&instance));
    uint32_t n=1;
    VkPhysicalDevice pd;
    VkResult r=vkEnumeratePhysicalDevices(instance,&n,&pd);
    assert((r==VK_SUCCESS||r==VK_INCOMPLETE) && n);
    VkPhysicalDeviceFeatures supported;
    vkGetPhysicalDeviceFeatures(pd,&supported);
    assert(supported.shaderStorageImageExtendedFormats);
    session(instance,pd,1);
    session(instance,pd,0);
    vkDestroyInstance(instance,NULL);
    printf("PASS early folds read behind blocked resolves=%u\n",early_reads);
    printf("PASS submission receipts written=%u withheld=%u\n",receipts_written,receipts_withheld);
    printf("PASS effects_chain frames=%u devices=2\n",checks);
}
#endif
