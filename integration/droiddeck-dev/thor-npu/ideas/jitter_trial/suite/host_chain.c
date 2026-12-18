/* Exercise the actual patched DD effects chain on Linux. No Android session,
 * game, FastRPC service or target hardware. Run only via host_chain.py. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <time.h>

#define JSR_CONF_PATH "compositor.conf"
static _Atomic uint64_t test_time = 1000000000ull;
static int simulated_time(clockid_t id, struct timespec *ts) {
    if (id != CLOCK_MONOTONIC) return clock_gettime(id, ts);
    const uint64_t ns = test_time;
    *ts = (struct timespec){ns / 1000000000, ns % 1000000000};
    return 0;
}
#define clock_gettime simulated_time
#include "effects_chain.c"
#undef clock_gettime
#include "zero_fold.h"
struct vk_api g_vk;
static int fg_mode = FGE_FG_OFF;
static int can_pair = 1;
static VkQueue queue;
static VkCommandBuffer single;
static VkCommandPool fold_pool;
static struct zero_fold_slot fold_slot;
static struct zero_fold_pass split;
static VkFence full;
static VkEvent hold_resolve;
static unsigned early_reads, early_logs;
static VkBuffer readback;
static VkDeviceMemory readback_mem;
static unsigned char *output;
static struct jsr_img scene;
static unsigned checks;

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
int vkp_framegen_wait_idle(void) { OK(vkDeviceWaitIdle(g_dev)); return 1; }
void vkp_queue_settle(void) { OK(vkQueueWaitIdle(queue)); }
int vkp_completion_unknown(void) { return 0; }
uint64_t vkp_queue_mark(void) { return 0; }
void blendp_forget_image(VkImage image) { (void)image; }
const char *vkp_gpu_name(void) { return "host replay"; }
int vkp_framegen_queues(void) { return 0; }
int vkp_framegen_lsfg_npu(void) { return 0; }
int vkp_pass_can_queue(void) { return fg_mode == FGE_FG_NEURON; }
int fge_neuron_conf_mode(void) { return fg_mode; }
int fge_neuron_can_pair(void) { return can_pair; }
/* The test owns the published residual below. No socket or SDK is used. */
int fge_dsp_begin(void) { return 0; }
void fge_dsp_retire(int fd) { (void)fd; abort(); }
void fge_dsp_end(void) { abort(); }

int vkp_pass_wait_source(VkCommandBuffer cmd, VkSemaphore sem, uint64_t value, uint64_t *reader) {
    (void)cmd; (void)sem; (void)value; (void)reader; return 0;
}
VkFence vkp_pass_fold_now(VkCommandBuffer cmd, void (*motion)(VkCommandBuffer)) {
    (void)cmd; (void)motion; abort();
}
VkCommandBuffer vkp_pass_fold(VkCommandBuffer cmd) {
    assert(cmd == single && !split.first);
    VkCommandBuffer tail = zero_fold_begin(g_dev,fold_pool,&fold_slot,full,&split,cmd);
    assert(split.first == cmd && tail == split.tail && tail != cmd);
    OK(vkResetEvent(g_dev,hold_resolve));
    vkCmdWaitEvents(tail,1,&hold_resolve,VK_PIPELINE_STAGE_HOST_BIT,
                    VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,NULL,0,NULL,0,NULL);
    return tail;
}

static void settings(const char *grid, const char *extra) {
    FILE *file = fopen(JSR_CONF_PATH, "w");
    assert(file);
    fprintf(file, "enable=1\ngrid=%s\nshm=ledger.bin\nauto_skip_taa=0\n%s\n", grid, extra);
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
    vkp_effects_input_begin(cmd,fg_mode != FGE_FG_OFF);
    barrier(cmd,scene.img,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,0,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT);
    const float v = (float)value / 255.f;
    VkClearColorValue color = {.float32 = {v,v,v,1.f}};
    VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    vkCmdClearColorImage(cmd,scene.img,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&color,1,&all);
    int rw=0,rh=0;
    uint64_t prior = g_jsr_frames_run, uses = g_jsr_frames_grid;
    VkImage real=vkp_effects_run(cmd,scene.img,w,h,ow,oh,&rw,&rh);
    if (split.tail) cmd = split.tail;
    assert(real && rw==ow && rh==oh && g_jsr_frames_run==prior+1);
    assert(g_jsr_frames_grid==uses+expected_grid);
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

static int draw(int w, int h, int ow, int oh, int value, int expected_grid) {
    assert(!split.first);
    record(single,w,h,ow,oh,value,expected_grid,VK_NULL_HANDLE,0);
    uint64_t display = 0;
    if (split.tail) {
        int unsettled = 0;
        OK(zero_fold_submit(g_dev,queue,&split,full,&unsettled));
        assert(unsettled && !jsr_pair_claim(single,&display));
        uint64_t ticket = jsr_pair_claim(split.tail,&display);
        assert(ticket && !jsr_pair_claim(split.tail,&display));
        OK(vkWaitForFences(g_dev,1,&split.ready,VK_TRUE,1000000000ull));
        /* The resolve is blocked. Only the current source's input may be
         * read, even if the previous correction was consumed in this draw. */
        assert(vkGetEventStatus(g_dev,hold_resolve)==VK_EVENT_RESET);
        assert(vkGetFenceStatus(g_dev,full)==VK_NOT_READY);
        const int slot = ticket & 1;
        const uint8_t *bytes = g_npu_in_ptr[slot];
        assert(bytes);
        if (g_npu_in_invalidate[slot]) {
            const VkMappedMemoryRange r={.sType=VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                .memory=g_npu_in_mem[slot],.size=VK_WHOLE_SIZE};
            OK(vkInvalidateMappedMemoryRanges(g_dev,1,&r));
        }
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
        uint64_t ticket = fg_mode == FGE_FG_NEURON ? jsr_pair_claim(single,&display) : 0;
        OK(vkQueueWaitIdle(queue));
        complete(single,ticket);
    }
    return output[(oh/2*ow + ow/2)*4];
}

/* Use the exact CPU publication format to check the source selected by
 * the shader. A real network's correction would vary with the scene. */
static void publish_correction(int wrong_source, int wrong_time) {
    assert(g_npu_thr_alive && !g_npu_req_pending && g_npu_delay.pending.source);
    pthread_mutex_lock(&g_npu_mu);
    g_npu_out_ready_idx = 1 - g_npu_out_ready_idx;
    memset(g_npu_out_ptr[g_npu_out_ready_idx], 160, 1920*1080);
    g_npu_out_iw = g_npu_buf_iw; g_npu_out_ih = g_npu_buf_ih;
    g_npu_out_ow = 1920; g_npu_out_oh = 1080;
    g_npu_out_side = g_npu_out_iw == 1280 ? 3 : 4;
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
    g_vk.CmdBlitImage = vkCmdBlitImage;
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
    settings("off","temporal_detail=1");
    assert(abs(draw(128,80,192,120,75,0)-75)<=1);
    assert(g_jsr_head==head && g_jsr_history.count==8 && g_detail_pipe);
    assert(jsr_resolve_pipeline(1)==g_detail_pipe && jsr_resolve_pipeline(0)==g_spatial_pipe);
    VkPipeline detail = g_detail_pipe;
    settings("off","temporal_detail=0");
    draw(128,80,192,120,75,0);
    assert(g_jsr_head==head && g_jsr_history.count==8 && g_detail_pipe==detail);
    assert(jsr_resolve_pipeline(1)==g_jsr_pipe);
    phase(12);
    draw(128,80,192,120,75,0);
    assert(g_jsr_history.count==1);
    test_scene(grid_supported);
    draw(128,80,200,120,75,0);
    assert(g_res_img.w==1 && !g_grid_fb[0]);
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

static void session(VkInstance instance, VkPhysicalDevice pd, int grid_supported) {
    VkPhysicalDeviceFeatures2 f={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f.features.shaderStorageImageExtendedFormats = grid_supported;
    float priority=1;
    VkDeviceQueueCreateInfo qi={.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,.queueFamilyIndex=0,
        .queueCount=1,.pQueuePriorities=&priority};
    VkDeviceCreateInfo di={.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.queueCreateInfoCount=1,
        .pQueueCreateInfos=&qi,.pNext=grid_supported?&f:NULL};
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
    output=host_buffer(READBACK_COPIES*1920*1080*4,VK_BUFFER_USAGE_TRANSFER_DST_BIT,&readback,&readback_mem);
    assert(output);
    g_vk.CmdPushConstants = trace_motion;
    run(grid_supported);
    test_motion_failures();
    test_pair_refusal(grid_supported);
#if defined(ZERO_HTP_DIRECT_R8) && ZERO_HTP_DIRECT_R8
    run_cells(pool,grid_supported);
#endif
    jsr_img_destroy(&scene);
    vkUnmapMemory(dev,readback_mem);
    vkDestroyBuffer(dev,readback,NULL);
    vkFreeMemory(dev,readback_mem,NULL);
    vkp_effects_destroy();
    assert(!g_jsr_pipe && !g_spatial_pipe && !g_detail_pipe && !g_detail_attempted);
    assert(!g_scene_pipe && !g_scene_pl && !g_scene_attempted);
    assert(!g_motion_program.pipe && !g_motion_history.pool);
    assert(!split.first);
    zero_fold_destroy(dev,&fold_slot);
    vkDestroyEvent(dev,hold_resolve,NULL);
    vkDestroyFence(dev,full,NULL);
    vkDestroyCommandPool(dev,pool,NULL);
    vkDestroyDevice(dev,NULL);
}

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
    printf("PASS effects_chain frames=%u devices=2\n",checks);
}
