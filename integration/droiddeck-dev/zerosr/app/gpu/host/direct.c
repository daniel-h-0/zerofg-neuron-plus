/* Host-only coverage for ReallyZero's RGBA8 store and transfer fallback.
 * The probe uses the unmodified DD adapter, output image and shaders.
 * Withhold the one capability from ZeroFG alone on the second run. */
#define main gpu_probe_main
#include "../check.c"
#undef main

static PFN_vkGetPhysicalDeviceFormatProperties get_format;
static PFN_vkCmdBlitImage blit;
static PFN_vkCmdCopyImage copy_image;
static unsigned copies;
static PFN_vkCreateBuffer create_buffer;
static PFN_vkCmdFillBuffer fill_buffer;
static VkDeviceSize storage_bytes;
static unsigned hide_storage, blits, fills, parameters;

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

static PFN_vkVoidFunction VKAPI_CALL test_device(VkDevice dev,const char *name) {
    PFN_vkVoidFunction fn=g_vk.GetDeviceProcAddr(dev,name);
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
    /* Sequence 6 is first recorded and discarded, then recorded again. */
    const struct { unsigned seq, reject, discard; } runs[]={
        {4,0,0}, {5,1,0}, {6,2,1}, {6,2,0}, {7,3,0}
    };
    for (unsigned n=0;n<sizeof(runs)/sizeof(*runs);++n) {
        copies=0;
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
        NEED(zfg_group_complete(3)==(runs[n].reject==3),FG_CONTENT);
        checked(g_vk.EndCommandBuffer(cmd));
        if (runs[n].discard) {
            zfg_discard_history_update();
        } else {
            checked(g_vk.ResetFences(g_dev,1,&fence));
            VkSubmitInfo si={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&cmd};
            checked(g_vk.QueueSubmit(queue,1,&si,fence));
            checked(g_vk.WaitForFences(g_dev,1,&fence,VK_TRUE,3000000000ull));
            zfg_commit_history_update();
        }
        NEED(!zfg_group_complete(3),FG_ENGINE);
    }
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
    }
    free(reference);
    teardown();
    finish(PASS);
}
