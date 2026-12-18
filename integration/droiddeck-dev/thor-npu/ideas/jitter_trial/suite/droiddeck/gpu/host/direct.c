/* Host-only coverage for ReallyZero's RGBA8 store and transfer fallback.
 * The probe uses the unmodified DD adapter, output image and shaders.
 * Withhold the one capability from ZeroFG alone on the second run. */
#define main gpu_probe_main
#include "../check.c"
#undef main

static PFN_vkGetPhysicalDeviceFormatProperties get_format;
static PFN_vkCmdBlitImage blit;
static unsigned hide_storage, blits;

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

static PFN_vkVoidFunction VKAPI_CALL test_device(VkDevice dev,const char *name) {
    PFN_vkVoidFunction fn=g_vk.GetDeviceProcAddr(dev,name);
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
            draw(i,1,GRID_MODEL_15_LITE);
            NEED(blits==i*hide_storage,FG_CONTENT);
            uint8_t *prior=reference+(i-1)*OUT_BYTES;
            if (!hide_storage) memcpy(prior,generated.pixels,OUT_BYTES);
            else for (int j=0;j<OUT_BYTES;j++)
                NEED(abs(prior[j]-generated.pixels[j])<=((j&3)==3?0:1),FG_CONTENT);
        }
    }
    free(reference);
    teardown();
    finish(PASS);
}
