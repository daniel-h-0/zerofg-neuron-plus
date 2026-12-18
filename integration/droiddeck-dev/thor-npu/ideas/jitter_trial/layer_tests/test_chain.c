/* Private single-instance test adapter. The Bionic system loader doesn't
 * discover a desktop-style VK_LAYER_PATH. Supply just this renderer's layer
 * link records directly and remove them before calling the real Vulkan API.
 * No environment changes outside the process, no implicit layer install. */
#ifdef __ANDROID__
#include "vk_loader.h"
#endif
#include <vulkan/vk_layer.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>

static PFN_vkGetInstanceProcAddr driver, layer;
static VkInstance instance;

static VkResult VKAPI_CALL next_instance(const VkInstanceCreateInfo *ci,
                                          const VkAllocationCallbacks *alloc, VkInstance *out) {
    VkInstanceCreateInfo app = *ci;
    const VkLayerInstanceCreateInfo *link = ci->pNext;
    if (!link || link->sType != VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO)
        return VK_ERROR_INITIALIZATION_FAILED;
    app.pNext = link->pNext;
    return ((PFN_vkCreateInstance)driver(VK_NULL_HANDLE, "vkCreateInstance"))(&app, alloc, out);
}

static VkResult VKAPI_CALL next_device(VkPhysicalDevice gpu, const VkDeviceCreateInfo *ci,
                                        const VkAllocationCallbacks *alloc, VkDevice *out) {
    VkDeviceCreateInfo app = *ci;
    VkPhysicalDeviceBufferDeviceAddressFeatures bda;
    const VkBaseInStructure *p = ci->pNext;
    int added = p && p->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES;
    if (added) {
        bda = *(const VkPhysicalDeviceBufferDeviceAddressFeatures *)p;
        p = p->pNext;
    }
    if (!p || p->sType != VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO)
        return VK_ERROR_INITIALIZATION_FAILED;
    app.pNext = p->pNext;
    if (added) {
        bda.pNext = (void *)app.pNext;
        app.pNext = &bda;
    }
    return ((PFN_vkCreateDevice)driver(instance, "vkCreateDevice"))(gpu, &app, alloc, out);
}

static PFN_vkVoidFunction VKAPI_CALL downstream(VkInstance inst, const char *name) {
    if (!strcmp(name, "vkCreateInstance")) return (PFN_vkVoidFunction)next_instance;
    if (!strcmp(name, "vkCreateDevice")) return (PFN_vkVoidFunction)next_device;
    return driver(inst, name);
}

static VkResult VKAPI_CALL create_instance(const VkInstanceCreateInfo *ci,
                                            const VkAllocationCallbacks *alloc, VkInstance *out) {
    VkLayerInstanceLink next = {.pfnNextGetInstanceProcAddr = downstream};
    VkLayerInstanceCreateInfo link = {.sType = VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO,
        .pNext = ci->pNext, .function = VK_LAYER_LINK_INFO, .u.pLayerInfo = &next};
    VkInstanceCreateInfo app = *ci;
    if (layer) app.pNext = &link;
    PFN_vkCreateInstance create = (PFN_vkCreateInstance)(layer ? layer : driver)(NULL, "vkCreateInstance");
    VkResult status = create(&app, alloc, out);
    if (status == VK_SUCCESS) instance = *out;
    return status;
}

static VkResult VKAPI_CALL create_device(VkPhysicalDevice gpu, const VkDeviceCreateInfo *ci,
                                          const VkAllocationCallbacks *alloc, VkDevice *out) {
    VkPhysicalDeviceDriverProperties id = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 props = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &id};
    PFN_vkGetPhysicalDeviceProperties2 get = (PFN_vkGetPhysicalDeviceProperties2)
        driver(instance, "vkGetPhysicalDeviceProperties2");
    if (!get) return VK_ERROR_INITIALIZATION_FAILED;
    get(gpu, &props);
    fprintf(stderr, "renderer driver=%d name=%s info=%s gpu=%s\n",
            id.driverID, id.driverName, id.driverInfo, props.properties.deviceName);
#ifdef __ANDROID__
    if (id.driverID != VK_DRIVER_ID_MESA_TURNIP) return VK_ERROR_INCOMPATIBLE_DRIVER;
#endif
    VkLayerDeviceLink next = {.pfnNextGetInstanceProcAddr = downstream,
        .pfnNextGetDeviceProcAddr = (PFN_vkGetDeviceProcAddr)driver(instance, "vkGetDeviceProcAddr")};
    VkLayerDeviceCreateInfo link = {.sType = VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO,
        .pNext = ci->pNext, .function = VK_LAYER_LINK_INFO, .u.pLayerInfo = &next};
    VkDeviceCreateInfo app = *ci;
    if (layer) app.pNext = &link;
    PFN_vkCreateDevice create = (PFN_vkCreateDevice)(layer ? layer : driver)(instance, "vkCreateDevice");
    if (!create || !next.pfnNextGetDeviceProcAddr) return VK_ERROR_INITIALIZATION_FAILED;
    return create(gpu, &app, alloc, out);
}

static PFN_vkVoidFunction VKAPI_CALL test_proc(VkInstance inst, const char *name) {
    if (!strcmp(name, "vkCreateInstance")) return (PFN_vkVoidFunction)create_instance;
    if (!strcmp(name, "vkCreateDevice")) return (PFN_vkVoidFunction)create_device;
    return (layer ? layer : driver)(inst, name);
}

PFN_vkGetInstanceProcAddr jitter_test_chain(void) {
#ifdef __ANDROID__
    const char *dir = getenv("JITTER_HARNESS_DRIVER");
    if (!dir || *dir != '/' || dir[strlen(dir) - 1] != '/' ||
        vk_loader_open(dir, "libvulkan_freedreno.so", dir)) return NULL;
    driver = vk_loader_gipa();
#else
    void *api = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (api) driver = (PFN_vkGetInstanceProcAddr)dlsym(api, "vkGetInstanceProcAddr");
#endif
    if (!driver) return NULL;
    const char *path = getenv("JITTER_HARNESS_LAYER");
    if (path && *path) {
        void *handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);
        if (handle) layer = (PFN_vkGetInstanceProcAddr)dlsym(handle, "vkGetInstanceProcAddr");
        if (!layer) { fprintf(stderr, "layer load failed: %s\n", dlerror()); return NULL; }
    }
    return test_proc;
}
