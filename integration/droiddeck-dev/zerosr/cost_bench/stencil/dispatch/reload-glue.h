// The real provider reads these renderer globals. The driver and storage
// paths are process local. Configuration is explicitly selected per arm.
VkPhysicalDevice& g_pd=gpu;
VkDevice& g_dev=device;
struct { int pipeline_cache; } g_jsr_cfg{};
uint64_t g_jsr_last_poll_ns=1;
void jsr_poll_conf(){ MUST(false); }
struct {
    PFN_vkGetPhysicalDeviceProperties GetPhysicalDeviceProperties;
    PFN_vkGetPhysicalDeviceProperties2 GetPhysicalDeviceProperties2;
    PFN_vkGetDeviceProcAddr GetDeviceProcAddr;
} g_vk{};
#include "provider.h"

VKAPI_ATTR void VKAPI_CALL properties(VkPhysicalDevice d,VkPhysicalDeviceProperties* p){
    VkPhysicalDeviceProperties2 desc{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    vkGetPhysicalDeviceProperties2(d,&desc);
    *p=desc.properties;
#ifndef __ANDROID__
    // Software validation exercises a qualified cache, without changing
    // the actual driver identity seen by ZeroFG or Vulkan.
    p->driverVersion=2150252597u;
    std::strcpy(p->deviceName,"Adreno (TM) 740");
#endif
}
VKAPI_ATTR void VKAPI_CALL lookup(VkPhysicalDevice d,VkPhysicalDeviceProperties2* p){
    vkGetPhysicalDeviceProperties2(d,p);
#ifndef __ANDROID__
    static_cast<VkPhysicalDeviceDriverProperties*>(p->pNext)->driverID=VK_DRIVER_ID_QUALCOMM_PROPRIETARY;
#endif
}

long persisted(){
    struct stat st{};
    if(!stat("cache/" JSR_SYSTEM_FOLDER "/" JSR_PIPELINE_FILE,&st)){
        MUST(S_ISREG(st.st_mode) && !(st.st_mode&0077));
        return long(st.st_size);
    }
    MUST(errno==ENOENT);
    return 0;
}

int cache_calls;
VkPipelineCache borrow(VkDevice d){
    ++cache_calls;
    return vkp_effects_pipeline_cache(d);
}
