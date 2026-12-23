/* Linux unit test for vkCreateDevice when an application declares
 * bufferDeviceAddress and leaves it off, as DXVK does. The application's
 * structures live on a read-only page, so any write into them faults. A
 * mocked next vkCreateDevice checks the chain it receives and then behaves
 * like a lower layer: it advances the link node it was given.
 *
 * It also reads layer.state, the file that tells the app whether this process
 * can jitter: every reason a device is refused has its number there, and so
 * have the compositor's skip file, the upscaler and mode=off. A file that
 * cannot be written changes nothing for the caller. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

/* Count the layer's malloc calls so one can be made to fail. */
#define malloc test_malloc
#include "../../layer/jitter_trial_layer.c"
#undef malloc

static int malloc_calls, fail_malloc_at;
void *test_malloc(size_t n) {
    if (fail_malloc_at && ++malloc_calls == fail_malloc_at) return NULL;
    return malloc(n);
}

/* ------------------------------------------------------------ fake handles */
static char inst_dispatch, dev_dispatch;
static void *pd_obj = &inst_dispatch, *inst_obj = &inst_dispatch, *dev_obj = &dev_dispatch;
#define PD ((VkPhysicalDevice)&pd_obj)
#define DEVICE ((VkDevice)&dev_obj)

static void VKAPI_CALL mock_props(VkPhysicalDevice pd, VkPhysicalDeviceProperties *p) {
    memset(p, 0, sizeof(*p));
    p->apiVersion = VK_API_VERSION_1_3;
    strcpy(p->deviceName, "mock-gpu");
    p->limits.viewportBoundsRange[0] = -32768;
    p->limits.viewportBoundsRange[1] = 32767;
    p->limits.viewportSubPixelBits = 8;
}
static VkBool32 device_bda = VK_TRUE;
static void VKAPI_CALL mock_features2(VkPhysicalDevice pd, VkPhysicalDeviceFeatures2 *f) {
    for (VkBaseOutStructure *s = (VkBaseOutStructure *)f->pNext; s; s = s->pNext)
        if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES)
            ((VkPhysicalDeviceBufferDeviceAddressFeatures *)s)->bufferDeviceAddress = device_bda;
}
static int device_sl_ext, device_sl_1x;
static VkResult VKAPI_CALL mock_exts(VkPhysicalDevice pd, const char *layer, uint32_t *n, VkExtensionProperties *p) {
    if (!device_sl_ext) { *n = 0; return VK_SUCCESS; }
    if (p && *n) {
        memset(p, 0, sizeof(*p));
        strcpy(p->extensionName, VK_EXT_SAMPLE_LOCATIONS_EXTENSION_NAME);
    }
    *n = 1;
    return VK_SUCCESS;
}
static void VKAPI_CALL mock_props2(VkPhysicalDevice pd, VkPhysicalDeviceProperties2 *p) {
    for (VkBaseOutStructure *s = (VkBaseOutStructure *)p->pNext; s; s = s->pNext)
        if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLE_LOCATIONS_PROPERTIES_EXT && device_sl_1x) {
            ((VkPhysicalDeviceSampleLocationsPropertiesEXT *)s)->sampleLocationSampleCounts = VK_SAMPLE_COUNT_1_BIT;
            ((VkPhysicalDeviceSampleLocationsPropertiesEXT *)s)->variableSampleLocations = VK_TRUE;
        }
}
static void VKAPI_CALL mock_mem_props(VkPhysicalDevice pd, VkPhysicalDeviceMemoryProperties *mp) {
    memset(mp, 0, sizeof(*mp));
    mp->memoryTypeCount = 1;
    mp->memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
}

/* Device functions the layer resolves for its jitter buffer. */
static int fail_buffer;
static VkResult VKAPI_CALL mock_create_buf(VkDevice d, const VkBufferCreateInfo *ci, const VkAllocationCallbacks *a, VkBuffer *b) {
    if (fail_buffer) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    *b = (VkBuffer)(uintptr_t)0x100; return VK_SUCCESS;
}
static void VKAPI_CALL mock_destroy_buf(VkDevice d, VkBuffer b, const VkAllocationCallbacks *a) {}
static void VKAPI_CALL mock_mem_req(VkDevice d, VkBuffer b, VkMemoryRequirements *r) {
    r->size = 64; r->alignment = 16; r->memoryTypeBits = 1;
}
static VkResult VKAPI_CALL mock_alloc_mem(VkDevice d, const VkMemoryAllocateInfo *i, const VkAllocationCallbacks *a, VkDeviceMemory *m) {
    *m = (VkDeviceMemory)(uintptr_t)0x200; return VK_SUCCESS;
}
static void VKAPI_CALL mock_free_mem(VkDevice d, VkDeviceMemory m, const VkAllocationCallbacks *a) {}
static VkResult VKAPI_CALL mock_bind(VkDevice d, VkBuffer b, VkDeviceMemory m, VkDeviceSize o) { return VK_SUCCESS; }
static VkDeviceAddress VKAPI_CALL mock_bda(VkDevice d, const VkBufferDeviceAddressInfo *i) { return 0x10000; }
static void VKAPI_CALL mock_cmd_update(VkCommandBuffer cb, VkBuffer b, VkDeviceSize o, VkDeviceSize n, const void *p) {}
static void VKAPI_CALL mock_cmd_barrier(VkCommandBuffer cb, VkPipelineStageFlags s, VkPipelineStageFlags d, VkDependencyFlags f,
                                         uint32_t a, const VkMemoryBarrier *b, uint32_t c, const VkBufferMemoryBarrier *e,
                                         uint32_t g, const VkImageMemoryBarrier *h) {}
static int destroyed;
static void VKAPI_CALL mock_destroy_device(VkDevice d, const VkAllocationCallbacks *a) { destroyed++; }
/* What the present hook and the sample location mode resolve. */
static int presents, have_set_sl;
static VkResult VKAPI_CALL mock_present(VkQueue q, const VkPresentInfoKHR *pi) { presents++; return VK_SUCCESS; }
static VkResult VKAPI_CALL mock_create_sc(VkDevice d, const VkSwapchainCreateInfoKHR *ci, const VkAllocationCallbacks *a, VkSwapchainKHR *sc) {
    return VK_ERROR_INITIALIZATION_FAILED;
}
static void VKAPI_CALL mock_set_sl(VkCommandBuffer cb, const VkSampleLocationsInfoEXT *i) {}

static PFN_vkVoidFunction VKAPI_CALL mock_gdpa(VkDevice d, const char *name) {
    if (!strcmp(name, "vkDestroyDevice")) return (PFN_vkVoidFunction)mock_destroy_device;
    if (!strcmp(name, "vkCreateBuffer")) return (PFN_vkVoidFunction)mock_create_buf;
    if (!strcmp(name, "vkDestroyBuffer")) return (PFN_vkVoidFunction)mock_destroy_buf;
    if (!strcmp(name, "vkGetBufferMemoryRequirements")) return (PFN_vkVoidFunction)mock_mem_req;
    if (!strcmp(name, "vkAllocateMemory")) return (PFN_vkVoidFunction)mock_alloc_mem;
    if (!strcmp(name, "vkFreeMemory")) return (PFN_vkVoidFunction)mock_free_mem;
    if (!strcmp(name, "vkBindBufferMemory")) return (PFN_vkVoidFunction)mock_bind;
    if (!strcmp(name, "vkGetBufferDeviceAddress")) return (PFN_vkVoidFunction)mock_bda;
    if (!strcmp(name, "vkCmdUpdateBuffer")) return (PFN_vkVoidFunction)mock_cmd_update;
    if (!strcmp(name, "vkCmdPipelineBarrier")) return (PFN_vkVoidFunction)mock_cmd_barrier;
    if (!strcmp(name, "vkQueuePresentKHR")) return (PFN_vkVoidFunction)mock_present;
    if (!strcmp(name, "vkCreateSwapchainKHR")) return (PFN_vkVoidFunction)mock_create_sc;
    if (!strcmp(name, "vkCmdSetSampleLocationsEXT") && have_set_sl) return (PFN_vkVoidFunction)mock_set_sl;
    return NULL;
}

/* ------------------------------------------------------------ the caller's chain */
/* The loader's link list: this layer's entry, then the next layer's. */
static VkLayerDeviceLink next_link, our_link;
static VkLayerDeviceCreateInfo loader_link, loader_data;
static VkDeviceCreateInfo app_ci;
static VkDeviceQueueCreateInfo queue;
static float priority = 1.0f;

/* Application structures, on one page that is made read-only. */
static unsigned char *page;
static size_t page_used, page_size;
static void *app_alloc(size_t n) {
    void *p = page + page_used;
    page_used += (n + 15) & ~(size_t)15;
    assert(page_used <= page_size);
    return p;
}
static int on_page(const void *p) {
    return (const unsigned char *)p >= page && (const unsigned char *)p < page + page_size;
}
static void page_open(void) {
    assert(mprotect(page, page_size, PROT_READ | PROT_WRITE) == 0);
    memset(page, 0, page_size);
    page_used = 0;
}
static unsigned char snapshot[8192];
static void page_seal(void) {
    memcpy(snapshot, page, page_size);
    assert(mprotect(page, page_size, PROT_READ) == 0);
}
static void page_check(void) { assert(!memcmp(snapshot, page, page_size)); }

#define MAX_APP 40
static const VkBaseInStructure *app_nodes[MAX_APP];
static size_t app_sizes[MAX_APP];
static int app_count;

static void *app_node(VkStructureType type, size_t size) {
    VkBaseOutStructure *s = (VkBaseOutStructure *)app_alloc(size);
    /* Fill every byte so a copy that drops a field shows up. */
    for (size_t i = 0; i < size; i++) ((unsigned char *)s)[i] = (unsigned char)(0x40 + (i * 7 + app_count) % 61);
    s->sType = type;
    s->pNext = NULL;
    if (app_count) ((VkBaseOutStructure *)app_nodes[app_count - 1])->pNext = s;
    app_nodes[app_count] = (const VkBaseInStructure *)s;
    app_sizes[app_count++] = size;
    return s;
}
static void bool_fields(void *s, size_t size, VkBool32 v) {
    /* After sType and pNext these structures hold VkBool32 fields only. */
    for (size_t o = 16; o + 4 <= size; o += 4) memcpy((unsigned char *)s + o, &v, 4);
}

enum layout { DXVK_EXT_FIRST, DXVK_RECALLED_ORDER, BDA_STRUCT, HEAD, UNKNOWN_BEFORE, NEWER_BEFORE, DECLARED_ON, NOT_DECLARED };
static int app_legacy; /* the application enables VK_EXT_buffer_device_address */
static VkPhysicalDeviceVulkan12Features *app_v12;
static VkPhysicalDeviceBufferDeviceAddressFeatures *app_bdaf;
static const VkBaseInStructure *app_after_decl; /* first application node after the declaring one */

static void extension_features(void) {
    /* Extension feature structures DXVK chains right after VkPhysicalDeviceFeatures2. */
    static const struct { VkStructureType t; size_t n; } ext[] = {
        { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ATTACHMENT_FEEDBACK_LOOP_LAYOUT_FEATURES_EXT, sizeof(VkPhysicalDeviceAttachmentFeedbackLoopLayoutFeaturesEXT) },
        { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BORDER_COLOR_SWIZZLE_FEATURES_EXT, sizeof(VkPhysicalDeviceBorderColorSwizzleFeaturesEXT) },
        { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT, sizeof(VkPhysicalDeviceCustomBorderColorFeaturesEXT) },
        { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_BIAS_CONTROL_FEATURES_EXT, sizeof(VkPhysicalDeviceDepthBiasControlFeaturesEXT) },
        { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_ENABLE_FEATURES_EXT, sizeof(VkPhysicalDeviceDepthClipEnableFeaturesEXT) },
        { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT, sizeof(VkPhysicalDeviceExtendedDynamicState3FeaturesEXT) },
        { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT, sizeof(VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT) },
        { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT, sizeof(VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT) },
        { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_LINE_RASTERIZATION_FEATURES_EXT, sizeof(VkPhysicalDeviceLineRasterizationFeaturesEXT) },
        { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PRIORITY_FEATURES_EXT, sizeof(VkPhysicalDeviceMemoryPriorityFeaturesEXT) },
        { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_NON_SEAMLESS_CUBE_MAP_FEATURES_EXT, sizeof(VkPhysicalDeviceNonSeamlessCubeMapFeaturesEXT) },
        { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT, sizeof(VkPhysicalDeviceRobustness2FeaturesEXT) },
        { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_MODULE_IDENTIFIER_FEATURES_EXT, sizeof(VkPhysicalDeviceShaderModuleIdentifierFeaturesEXT) },
        { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_EXT, sizeof(VkPhysicalDeviceSwapchainMaintenance1FeaturesEXT) },
        { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_FEATURES_EXT, sizeof(VkPhysicalDeviceTransformFeedbackFeaturesEXT) },
        { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT, sizeof(VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT) },
        { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES_KHR, sizeof(VkPhysicalDeviceMaintenance5FeaturesKHR) },
        { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR, sizeof(VkPhysicalDevicePresentIdFeaturesKHR) },
        { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR, sizeof(VkPhysicalDevicePresentWaitFeaturesKHR) },
        { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PAGEABLE_DEVICE_LOCAL_MEMORY_FEATURES_EXT, sizeof(VkPhysicalDevicePageableDeviceLocalMemoryFeaturesEXT) },
    };
    for (size_t i = 0; i < sizeof(ext) / sizeof(ext[0]); i++) bool_fields(app_node(ext[i].t, ext[i].n), ext[i].n, i & 1);
}

static VkPhysicalDeviceVulkan12Features *v12(VkBool32 bda) {
    VkPhysicalDeviceVulkan12Features *f = app_node(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, sizeof(*f));
    bool_fields(f, sizeof(*f), VK_TRUE);
    f->bufferDeviceAddressCaptureReplay = VK_FALSE;
    f->bufferDeviceAddressMultiDevice = VK_FALSE;
    f->bufferDeviceAddress = bda;
    return f;
}

static void build(enum layout l, int protected_queue) {
    page_open();
    app_count = 0;
    app_v12 = NULL; app_bdaf = NULL; app_after_decl = NULL;
    void *f2 = NULL;
    if (l != HEAD) {
        f2 = app_node(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, sizeof(VkPhysicalDeviceFeatures2));
        bool_fields(f2, sizeof(VkPhysicalDeviceFeatures2), VK_TRUE);
    }
    switch (l) {
    case DXVK_EXT_FIRST:
        extension_features();
        bool_fields(app_node(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, sizeof(VkPhysicalDeviceVulkan11Features)),
                    sizeof(VkPhysicalDeviceVulkan11Features), VK_TRUE);
        app_v12 = v12(VK_FALSE);
        app_after_decl = app_node(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, sizeof(VkPhysicalDeviceVulkan13Features));
        bool_fields((void *)app_after_decl, sizeof(VkPhysicalDeviceVulkan13Features), VK_TRUE);
        break;
    case DXVK_RECALLED_ORDER: /* each structure inserted right after Features2: 1.3, 1.2, 1.1 last */
        extension_features();
        bool_fields(app_node(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, sizeof(VkPhysicalDeviceVulkan13Features)),
                    sizeof(VkPhysicalDeviceVulkan13Features), VK_TRUE);
        app_v12 = v12(VK_FALSE);
        app_after_decl = app_node(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, sizeof(VkPhysicalDeviceVulkan11Features));
        bool_fields((void *)app_after_decl, sizeof(VkPhysicalDeviceVulkan11Features), VK_TRUE);
        break;
    case BDA_STRUCT:
        extension_features();
        app_bdaf = app_node(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES, sizeof(*app_bdaf));
        app_bdaf->bufferDeviceAddress = VK_FALSE;
        app_bdaf->bufferDeviceAddressCaptureReplay = VK_FALSE;
        app_bdaf->bufferDeviceAddressMultiDevice = VK_FALSE;
        app_after_decl = app_node(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES, sizeof(VkPhysicalDeviceTimelineSemaphoreFeatures));
        bool_fields((void *)app_after_decl, sizeof(VkPhysicalDeviceTimelineSemaphoreFeatures), VK_TRUE);
        break;
    case HEAD:
        app_v12 = v12(VK_FALSE);
        app_after_decl = f2 = app_node(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, sizeof(VkPhysicalDeviceFeatures2));
        bool_fields(f2, sizeof(VkPhysicalDeviceFeatures2), VK_TRUE);
        break;
    case UNKNOWN_BEFORE:
        extension_features();
        app_node((VkStructureType)1000999000, 24);
        app_v12 = v12(VK_FALSE);
        break;
    case NEWER_BEFORE:
        /* Structures newer than the NDK header, sized from the registry:
         * VkPhysicalDeviceMaintenance7FeaturesKHR, VkPhysicalDeviceShaderFloatControls2Features
         * and VkPhysicalDeviceVulkan14Features. */
        extension_features();
        bool_fields(app_node((VkStructureType)1000562000, 24), 24, VK_TRUE);
        bool_fields(app_node((VkStructureType)1000528000, 24), 24, VK_TRUE);
        bool_fields(app_node((VkStructureType)55, 104), 104, VK_TRUE);
        bool_fields(app_node(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, sizeof(VkPhysicalDeviceVulkan11Features)),
                    sizeof(VkPhysicalDeviceVulkan11Features), VK_TRUE);
        app_v12 = v12(VK_FALSE);
        app_after_decl = app_node(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, sizeof(VkPhysicalDeviceVulkan13Features));
        break;
    case DECLARED_ON:
        extension_features();
        app_v12 = v12(VK_TRUE);
        break;
    case NOT_DECLARED:
        extension_features();
        break;
    }
    page_seal();

    next_link = (VkLayerDeviceLink){ NULL, NULL, mock_gdpa };
    our_link = (VkLayerDeviceLink){ &next_link, NULL, mock_gdpa };
    loader_link = (VkLayerDeviceCreateInfo){ VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO, app_nodes[0], VK_LAYER_LINK_INFO, { 0 } };
    loader_link.u.pLayerInfo = &our_link;
    /* The Khronos loader puts its data-callback node in front of the link node. */
    loader_data = (VkLayerDeviceCreateInfo){ VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO, &loader_link, VK_LOADER_DATA_CALLBACK, { 0 } };
    loader_data.u.pfnSetDeviceLoaderData = (PFN_vkSetDeviceLoaderData)(uintptr_t)0x5e7;
    queue = (VkDeviceQueueCreateInfo){ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL,
        protected_queue ? VK_DEVICE_QUEUE_CREATE_PROTECTED_BIT : 0, 0, 1, &priority };
    app_ci = (VkDeviceCreateInfo){ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &loader_data, 0, 1, &queue, 0, NULL, 0, NULL, NULL };
    if (app_legacy) {
        static const char *const legacy[] = { VK_EXT_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME };
        app_ci.enabledExtensionCount = 1;
        app_ci.ppEnabledExtensionNames = legacy;
    }
}

/* ------------------------------------------------------------ the mocked next vkCreateDevice */
enum expect { EXPECT_COPY, EXPECT_CALLER_CHAIN, EXPECT_ADDED_STRUCT };
static enum expect expect;
static int calls, fail_first, failed_once;

static size_t size_of(const VkBaseInStructure *s) {
    size_t n = dci_node_size(s);
    if (!n) for (int i = 0; i < app_count; i++) if (app_nodes[i] == s) n = app_sizes[i];
    return n;
}

static void check_copy_chain(const VkDeviceCreateInfo *ci) {
    const VkBaseInStructure *s = (const VkBaseInStructure *)ci->pNext;
    /* 1. The loader's two nodes, copied, in order, with the advanced link. */
    assert(s && s != (const void *)&loader_data && s->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO);
    const VkLayerDeviceCreateInfo *d = (const VkLayerDeviceCreateInfo *)s;
    assert(d->function == VK_LOADER_DATA_CALLBACK && d->u.pfnSetDeviceLoaderData == loader_data.u.pfnSetDeviceLoaderData);
    s = s->pNext;
    assert(s && s != (const void *)&loader_link && s->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO);
    const VkLayerDeviceCreateInfo *l = (const VkLayerDeviceCreateInfo *)s;
    assert(l->function == VK_LAYER_LINK_INFO && l->u.pLayerInfo == &next_link);
    s = s->pNext;
    /* 2. The application's prefix, copied byte for byte apart from pNext and the one bit. */
    int i = 0, v12_seen = 0, bdaf_seen = 0, decl_index = -1;
    uint32_t types[64]; int nt = 0;
    for (; s; s = s->pNext, i++) {
        assert(i < app_count);
        if (s->sType != VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO) {
            for (int k = 0; k < nt; k++) assert(types[k] != (uint32_t)s->sType); /* no sType twice */
            types[nt++] = (uint32_t)s->sType;
        }
        v12_seen += s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
        bdaf_seen += s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES;
        if (decl_index < 0) {
            /* Not yet past the declaring structure: must be a private copy. */
            assert(!on_page(s) && s != app_nodes[i] && s->sType == app_nodes[i]->sType);
            size_t n = app_sizes[i];
            unsigned char want[512];
            assert(n <= sizeof(want));
            memcpy(want, app_nodes[i], n);
            ((VkBaseOutStructure *)want)->pNext = (VkBaseOutStructure *)s->pNext;
            if (declares_bda(s)) {
                if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES)
                    ((VkPhysicalDeviceVulkan12Features *)want)->bufferDeviceAddress = VK_TRUE;
                else
                    ((VkPhysicalDeviceBufferDeviceAddressFeatures *)want)->bufferDeviceAddress = VK_TRUE;
                decl_index = i;
                assert(s->pNext == (app_after_decl ? (const void *)app_after_decl : NULL));
            } else {
                assert(s->pNext && !on_page(s->pNext));
            }
            assert(!memcmp(want, s, n));
        } else {
            /* After it: the application's own nodes. */
            assert(s == app_nodes[i]);
        }
    }
    assert(i == app_count && decl_index >= 0);
    assert(app_v12 ? (v12_seen == 1 && !bdaf_seen) : (bdaf_seen == 1 && !v12_seen));
}

static void check_caller_chain(const VkDeviceCreateInfo *ci, int added) {
    /* The layer's own VkDeviceCreateInfo copy or the caller's, but the caller's nodes. */
    const VkBaseInStructure *s = (const VkBaseInStructure *)ci->pNext;
    if (added) {
        assert(s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES);
        assert(((const VkPhysicalDeviceBufferDeviceAddressFeatures *)s)->bufferDeviceAddress == VK_TRUE);
        s = s->pNext;
    }
    assert(s == (const void *)&loader_data && s->pNext == (const void *)&loader_link);
    assert(loader_link.u.pLayerInfo == &next_link);
    s = s->pNext->pNext;
    for (int i = 0; i < app_count; i++, s = s->pNext) assert(s == app_nodes[i]);
    assert(!s);
}

static VkResult VKAPI_CALL mock_create(VkPhysicalDevice pd, const VkDeviceCreateInfo *ci,
                                       const VkAllocationCallbacks *alloc, VkDevice *out) {
    calls++;
    page_check();
    if (failed_once) {
        /* The pass-through retry: the caller's own create info, link at the next layer. */
        assert(ci == &app_ci && loader_link.u.pLayerInfo == &next_link);
        check_caller_chain(ci, 0);
    } else if (expect == EXPECT_COPY) {
        assert(ci != &app_ci && ci->queueCreateInfoCount == 1 && ci->pQueueCreateInfos == &queue);
        check_copy_chain(ci);
    } else {
        check_caller_chain(ci, expect == EXPECT_ADDED_STRUCT);
    }
    /* Behave like a lower layer: advance the link node in the chain received. */
    VkLayerDeviceCreateInfo *link = (VkLayerDeviceCreateInfo *)ci->pNext;
    while (link && !(link->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO && link->function == VK_LAYER_LINK_INFO))
        link = (VkLayerDeviceCreateInfo *)link->pNext;
    assert(link && link->u.pLayerInfo == &next_link);
    link->u.pLayerInfo = link->u.pLayerInfo->pNext;
    if (fail_first && !failed_once) { failed_once = 1; return VK_ERROR_FEATURE_NOT_PRESENT; }
    *out = DEVICE;
    return VK_SUCCESS;
}
static PFN_vkVoidFunction VKAPI_CALL mock_gipa(VkInstance inst, const char *name) {
    if (!strcmp(name, "vkCreateDevice")) return (PFN_vkVoidFunction)mock_create;
    return NULL;
}

/* ------------------------------------------------------------ driver */
static char log_path[] = "/tmp/bda_copy_test_XXXXXX";
static char last_line[1024];
static void read_last_line(void) {
    FILE *f = fopen(log_path, "r");
    assert(f);
    char line[1024];
    last_line[0] = 0;
    while (fgets(line, sizeof(line), f)) strcpy(last_line, line);
    fclose(f);
}

/* ------------------------------------------------------------ the state file */
static char state_dir[] = "/tmp/bda_copy_state_XXXXXX";
static char ledger_file[80], state_file[80], state_temp[112], skip_file[80], other_file[80];

static int slurp(const char *path, char *buf, int cap) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    int n = (int)fread(buf, 1, (size_t)cap - 1, f);
    fclose(f);
    buf[n] = 0;
    return n;
}
static void spill(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    assert(f && fputs(text, f) >= 0 && fclose(f) == 0);
}
static void state_text_is(const char *want) {
    char text[1024];
    int n = slurp(state_file, text, sizeof(text));
    if (n < 0 || strcmp(text, want)) {
        fprintf(stderr, "layer.state is:\n%swanted:\n%s", n < 0 ? "(absent)\n" : text, want);
        assert(0);
    }
}
/* The whole file is this process's one line with this code. Returns its stamp. */
static unsigned long long state_is(int code) {
    char text[256], want[96];
    unsigned long long at = 0;
    struct stat st;
    int n = slurp(state_file, text, sizeof(text));
    if (n <= 0 || sscanf(text, "L1 %llu ", &at) != 1) { fprintf(stderr, "no state line, wanted code %d\n", code); assert(0); }
    snprintf(want, sizeof(want), "L1 %llu %ld %d\n", at, (long)getpid(), code);
    state_text_is(want);
    assert(at > 0 && at <= boot_ms());
    assert(stat(state_file, &st) == 0 && (st.st_mode & 0777) == 0600);
    assert(access(state_temp, F_OK) < 0);
    return at;
}
static unsigned long state_inode(void) {
    struct stat st;
    assert(stat(state_file, &st) == 0);
    return (unsigned long)st.st_ino;
}

/* If set, the device of the next run() is then asked for mode=spirv and must give this code. */
static int then_spirv_code;

static void run(const char *name, enum layout l, int mode, int arm, int prot, enum expect e,
                const char *want_log, int want_active_mode, int want_code) {
    build(l, prot);
    our_link.pfnNextGetInstanceProcAddr = mock_gipa;
    expect = e;
    calls = 0; failed_once = 0; malloc_calls = 0; destroyed = 0;
    at_set(&cfg.mode, mode);
    at_set(&cfg.arm, arm);
    VkDevice dev = VK_NULL_HANDLE;
    VkResult r = jt_CreateDevice(PD, &app_ci, NULL, &dev);
    assert(r == VK_SUCCESS && dev == DEVICE);
    assert(calls == (fail_first ? 2 : 1));
    state_is(want_code);
    page_check();
    /* Through the private copy the lower layer advanced only the copy, so
     * the loader's node still points at the next layer. Every other path
     * handed the loader's own node down, and the lower layer advanced it. */
    if (e == EXPECT_COPY && !fail_first) assert(loader_link.u.pLayerInfo == &next_link);
    else assert(loader_link.u.pLayerInfo == next_link.pNext);
    read_last_line();
    if (!strstr(last_line, want_log)) { fprintf(stderr, "%s: log line was: %s", name, last_line); assert(0); }
    struct dev *d = dev_of(DEVICE);
    assert(d && d->active_mode == want_active_mode);
    if (then_spirv_code) {
        /* The settings file asks for SPIR-V later: the device's own reason, if it has one. */
        lock_take(&cfg.lock);
        at_set(&cfg.mode, MODE_SPIRV);
        state_note(d);
        lock_give(&cfg.lock);
        state_is(then_spirv_code);
        then_spirv_code = 0;
    }
    jt_DestroyDevice(DEVICE, NULL);
    assert(destroyed == 1 && !dev_of(DEVICE));
    printf("ok %s: %s", name, strstr(last_line, ": ") + 2);
}

/* A device that stays open, for the present hook. */
static struct dev *open_device(enum layout l, int mode, int arm, enum expect e) {
    build(l, 0);
    our_link.pfnNextGetInstanceProcAddr = mock_gipa;
    expect = e;
    calls = 0; failed_once = 0; malloc_calls = 0; destroyed = 0;
    at_set(&cfg.mode, mode);
    at_set(&cfg.arm, arm);
    VkDevice dev = VK_NULL_HANDLE;
    assert(jt_CreateDevice(PD, &app_ci, NULL, &dev) == VK_SUCCESS && dev == DEVICE && calls == 1);
    assert(dev_of(DEVICE));
    return dev_of(DEVICE);
}
static void close_device(void) {
    jt_DestroyDevice(DEVICE, NULL);
    assert(destroyed == 1 && !dev_of(DEVICE));
}
/* One present with the half-second settings tick due. The driver's present must be reached. */
static void *queue_obj = &dev_dispatch;
static void present_frame(void) {
    VkSwapchainKHR sc = (VkSwapchainKHR)(uintptr_t)0x300;
    uint32_t index = 0;
    VkPresentInfoKHR pi = { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, NULL, 0, NULL, 1, &sc, &index, NULL };
    int before = presents;
    lock_take(&cfg.lock);
    cfg.last_reload = 0;
    lock_give(&cfg.lock);
    assert(jt_QueuePresentKHR((VkQueue)&queue_obj, &pi) == VK_SUCCESS && presents == before + 1);
}

static void state_file_checks(void) {
    char text[1024], want[1024];
    const long me = (long)getpid();
    struct jitter_shm_state led;

    /* What the app's own settings give when the game's feature list cannot be
     * copied: mode=spirv and arm=1. The device is refused and says why. */
    setenv("JITTER_TRIAL_ARM", "1", 1);
    struct dev *d = open_device(UNKNOWN_BEFORE, MODE_SPIRV, 1, EXPECT_CALLER_CHAIN);
    assert(d->active_mode == MODE_OFF && d->armed);
    unsigned long long at = state_is(JT_WHY_APP_FEATURES);
    /* Armed, it keeps the present hook and no other... */
    assert(jt_GetDeviceProcAddr(DEVICE, "vkQueuePresentKHR") == (PFN_vkVoidFunction)jt_QueuePresentKHR);
    assert(jt_GetDeviceProcAddr(DEVICE, "vkCreateSwapchainKHR") == (PFN_vkVoidFunction)mock_create_sc);
    /* ...so every present writes the ledger: this process, not active, no swapchain size. */
    assert(access(ledger_file, F_OK) < 0);
    unsigned long inode = state_inode();
    present_frame();
    FILE *f = fopen(ledger_file, "rb");
    assert(f && fread(&led, 1, sizeof(led), f) == sizeof(led) && fclose(f) == 0);
    assert(led.magic == JITTER_SHM_MAGIC && led.version == JITTER_SHM_VERSION && led.seq_begin == led.seq_end &&
           led.seq_begin && !(led.seq_begin & 1u));
    assert(led.game_pid == (uint32_t)me && !(led.flags & JITTER_SHM_FLAG_ACTIVE) && !led.swap_w && !led.swap_h);
    assert(led.head_frame_idx == 0 && led.slots[0].frame_idx == 0 && led.slots[0].timestamp_ns && !led.slots[0].applied_draws);
    assert(led.pad0 == 0 && led.pad1 == 0);
    /* The same at every later present, past the end of the ring. */
    for (int i = 1; i <= 9; i++) {
        present_frame();
        f = fopen(ledger_file, "rb");
        assert(f && fread(&led, 1, sizeof(led), f) == sizeof(led) && fclose(f) == 0);
        assert(led.seq_begin == led.seq_end && !(led.seq_begin & 1u) && led.head_frame_idx == (uint64_t)i);
        assert(led.slots[i % JITTER_SHM_RING].frame_idx == (uint64_t)i && led.slots[i % JITTER_SHM_RING].timestamp_ns);
        assert(led.game_pid == (uint32_t)me && !(led.flags & JITTER_SHM_FLAG_ACTIVE) && !led.swap_w && !led.swap_h);
    }
    /* Each tick found the same state in the file and left the file alone. */
    assert(state_is(JT_WHY_APP_FEATURES) == at && state_inode() == inode);
    close_device();
    puts("ok state: an armed device that is refused says why and still writes the ledger");

    /* A device that jitters, then each thing that switches the process off. */
    d = open_device(DXVK_EXT_FIRST, MODE_SPIRV, 1, EXPECT_COPY);
    assert(d->active_mode == MODE_SPIRV);
    unsigned long long active_at = state_is(JT_STATE_ACTIVE);
    assert(active_at >= at);
    present_frame();
    assert(state_is(JT_STATE_ACTIVE) == active_at);
    /* The compositor's check names this process in the skip file. */
    snprintf(text, sizeof(text), "skip_pid=%ld\n", me);
    spill(skip_file, text);
    present_frame();
    assert(at_get(&cfg.pid_autoskipped) && at_get(&cfg.mode) == MODE_OFF);
    unsigned long long skip_at = state_is(JT_WHY_AUTOSKIP);
    assert(skip_at >= active_at);
    inode = state_inode();
    present_frame();
    assert(state_is(JT_WHY_AUTOSKIP) == skip_at && state_inode() == inode);
    /* Another process's number there is not this one's. */
    snprintf(text, sizeof(text), "skip_pid=%ld\n", me + 1);
    spill(skip_file, text);
    present_frame();
    state_is(JT_STATE_ACTIVE);
    /* The in-game upscaler comes before the skip file. */
    snprintf(text, sizeof(text), "skip_pid=%ld\n", me);
    spill(skip_file, text);
    setenv("DROIDDECK_UPSCALE", "fsr", 1);
    present_frame();
    state_is(JT_WHY_UPSCALER);
    unlink(skip_file);
    present_frame();
    state_is(JT_WHY_UPSCALER);
    /* Loaded is not in use: its status tells, and an old one from another game does not. */
    char status[1100];
    snprintf(status, sizeof(status), "%s.upscaler", state_file);
    unlink(status);
    setenv("DROIDDECK_UPSCALE", "1", 1);
    setenv("DROIDDECK_UPSCALE_STATUS_FILE", status, 1);
    present_frame(); state_is(JT_STATE_ACTIVE);
    spill(status, "active=1\nrender=640x360\nts_ms=100\n");
    cfg.upscaler_status = 0;
    present_frame(); state_is(JT_STATE_ACTIVE);
    present_frame(); state_is(JT_STATE_ACTIVE);
    spill(status, "active=0\nrender=0x0\nts_ms=200\n"); /* the game starts */
    present_frame(); state_is(JT_STATE_ACTIVE);
    spill(status, "active=1\nrender=640x360\nts_ms=300\n"); /* and calls it */
    present_frame(); state_is(JT_WHY_UPSCALER);
    present_frame(); state_is(JT_WHY_UPSCALER);
    cfg.upscaler_at -= UPSCALER_HOLD_MS; /* ten seconds without a call */
    present_frame(); state_is(JT_STATE_ACTIVE);
    spill(status, "active=1\nrender=640x360\nts_ms=400\n");
    present_frame(); state_is(JT_WHY_UPSCALER);
    unlink(status);
    unsetenv("DROIDDECK_UPSCALE_STATUS_FILE");
    unsetenv("DROIDDECK_UPSCALE");
    /* The player's choice alone is no upscaler: "auto" in a game without one. */
    setenv("DROIDDECK_UPSCALE_MODE", "auto", 1);
    present_frame(); state_is(JT_STATE_ACTIVE);
    unsetenv("DROIDDECK_UPSCALE_MODE");
    /* The settings say off. */
    setenv("JITTER_TRIAL_MODE", "off", 1);
    present_frame();
    state_is(JT_WHY_SETTINGS);
    setenv("JITTER_TRIAL_MODE", "spirv", 1);
    present_frame();
    active_at = state_is(JT_STATE_ACTIVE);
    puts("ok state: skip file, upscaler and mode=off each write their number");

    /* Several processes share the file. Another one's rewrite lost this line:
     * the next tick puts it back, with the time the state began. */
    spill(state_file, "L1 5 111 100\nL1 6 222 2\n");
    present_frame();
    snprintf(want, sizeof(want), "L1 5 111 100\nL1 6 222 2\nL1 %llu %ld 100\n", active_at, me);
    state_text_is(want);
    /* Kept: the other processes' whole lines. Dropped: text that is no line, a
     * stamp after now (an earlier boot), this process's former line, a line
     * without its end. */
    snprintf(text, sizeof(text), "L1 5 111 100\nrubbish\nL1 99999999999999999 333 100\nL1 7 %ld 3\n"
             "L1 6 222 2\nL1 6 222\nL1 6 222 2 1\nL1 8 444 22", me);
    spill(state_file, text);
    present_frame();
    state_text_is(want);
    /* At most eight lines: the seven newest of the others, in the file's order, then this one. */
    spill(state_file, "L1 9 1009 100\nL1 1 1001 100\nL1 8 1008 2\nL1 2 1002 100\nL1 7 1007 100\n"
                      "L1 3 1003 22\nL1 6 1006 100\nL1 4 1004 100\nL1 5 1005 100\n");
    present_frame();
    snprintf(want, sizeof(want), "L1 9 1009 100\nL1 8 1008 2\nL1 7 1007 100\nL1 3 1003 22\nL1 6 1006 100\n"
             "L1 4 1004 100\nL1 5 1005 100\nL1 %llu %ld 100\n", active_at, me);
    state_text_is(want);
    puts("ok state: one line a process, others kept, eight at most");

    /* A file that cannot be written. Each time the present reaches the driver
     * (present_frame checks it) and the next tick tries again.
     * 1. The temporary name is taken by a directory. */
    unlink(state_file);
    assert(mkdir(state_temp, 0700) == 0);
    present_frame();
    assert(access(state_file, F_OK) < 0);
    assert(rmdir(state_temp) == 0);
    /* 2. It is a link: not followed. */
    assert(symlink(other_file, state_temp) == 0);
    present_frame();
    assert(access(state_file, F_OK) < 0 && access(other_file, F_OK) < 0);
    assert(unlink(state_temp) == 0);
    /* 3. The file's own name is taken by a directory: the temporary file is removed again. */
    assert(mkdir(state_file, 0700) == 0);
    present_frame();
    assert(access(state_temp, F_OK) < 0);
    assert(rmdir(state_file) == 0);
    /* 4. A device is created meanwhile. */
    close_device();
    assert(mkdir(state_temp, 0700) == 0);
    d = open_device(UNKNOWN_BEFORE, MODE_SPIRV, 1, EXPECT_CALLER_CHAIN);
    assert(d->active_mode == MODE_OFF && access(state_file, F_OK) < 0);
    assert(rmdir(state_temp) == 0);
    /* The way is free again: the line arrives at the next tick. */
    present_frame();
    state_is(JT_WHY_APP_FEATURES);
    close_device();
    unsetenv("JITTER_TRIAL_ARM");
    puts("ok state: a file that cannot be written changes nothing for the caller");
}

int main(void) {
    page_size = (size_t)sysconf(_SC_PAGESIZE);
    if (page_size < 8192) page_size = 8192;
    assert(page_size <= sizeof(snapshot));
    page = mmap(NULL, page_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(page != MAP_FAILED);
    int fd = mkstemp(log_path);
    assert(fd >= 0);
    close(fd);
    setenv("JITTER_TRIAL_LOG", log_path, 1);
    setenv("JITTER_TRIAL_MODE", "spirv", 1);
    /* The ledger's folder is where the layer keeps its state file. */
    assert(mkdtemp(state_dir));
    snprintf(ledger_file, sizeof(ledger_file), "%s/jitter-state.bin", state_dir);
    snprintf(state_file, sizeof(state_file), "%s/layer.state", state_dir);
    snprintf(state_temp, sizeof(state_temp), "%s/layer.state.%ld.tmp", state_dir, (long)getpid());
    snprintf(skip_file, sizeof(skip_file), "%s/auto-skip.state", state_dir);
    snprintf(other_file, sizeof(other_file), "%s/other", state_dir);
    setenv("JITTER_TRIAL_SHM", ledger_file, 1);
    unsetenv("JITTER_TRIAL_ARM");
    unsetenv("JITTER_TRIAL_AUTOSKIP");
    unsetenv("DROIDDECK_UPSCALE");
    unsetenv("DROIDDECK_UPSCALE_MODE");
    settings_init();
    assert(!strcmp(cfg.state_path, state_file) && !strcmp(cfg.state_tmp, state_temp) && !strcmp(cfg.autoskip_path, skip_file));
    assert(access(state_file, F_OK) < 0);

    instances[0].key = &inst_dispatch;
    instances[0].handle = (VkInstance)&inst_obj;
    instances[0].api = VK_API_VERSION_1_3;
    instances[0].features2 = mock_features2;
    instances[0].props = mock_props;
    instances[0].mem_props = mock_mem_props;
    instances[0].dev_exts = mock_exts;
    instances[0].props2 = mock_props2;

    /* The fix: a DXVK-shaped chain, read-only, gets a private copy. */
    run("dxvk ext-first", DXVK_EXT_FIRST, MODE_SPIRV, 0, 0, EXPECT_COPY, "ACTIVE mode=spirv", MODE_SPIRV, JT_STATE_ACTIVE);
    assert(strstr(last_line, "bda-feature=private-copy"));
    run("dxvk recalled order", DXVK_RECALLED_ORDER, MODE_SPIRV, 0, 0, EXPECT_COPY, "bda-feature=private-copy", MODE_SPIRV, JT_STATE_ACTIVE);
    run("bda struct", BDA_STRUCT, MODE_SPIRV, 0, 0, EXPECT_COPY, "bda-feature=private-copy", MODE_SPIRV, JT_STATE_ACTIVE);
    run("declaring structure first", HEAD, MODE_SPIRV, 0, 0, EXPECT_COPY, "bda-feature=private-copy", MODE_SPIRV, JT_STATE_ACTIVE);
    /* Prepared while the settings say off, which is what the file says until they change. */
    then_spirv_code = JT_STATE_ACTIVE;
    run("auto form", DXVK_EXT_FIRST, MODE_OFF, 1, 0, EXPECT_COPY, "bda-feature=private-copy", MODE_SPIRV, JT_WHY_SETTINGS);

    /* Structures the NDK header lacks, sized from the registry, are copied too. */
    run("newer structures before", NEWER_BEFORE, MODE_SPIRV, 0, 0, EXPECT_COPY, "bda-feature=private-copy", MODE_SPIRV, JT_STATE_ACTIVE);

    /* Unknown structure before the declaration: refused, chain untouched. */
    run("unknown before", UNKNOWN_BEFORE, MODE_SPIRV, 0, 0, EXPECT_CALLER_CHAIN,
        "OFF (bufferDeviceAddress disabled by application; feature list not copyable (structure type 1000999000))", MODE_OFF, JT_WHY_APP_FEATURES);
    then_spirv_code = JT_WHY_APP_FEATURES; /* the reason SPIR-V was skipped is kept for then */
    run("unknown before, auto", UNKNOWN_BEFORE, MODE_OFF, 1, 0, EXPECT_CALLER_CHAIN,
        "ACTIVE mode=viewport", MODE_VIEWPORT, JT_WHY_SETTINGS);
    assert(strstr(last_line, "spirv-skipped: bufferDeviceAddress disabled by application; feature list not copyable (structure type 1000999000)"));

    /* The other reasons are still reported. */
    run("protected queue", DXVK_EXT_FIRST, MODE_SPIRV, 0, 1, EXPECT_CALLER_CHAIN, "OFF (protected queue requested)", MODE_OFF, JT_WHY_PROTECTED);
    device_bda = VK_FALSE;
    run("device lacks", DXVK_EXT_FIRST, MODE_SPIRV, 0, 0, EXPECT_CALLER_CHAIN, "OFF (device lacks bufferDeviceAddress)", MODE_OFF, JT_WHY_NO_BDA);
    device_bda = VK_TRUE;

    /* Allocation failure: the extension list (first malloc), then the copy (second). */
    fail_malloc_at = 1;
    run("names allocation fails", DXVK_EXT_FIRST, MODE_SPIRV, 0, 0, EXPECT_CALLER_CHAIN, "OFF (feature list allocation failed)", MODE_OFF, JT_WHY_NO_MEMORY);
    fail_malloc_at = 2;
    run("copy allocation fails", DXVK_EXT_FIRST, MODE_SPIRV, 0, 0, EXPECT_CALLER_CHAIN, "OFF (feature list allocation failed)", MODE_OFF, JT_WHY_NO_MEMORY);
    fail_malloc_at = 0;

    /* Unchanged cases. */
    run("declared on", DECLARED_ON, MODE_SPIRV, 0, 0, EXPECT_CALLER_CHAIN, "ACTIVE mode=spirv", MODE_SPIRV, JT_STATE_ACTIVE);
    assert(!strstr(last_line, "private-copy"));
    run("not declared", NOT_DECLARED, MODE_SPIRV, 0, 0, EXPECT_ADDED_STRUCT, "ACTIVE mode=spirv", MODE_SPIRV, JT_STATE_ACTIVE);
    assert(!strstr(last_line, "private-copy"));

    /* The downstream create fails once: the retry gets the caller's chain
     * and the loader's link node pointing at the next layer. */
    fail_first = 1;
    run("copy rejected", DXVK_EXT_FIRST, MODE_SPIRV, 0, 0, EXPECT_COPY, "OFF (vkCreateDevice rejected injected features)", MODE_OFF, JT_WHY_REJECTED);
    run("added struct rejected", NOT_DECLARED, MODE_SPIRV, 0, 0, EXPECT_ADDED_STRUCT, "OFF (vkCreateDevice rejected injected features)", MODE_OFF, JT_WHY_REJECTED);
    fail_first = 0;

    /* The reasons left: each has its number in the state file. */
    app_legacy = 1;
    run("legacy extension", NOT_DECLARED, MODE_SPIRV, 0, 0, EXPECT_CALLER_CHAIN,
        "OFF (legacy buffer address extension enabled)", MODE_OFF, JT_WHY_LEGACY_BDA);
    app_legacy = 0;
    fail_buffer = 1;
    run("buffer fails", NOT_DECLARED, MODE_SPIRV, 0, 0, EXPECT_ADDED_STRUCT,
        "OFF (failed to allocate BDA uniform buffer)", MODE_OFF, JT_WHY_NO_BUFFER);
    fail_buffer = 0;
    run("no sample locations extension", NOT_DECLARED, MODE_SAMPLELOC, 0, 0, EXPECT_CALLER_CHAIN,
        "OFF (device lacks VK_EXT_sample_locations)", MODE_OFF, JT_WHY_NO_SL_EXT);
    device_sl_ext = 1;
    then_spirv_code = JT_WHY_UNPREPARED; /* a sample location reason is none for SPIR-V */
    run("no 1x sample locations", NOT_DECLARED, MODE_SAMPLELOC, 0, 0, EXPECT_CALLER_CHAIN,
        "OFF (device sampleLocationSampleCounts omits VK_SAMPLE_COUNT_1_BIT", MODE_OFF, JT_WHY_NO_SL_1X);
    device_sl_1x = 1;
    run("no sample locations call", NOT_DECLARED, MODE_SAMPLELOC, 0, 0, EXPECT_CALLER_CHAIN,
        "OFF (vkCmdSetSampleLocationsEXT missing)", MODE_OFF, JT_WHY_NO_SL_CALL);
    have_set_sl = 1;
    run("sample locations", NOT_DECLARED, MODE_SAMPLELOC, 0, 0, EXPECT_CALLER_CHAIN,
        "ACTIVE mode=sampleloc", MODE_SAMPLELOC, JT_STATE_ACTIVE);
    device_sl_ext = device_sl_1x = have_set_sl = 0;
    /* Off and unarmed, the device gets no hooks: it says so once, since it cannot follow the settings. */
    run("settings off", NOT_DECLARED, MODE_OFF, 0, 0, EXPECT_CALLER_CHAIN, "OFF (mode=off)", MODE_OFF, JT_WHY_BORN_OFF);
    struct dev *born_off = open_device(NOT_DECLARED, MODE_OFF, 0, EXPECT_CALLER_CHAIN);
    assert(born_off->active_mode == MODE_OFF && !born_off->armed);
    assert(jt_GetDeviceProcAddr(DEVICE, "vkQueuePresentKHR") == (PFN_vkVoidFunction)mock_present);
    close_device();
    /* Created for the viewport form without arm=1, then asked for SPIR-V: not prepared for it. */
    then_spirv_code = JT_WHY_UNPREPARED;
    run("viewport", NOT_DECLARED, MODE_VIEWPORT, 0, 0, EXPECT_CALLER_CHAIN, "ACTIVE mode=viewport", MODE_VIEWPORT, JT_STATE_ACTIVE);

    state_file_checks();

    unlink(state_file);
    unlink(ledger_file);
    assert(rmdir(state_dir) == 0);
    unlink(log_path);
    munmap(page, page_size);
    puts("Jitter layer private feature list checks passed");
    return 0;
}
