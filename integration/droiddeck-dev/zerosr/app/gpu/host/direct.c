/* Host-only coverage for ReallyZero's RGBA8 store and transfer fallback.
 * The probe uses the unmodified DD adapter, output image and shaders.
 * Withhold the one capability from ZeroFG alone on the second run. */
#define main gpu_probe_main
#include "../check.c"
#undef main
#include <math.h>

static PFN_vkGetPhysicalDeviceFormatProperties get_format;
static PFN_vkCmdBlitImage blit;
static PFN_vkCmdCopyImage copy_image;
static unsigned copies;
static PFN_vkCreateBuffer create_buffer;
static PFN_vkDeviceWaitIdle wait_idle;
static unsigned fail_wait, waits;
static PFN_vkCmdFillBuffer fill_buffer;
static VkDeviceSize storage_bytes;
static unsigned hide_storage, blits, fills, parameters;

#ifdef ZERO_PROBE_CACHE
/* Exercise the weak adapter import and the cache-disabled path. The
 * engine fixture separately alternates a real cache and a null handle. */
static unsigned requests;
VkPipelineCache vkp_effects_pipeline_cache(VkDevice device) {
    NEED(device && device==g_dev,FG_ENGINE);
    ++requests;
    return VK_NULL_HANDLE;
}
#endif

/* Measure the requests, independent of the driver's allocation granularity.
 * These callbacks see only ReallyZero, never Grid or the test staging buffers. */
static VkResult VKAPI_CALL test_create_buffer(VkDevice dev,const VkBufferCreateInfo *info,
        const VkAllocationCallbacks *alloc,VkBuffer *buffer) {
    if (info->usage & VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) storage_bytes+=info->size;
    return create_buffer(dev,info,alloc,buffer);
}

static void VKAPI_CALL test_fill(VkCommandBuffer cmd,VkBuffer buffer,VkDeviceSize start,
        VkDeviceSize size,uint32_t value) {
    ++fills;
    if (size == 4) ++parameters;
    fill_buffer(cmd,buffer,start,size,value);
}

static void VKAPI_CALL test_format(VkPhysicalDevice pd,VkFormat fmt,VkFormatProperties *props) {
    get_format(pd,fmt,props);
    if (hide_storage && fmt==FX_FORMAT)
        props->optimalTilingFeatures &= ~VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT;
}

static void VKAPI_CALL test_blit(VkCommandBuffer cb,VkImage src,VkImageLayout src_layout,
        VkImage dst,VkImageLayout dst_layout,uint32_t count,const VkImageBlit *regions,VkFilter filter) {
    NEED(dst==midpoint.img,FG_CONTENT);
    ++blits;
    blit(cb,src,src_layout,dst,dst_layout,count,regions,filter);
}

static void VKAPI_CALL test_copy(VkCommandBuffer cb,VkImage src,VkImageLayout src_layout,
        VkImage dst,VkImageLayout dst_layout,uint32_t count,const VkImageCopy *regions) {
    NEED(count==1 && regions->extent.width==OUT_W && regions->extent.height==OUT_H,FG_CONTENT);
    ++copies;
    copy_image(cb,src,src_layout,dst,dst_layout,count,regions);
}

static VkResult VKAPI_CALL test_idle(VkDevice device) {
    ++waits;
    return fail_wait ? VK_ERROR_OUT_OF_HOST_MEMORY : wait_idle(device);
}

static PFN_vkVoidFunction VKAPI_CALL test_device(VkDevice dev,const char *name) {
    PFN_vkVoidFunction fn=g_vk.GetDeviceProcAddr(dev,name);
    if (fn && !strcmp(name,"vkDeviceWaitIdle")) {
        wait_idle=(PFN_vkDeviceWaitIdle)fn;
        return (PFN_vkVoidFunction)test_idle;
    }
    if (fn && !strcmp(name,"vkCreateBuffer")) {
        create_buffer=(PFN_vkCreateBuffer)fn;
        return (PFN_vkVoidFunction)test_create_buffer;
    }
    if (fn && !strcmp(name,"vkCmdFillBuffer")) {
        fill_buffer=(PFN_vkCmdFillBuffer)fn;
        return (PFN_vkVoidFunction)test_fill;
    }
    if (fn && !strcmp(name,"vkCmdCopyImage")) {
        copy_image=(PFN_vkCmdCopyImage)fn;
        return (PFN_vkVoidFunction)test_copy;
    }
    if (fn && !strcmp(name,"vkCmdBlitImage")) {
        blit=(PFN_vkCmdBlitImage)fn;
        return (PFN_vkVoidFunction)test_blit;
    }
    return fn;
}

static PFN_vkVoidFunction VKAPI_CALL test_instance(VkInstance in,const char *name) {
    if (!strcmp(name,"vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)test_device;
    if (!strcmp(name,"vkGetPhysicalDeviceFormatProperties")) return (PFN_vkVoidFunction)test_format;
    return vk_loader_gipa()(in,name);
}

/* Record speculative work against the most recent real image. No upload,
 * draw or queue submission from this attempt reaches the GPU. */
static void discard_pair(unsigned seq,unsigned count,unsigned written,int cold) {
    const unsigned before=blits;
    parameters=copies=0;
    checked(g_vk.ResetCommandBuffer(cmd,0));
    VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    checked(g_vk.BeginCommandBuffer(cmd,&begin));
    struct fx_target *dst=&g_t[0];
    transition(dst->img,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL);
    transition(midpoint.img,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL);
    /* This speculative group has a different count from the x2 check. */
    zfg_set_phases(NULL,0);
    zfg_process(cmd,dst->img,dst->view,OUT_W,OUT_H,FX_FORMAT,seq,count);
    for (unsigned i=0;i<written;++i)
        zfg_generate(cmd,i,count,midpoint.img,midpoint.view,OUT_W,OUT_H);
    NEED(zfg_group_complete(count)==(written==count),FG_ENGINE);
    NEED(parameters==(cold?8:0) && copies==(written==count),FG_ENGINE);
    NEED(blits==before+written*hide_storage,FG_ENGINE);
    blits=before;
    checked(g_vk.EndCommandBuffer(cmd));
    zfg_discard_history_update();
    zfg_discard_history_update();  /* Both abort and teardown may report it. */
    NEED(!zfg_group_complete(count),FG_ENGINE);
    float accepted,rate;
    zfg_telemetry(&accepted,&rate);
    NEED(accepted==(cold?0:1),FG_ENGINE);
    const float midpoint_phase=.5f;
    zfg_set_phases(&midpoint_phase,1);
}

/* A bad explicit schedule cannot become evenly spaced, leave a usable
 * prefix, or borrow slots from the last group. B still updates history. */
static void schedules(struct jsr_img *ring) {
    static const struct {
        unsigned supplied, count, valid;
        float times[4];
    } cases[]={
        {3,3,0,{.25f,.5f,.5f}}, {3,3,0,{.25f,.75f,.5f}},
        {2,2,0,{.5f,.5f}}, {2,2,0,{.75f,.25f}},
        {3,3,0,{.25f,NAN,.75f}}, {2,2,0,{.25f,INFINITY}},
        {1,1,0,{-INFINITY}}, {1,1,0,{-1.f}}, {1,1,0,{1.1f}},
        {2,2,0,{0.f,.5f}}, {2,2,0,{.5f,1.f}},
        {4,3,0,{.2f,.4f,.6f,.8f}}, {2,1,0,{.25f,.75f}},
        {1,2,0,{.25f}}, {1,1,1,{.75f}}, {2,2,1,{.25f,.75f}},
        {3,3,1,{1.f/255,.5f,254.f/255}}
    };
    struct fx_target *dst=&g_t[0];
    VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    zfg_set_phases(NULL,1);
    NEED(zfg_phase(0,1)==0.f,FG_ENGINE);
    const float third=1.f/3;
    zfg_set_phases(&third,UINT32_MAX);
    NEED(zfg_phase(0,1)==0.f,FG_ENGINE);
    unsigned seq=11;
    for (unsigned k=0;k<sizeof(cases)/sizeof(*cases);++k) {
        const unsigned count=cases[k].count, valid=cases[k].valid;
        zfg_set_phases(cases[k].times,cases[k].supplied);
        for (unsigned i=0;i<count;++i) NEED(zfg_phase(i,count)==(valid?cases[k].times[i]:0.f),FG_ENGINE);
        NEED(zfg_phase(count,count)==0.f,FG_ENGINE);
        copies=fills=0;
        checked(g_vk.ResetCommandBuffer(cmd,0));
        checked(g_vk.BeginCommandBuffer(cmd,&begin));
        zfg_process(cmd,dst->img,dst->view,OUT_W,OUT_H,FX_FORMAT,seq,count);
        NEED(copies==!valid,FG_ENGINE);
        for (unsigned i=0;i<count;++i)
            zfg_generate(cmd,i,count,ring[i].img,ring[i].view,OUT_W,OUT_H);
        NEED(copies==1 && (fills!=0)==valid,FG_ENGINE);
        for (unsigned i=1;i<=3;++i) NEED(zfg_group_complete(i)==(valid && i==count),FG_CONTENT);
        checked(g_vk.EndCommandBuffer(cmd));
        if (k==0 || (valid && count==1)) {
            /* Submit the real alone on rejection, then a late singleton.
             * Only submitted groups may change the accepted count. */
            checked(g_vk.ResetFences(g_dev,1,&fence));
            VkSubmitInfo si={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&cmd};
            checked(g_vk.QueueSubmit(queue,1,&si,fence));
            zfg_commit_history_update();
            checked(g_vk.WaitForFences(g_dev,1,&fence,VK_TRUE,3000000000ull));
            float accepted,rate;
            zfg_telemetry(&accepted,&rate);
            NEED(accepted==(valid?count:0),FG_ENGINE);
            ++seq;
        } else zfg_discard_history_update();
        NEED(!zfg_group_complete(count),FG_ENGINE);
    }
    /* Out-of-order and repeated callbacks must also invalidate a group.
     * A later call in the expected order cannot recover its earlier prefix. */
    const float subset[]={.25f,.75f};
    const struct { unsigned prefix, index, count; } callbacks[]={
        {0,1,2}, {1,0,2}, {0,0,1}
    };
    for (unsigned k=0;k<sizeof(callbacks)/sizeof(*callbacks);++k) {
        copies=0;
        zfg_set_phases(subset,2);
        checked(g_vk.ResetCommandBuffer(cmd,0));
        checked(g_vk.BeginCommandBuffer(cmd,&begin));
        zfg_process(cmd,dst->img,dst->view,OUT_W,OUT_H,FX_FORMAT,seq,2);
        if (callbacks[k].prefix) zfg_generate(cmd,0,2,ring[0].img,ring[0].view,OUT_W,OUT_H);
        zfg_generate(cmd,callbacks[k].index,callbacks[k].count,ring[0].img,ring[0].view,OUT_W,OUT_H);
        for (unsigned i=0;i<2;++i)
            zfg_generate(cmd,i,2,ring[i].img,ring[i].view,OUT_W,OUT_H);
        NEED(copies==1 && !zfg_group_complete(1) && !zfg_group_complete(2),FG_ENGINE);
        checked(g_vk.EndCommandBuffer(cmd));
        zfg_discard_history_update();
    }
    zfg_set_phases(NULL,0);
    NEED(zfg_phase(0,2)==third,FG_ENGINE);
}

/* The game records all phases in one command buffer. Reject each phase in
 * turn by passing a mismatched extent to the real interpolator, then recover.
 * Submit partial work behind the same fence, without reading withheld slots. */
static void groups(void) {
    struct jsr_img ring[3]={0};
    const VkImageUsageFlags use=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|
        VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_STORAGE_BIT;
    for (unsigned i=0;i<3;++i)
        NEED(!jsr_img_create(&ring[i],OUT_W,OUT_H,FX_FORMAT,use),ALLOCATION);
    zfg_configure(4,120);
    const float phases[]={.25f,.5f,.75f};
    zfg_set_phases(phases,3);
    /* Sequence 6 is recorded twice. After 7 a failed resize must
     * preserve history. A real resize after 8 must instead clear it. */
    const struct { unsigned seq, reject, discard, cold; } runs[]={
        {4,0,0,0}, {5,1,0,0}, {6,2,1,0}, {6,2,0,0}, {7,3,0,0},
        {8,3,0,0}, {9,3,0,1}, {10,3,0,0}
    };
    for (unsigned n=0;n<sizeof(runs)/sizeof(*runs);++n) {
        copies=parameters=0;
        checked(g_vk.ResetCommandBuffer(cmd,0));
        VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        checked(g_vk.BeginCommandBuffer(cmd,&begin));
        struct fx_target *dst=&g_t[0];
        if (!n) transition(dst->img,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL);
        zfg_process(cmd,dst->img,dst->view,OUT_W,OUT_H,FX_FORMAT,runs[n].seq,3);
        NEED(!zfg_group_complete(3),FG_ENGINE);
        for (unsigned i=0;i<3;++i) {
            transition(ring[i].img,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL);
            zfg_generate(cmd,i,3,ring[i].img,ring[i].view,OUT_W-(i==runs[n].reject),OUT_H);
        }
        NEED(copies==1,FG_ENGINE);  /* history only, no spare copies of the real frame */
        NEED(zfg_group_complete(3)==(runs[n].reject==3 && !runs[n].cold),FG_CONTENT);
        if (runs[n].cold) NEED(!parameters,FG_ENGINE);
        if (runs[n].seq==10) NEED(parameters==8,FG_ENGINE);
        checked(g_vk.EndCommandBuffer(cmd));
        if (runs[n].discard) {
            zfg_discard_history_update();
        } else {
            checked(g_vk.ResetFences(g_dev,1,&fence));
            VkSubmitInfo si={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&cmd};
            checked(g_vk.QueueSubmit(queue,1,&si,fence));
            zfg_commit_history_update();
            const unsigned before=waits;
            if (runs[n].seq==7) {
                /* The renderer has submitted the group and has not waited
                 * for its fence yet. A failed idle wait cannot retire it. */
                fail_wait=1;
                NEED(!zfg_prepare(WIDTH,HEIGHT,FX_FORMAT),FG_ENGINE);
                NEED(!zfg_prepare(63,HEIGHT,FX_FORMAT),FG_ENGINE);
                NEED(zfg_prepare(OUT_W,OUT_H,FX_FORMAT),FG_ENGINE);
                NEED(waits==before+1,FG_ENGINE);
                fail_wait=0;
            } else if (runs[n].seq==8) {
                NEED(zfg_prepare(WIDTH,HEIGHT,FX_FORMAT),FG_ENGINE);
                NEED(zfg_prepare(OUT_W,OUT_H,FX_FORMAT),FG_ENGINE);
                NEED(waits==before+2,FG_ENGINE);
            }
            checked(g_vk.WaitForFences(g_dev,1,&fence,VK_TRUE,3000000000ull));
        }
        NEED(!zfg_group_complete(3),FG_ENGINE);
    }
    schedules(ring);
    for (unsigned i=0;i<3;++i) jsr_img_destroy(&ring[i]);
}

int main(void) {
    start_watchdog();
    NEED(!vk_loader_open(NULL,NULL,NULL),LOADER);
    setup();
    NEED(can_generate,FG_UNSUPPORTED);
    get_format=(PFN_vkGetPhysicalDeviceFormatProperties)vk_loader_gipa()(instance,"vkGetPhysicalDeviceFormatProperties");
    NEED(get_format,LOADER);
    create_guarded(&upload,IN_BYTES,VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    create_guarded(&real,OUT_BYTES,VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    uint8_t *reference=malloc(2*OUT_BYTES);
    NEED(reference,ALLOCATION);
    for (hide_storage=0;hide_storage<=1;hide_storage++) {
        /* Fresh estimator history for identical real and generated pairs. */
        zfg_device_lost();
        storage_bytes=0;
        zfg_device_ready(test_instance,instance,g_pd,g_dev,VK_API_VERSION_1_3,can_generate,1);
        if (!hide_storage) start_fg();
        else {
            NEED(zfg_start(),FG_ENGINE);
            zfg_configure(2,120);
            const float phase=0.5f;
            zfg_set_phases(&phase,1);
            NEED(zfg_prepare(OUT_W,OUT_H,FX_FORMAT),FG_ENGINE);
        }
        blits=0;
        draw(-1,0,GRID_MODEL_15_LITE);
        draw(0,1,GRID_MODEL_15_LITE);
        for (int i=1;i<=2;i++) {
            /* Compare the direct control with a fallback run interrupted
             * by both a complete x4 and an unfinished x3, cold and warm. */
            if (hide_storage) {
                discard_pair(i+1,3,3,i==1);
                discard_pair(i+1,2,1,i==1);
            }
            fills=parameters=0;
            draw(i,1,GRID_MODEL_15_LITE);
            NEED(parameters==(i==1?8:0),FG_ENGINE);
            /* The default 1080p engine fits in six storage-buffer bytes per
             * pixel without the old linear pyramid or per-pixel HUD hold. */
            NEED(storage_bytes && storage_bytes<=6ULL*OUT_W*OUT_H,ALLOCATION);
            /* First use clears history. A warm pair needs one cleanup fill. */
            if (i==2) NEED(fills==1,FG_ENGINE);
            NEED(blits==i*hide_storage,FG_CONTENT);
            uint8_t *prior=reference+(i-1)*OUT_BYTES;
            if (!hide_storage) memcpy(prior,generated.pixels,OUT_BYTES);
            else for (int j=0;j<OUT_BYTES;j++)
                NEED(abs(prior[j]-generated.pixels[j])<=((j&3)==3?0:1),FG_CONTENT);
        }
        if (!hide_storage) groups();
#ifdef ZERO_PROBE_CACHE
        NEED(requests>=2,FG_ENGINE);
        requests=0;
#endif
    }
    free(reference);
    teardown();
    finish(PASS);
}
