/* Vulkan host regression. Only driver identity and the two failure results
 * are simulated. Shader execution, readbacks and resource lifetime are real. */
#define main gpu_probe_main
#include "../check.c"
#undef main

enum profile { BUNDLED, CURRENT, OTHER_VENDOR, OLD_API };
static enum profile selected;
static unsigned fail_at, calls, retired;
static VkPipeline live[2];
static PFN_vkGetPhysicalDeviceProperties get_properties;
static PFN_vkGetPhysicalDeviceProperties2 get_properties2;
static PFN_vkCreateComputePipelines create_pipeline;
static PFN_vkDestroyPipeline destroy_pipeline;

static void VKAPI_CALL test_properties(VkPhysicalDevice pd, VkPhysicalDeviceProperties *p) {
    get_properties(pd,p);
    p->driverVersion=selected==CURRENT ? VK_MAKE_VERSION(26,99,99) : VK_MAKE_VERSION(24,99,99);
    if (selected==OLD_API) p->apiVersion=VK_API_VERSION_1_1;
}

static void VKAPI_CALL test_properties2(VkPhysicalDevice pd, VkPhysicalDeviceProperties2 *p) {
    get_properties2(pd,p);
    VkPhysicalDeviceDriverProperties *d=p->pNext;
    if (d && d->sType==VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES)
        d->driverID=selected==OTHER_VENDOR ? VK_DRIVER_ID_QUALCOMM_PROPRIETARY : VK_DRIVER_ID_MESA_TURNIP;
}

static VkResult VKAPI_CALL test_create(VkDevice dev,VkPipelineCache cache,uint32_t n,
        const VkComputePipelineCreateInfo *ci,const VkAllocationCallbacks *allocator,VkPipeline *out) {
    NEED(n==1 && ci->layout==g_hd_pl && calls<2,VULKAN);
    NEED(!!ci->stage.pSpecializationInfo==(selected==BUNDLED),VULKAN);
    if (++calls==fail_at) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    VkResult result=create_pipeline(dev,cache,n,ci,allocator,out);
    if (result==VK_SUCCESS) live[calls-1]=*out;
    return result;
}

static void VKAPI_CALL test_destroy(VkDevice dev,VkPipeline pipe,const VkAllocationCallbacks *allocator) {
    for (unsigned i=0;i<2;++i) if (live[i] && live[i]==pipe) {
        live[i]=VK_NULL_HANDLE;
        ++retired;
    }
    destroy_pipeline(dev,pipe,allocator);
}

static void exercise(enum profile profile,unsigned failure,uint8_t *reference) {
    selected=profile;
    calls=retired=0;
    fail_at=failure;
    NEED(!jsr_objects_ensure() && jsr_grid_ensure(4),GRID_UNSUPPORTED);
    VkPipeline two=g_hd20_pipe;
    create_pipeline=g_vk_create_compute_pipelines;
    g_vk_create_compute_pipelines=test_create;
    g_vk.DestroyPipeline=test_destroy;
    /* A failed pair must not be reused or recompiled for every input. */
    for (int repeat=0;repeat<2;++repeat) {
        NEED(jsr_grid_ensure(3)==!failure,VULKAN);
        NEED(jsr_grid_ensure(4) && g_hd20_pipe==two,VULKAN);
    }
    if (failure) {
        NEED(calls==failure && retired==failure-1 && !g_hd15_tail && !g_hd15_pipe,VULKAN);
    } else {
        NEED(calls==(profile==BUNDLED ? 2 : 1) && !!g_hd15_tail==(profile==BUNDLED),VULKAN);
    }
    if (reference) {
        const int models[]={GRID_MODEL_15_LITE,GRID_MODEL_15_FULL};
        for (int m=0;m<2;++m) {
            g_jsr_cfg.grid_mode=m?JSR_GRID_FULL:JSR_GRID_LITE;
            draw(-1,0,models[m]);
            for (int i=0;i<2;++i) {
                draw(i,0,models[m]);
                if (profile==CURRENT) memcpy(reference,real.pixels,OUT_BYTES);
                else NEED(!memcmp(reference,real.pixels,OUT_BYTES),GRID_CONTENT);
                reference+=OUT_BYTES;
            }
        }
    }
    jsr_destroy();
    NEED(!g_hd15_tail && !g_hd15_pipe && !g_hd20_pipe && !g_grid_attempted,VULKAN);
    NEED(!live[0] && !live[1] && retired==calls-!!failure,VULKAN);
    g_vk.DestroyPipeline=destroy_pipeline;
}

int main(void) {
    start_watchdog();
    NEED(!vk_loader_open(NULL,NULL,NULL),LOADER);
    setup();
    create_guarded(&upload,IN_BYTES,VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    create_guarded(&real,OUT_BYTES,VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    get_properties=g_vk.GetPhysicalDeviceProperties;
    get_properties2=g_vk.GetPhysicalDeviceProperties2;
    destroy_pipeline=g_vk.DestroyPipeline;
    g_vk.GetPhysicalDeviceProperties=test_properties;
    g_vk.GetPhysicalDeviceProperties2=test_properties2;
    selected=BUNDLED;
    NEED(jsr_grid15_split(),VULKAN);
    g_vk.GetPhysicalDeviceProperties2=NULL;
    NEED(!jsr_grid15_split(),VULKAN);
    g_vk.GetPhysicalDeviceProperties2=test_properties2;
    exercise(OTHER_VENDOR,0,NULL);
    exercise(OLD_API,0,NULL);
    exercise(BUNDLED,1,NULL);
    exercise(BUNDLED,2,NULL);
    uint8_t *reference=malloc(4*OUT_BYTES);
    NEED(reference,ALLOCATION);
    exercise(CURRENT,0,reference);
    exercise(BUNDLED,0,reference);
    free(reference);
    g_vk.GetPhysicalDeviceProperties=get_properties;
    g_vk.GetPhysicalDeviceProperties2=get_properties2;
    teardown();
    finish(PASS);
}
