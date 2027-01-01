// The Android import for the Vulkan host tests: the compositor's backend and
// ZeroFG's portable kit. Include after neuron_ahb.h and mock_plane.h.
//
// Lavapipe cannot import an AHardwareBuffer. Here each plane is a memory file,
// and the import hands that same memory to Vulkan as a host pointer. So the
// backend's own probe, import and layout check run on real images, and the
// bytes the GPU writes are the bytes the mapped file shows.
#pragma once
#include <map>
#include <sys/mman.h>

namespace mock_ahb {
// What the driver does with an imported image. Only rows may be accepted.
enum Storage { rows, padded, hidden };
static Storage storage = rows;
static bool listed = true, enabled = true;  // the driver has the extension, the host enabled it
static bool dmabuf = false;                 // the driver imports DMA-BUF as well
static VkDevice device;
static uint32_t family;
static VkImageUsageFlags usage = neuron_ahb::transfer;  // what the importer under test asks for
constexpr int planes = 9;
static AHardwareBuffer plane[planes];
static off_t plane_bytes;
static std::map<VkDeviceMemory, void *> mapped;

static void open_planes(uint32_t w, uint32_t h) {
    // Room for the padded fault too, in whole pages for the host pointer import.
    plane_bytes = (mock_plane_bytes(device, w + 64, h, VK_IMAGE_TILING_OPTIMAL) + 4095) & ~off_t(4095);
    for (auto &p : plane) {
        p.fd = memfd_create("plane", MFD_CLOEXEC);
        assert(p.fd >= 0 && !ftruncate(p.fd, plane_bytes));
        p.desc = {w, h, 1, AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM, neuron_ahb::required, w};
    }
}
static void close_planes() {
    for (auto &p : plane) {
        assert(!close(p.fd));
        p = {};
    }
}

static VkResult extensions(VkPhysicalDevice, const char *, uint32_t *n, VkExtensionProperties *out) {
    std::vector<const char *> names{"VK_EXT_queue_family_foreign"};
    if (listed) names.push_back("VK_ANDROID_external_memory_android_hardware_buffer");
    if (dmabuf) names.insert(names.end(), {"VK_KHR_external_memory_fd", "VK_EXT_external_memory_dma_buf",
                                           "VK_EXT_image_drm_format_modifier"});
    for (uint32_t i = 0; out && i < names.size(); ++i) {
        assert(*n >= names.size());
        out[i] = {};
        strcpy(out[i].extensionName, names[i]);
    }
    *n = uint32_t(names.size());
    return VK_SUCCESS;
}

static VkResult image_format(VkPhysicalDevice, const VkPhysicalDeviceImageFormatInfo2 *info,
                             VkImageFormatProperties2 *props) {
    auto *ext = static_cast<const VkPhysicalDeviceExternalImageFormatInfo *>(info->pNext);
    while (ext && ext->sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO)
        ext = static_cast<const VkPhysicalDeviceExternalImageFormatInfo *>(ext->pNext);
    assert(ext);
    // A driver without the modifier extension must not be asked about it.
    const bool modifier = info->tiling == VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
    assert(modifier ? dmabuf : info->tiling == VK_IMAGE_TILING_OPTIMAL);
    auto &m = static_cast<VkExternalImageFormatProperties *>(props->pNext)->externalMemoryProperties;
    m.compatibleHandleTypes = ext->handleType;
    m.externalMemoryFeatures = VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT;
    auto &f = props->imageFormatProperties;
    f.maxExtent = {4096, 4096, 1};
    f.maxMipLevels = f.maxArrayLayers = 1;
    f.sampleCounts = VK_SAMPLE_COUNT_1_BIT;
    return VK_SUCCESS;
}

static uint32_t host_types(void *at) {
    VkMemoryHostPointerPropertiesEXT p{VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT};
    auto query = reinterpret_cast<PFN_vkGetMemoryHostPointerPropertiesEXT>(
        vkGetDeviceProcAddr(device, "vkGetMemoryHostPointerPropertiesEXT"));
    assert(query && query(device, VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT, at, &p) == VK_SUCCESS);
    return p.memoryTypeBits;
}
static void *map_plane(const AHardwareBuffer &p) {
    void *at = mmap(nullptr, size_t(plane_bytes), PROT_READ | PROT_WRITE, MAP_SHARED, p.fd, 0);
    assert(at != MAP_FAILED);
    return at;
}

static VkResult buffer_props(VkDevice, const AHardwareBuffer *b, VkAndroidHardwareBufferPropertiesANDROID *p) {
    assert(b >= plane && b < plane + planes && b->fd >= 0);
    void *at = map_plane(*b);
    p->allocationSize = VkDeviceSize(plane_bytes);
    p->memoryTypeBits = host_types(at);
    munmap(at, size_t(plane_bytes));
    static_cast<VkAndroidHardwareBufferFormatPropertiesANDROID *>(p->pNext)->format = VK_FORMAT_R8G8B8A8_UNORM;
    return VK_SUCCESS;
}

static VkResult create_image(VkDevice dev, const VkImageCreateInfo *ci, const VkAllocationCallbacks *a, VkImage *img) {
    auto *ext = static_cast<const VkExternalMemoryImageCreateInfo *>(ci->pNext);
    if (!ext) return vkCreateImage(dev, ci, a, img);  // the backend's own canvases
    assert(ext->handleTypes == neuron_ahb::handle && ci->tiling == VK_IMAGE_TILING_OPTIMAL);
    assert(ci->usage == usage);
    auto local_ext = *ext;
    local_ext.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
    auto local = *ci;
    local.pNext = &local_ext;
    if (storage == padded) local.extent.width += 64;
    return vkCreateImage(dev, &local, a, img);
}

static VkResult allocate(VkDevice dev, const VkMemoryAllocateInfo *ai, const VkAllocationCallbacks *a,
                         VkDeviceMemory *mem) {
    auto *imp = static_cast<const VkImportAndroidHardwareBufferInfoANDROID *>(ai->pNext);
    if (!imp) return vkAllocateMemory(dev, ai, a, mem);
    assert(imp->sType == VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID);
    assert(static_cast<const VkMemoryDedicatedAllocateInfo *>(imp->pNext)->image);
    VkImportMemoryHostPointerInfoEXT host{VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT};
    host.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
    host.pHostPointer = storage == hidden ?
        mmap(nullptr, size_t(plane_bytes), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) :
        map_plane(*imp->buffer);
    assert(host.pHostPointer != MAP_FAILED);
    auto local = *ai;
    local.pNext = &host;
    const auto rc = vkAllocateMemory(dev, &local, a, mem);
    assert(rc == VK_SUCCESS && !mapped.count(*mem));
    mapped[*mem] = host.pHostPointer;
    return rc;
}
static void free_memory(VkDevice dev, VkDeviceMemory mem, const VkAllocationCallbacks *a) {
    vkFreeMemory(dev, mem, a);
    if (auto it = mapped.find(mem); it != mapped.end()) {
        assert(!munmap(it->second, size_t(plane_bytes)));
        mapped.erase(it);
    }
}

/* ── Foreign ownership, for either import ── */

static std::map<VkImage, bool> held;  // planes seen, and whether our queue owns each
static unsigned acquires, releases;

// Call from the CmdPipelineBarrier hook, before it drops the queue families.
static void track(uint32_t n, const VkImageMemoryBarrier *img) {
    for (uint32_t i = 0; i < n; ++i) {
        const auto src = img[i].srcQueueFamilyIndex, dst = img[i].dstQueueFamilyIndex;
        if (src == dst) continue;
        const bool take = src == VK_QUEUE_FAMILY_FOREIGN_EXT;
        assert(take ? dst == family : src == family && dst == VK_QUEUE_FAMILY_FOREIGN_EXT);
        assert(held[img[i].image] != take);
        held[img[i].image] = take;
        ++(take ? acquires : releases);
    }
}
// Call from the copy and blit hooks: a plane may be touched only while it is held.
static void used(VkImage image) {
    auto it = held.find(image);
    assert(it == held.end() || it->second);
}
// At the end of a compositor session every plane is back with the worker. The
// kit's presenter keeps the outputs it published until the next pair takes them,
// so its test says how many may stay. Handles may be reused afterwards.
static void forget(unsigned kept = 0) {
    unsigned ours = 0;
    for (const auto &h : held) ours += h.second;
    if (ours != kept) printf("planes still held: %u, expected %u\n", ours, kept);
    assert(ours == kept);
    held.clear();
}

// The same hooks for a host that resolves every call through the loader.
static void barrier(VkCommandBuffer cmd, VkPipelineStageFlags src, VkPipelineStageFlags dst, VkDependencyFlags flags,
                    uint32_t nm, const VkMemoryBarrier *mem, uint32_t nb, const VkBufferMemoryBarrier *buf,
                    uint32_t ni, const VkImageMemoryBarrier *img) {
    track(ni, img);
    std::vector<VkImageMemoryBarrier> local(img, img + ni);
    for (auto &b : local) b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    vkCmdPipelineBarrier(cmd, src, dst, flags, nm, mem, nb, buf, ni, local.data());
}
static void copy(VkCommandBuffer cmd, VkImage s, VkImageLayout sl, VkImage d, VkImageLayout dl, uint32_t n,
                 const VkImageCopy *r) {
    used(s);
    used(d);
    vkCmdCopyImage(cmd, s, sl, d, dl, n, r);
}
static void blit(VkCommandBuffer cmd, VkImage s, VkImageLayout sl, VkImage d, VkImageLayout dl, uint32_t n,
                 const VkImageBlit *r, VkFilter f) {
    used(s);
    used(d);
    vkCmdBlitImage(cmd, s, sl, d, dl, n, r, f);
}

static bool whole_device;  // route every hook above through device_proc
static PFN_vkVoidFunction device_proc(VkDevice dev, const char *name) {
    if (!strcmp(name, "vkGetAndroidHardwareBufferPropertiesANDROID"))
        return enabled ? reinterpret_cast<PFN_vkVoidFunction>(buffer_props) : nullptr;
    // Extension functions the DMA-BUF probes look for. None is called here.
    if (!strcmp(name, "vkGetMemoryFdPropertiesKHR") || !strcmp(name, "vkGetImageDrmFormatModifierPropertiesEXT"))
        return dmabuf ? reinterpret_cast<PFN_vkVoidFunction>(device_proc) : nullptr;
    const struct { const char *name; PFN_vkVoidFunction hook; } hooks[] = {
        {"vkCreateImage", reinterpret_cast<PFN_vkVoidFunction>(create_image)},
        {"vkAllocateMemory", reinterpret_cast<PFN_vkVoidFunction>(allocate)},
        {"vkFreeMemory", reinterpret_cast<PFN_vkVoidFunction>(free_memory)},
        {"vkCmdPipelineBarrier", reinterpret_cast<PFN_vkVoidFunction>(barrier)},
        {"vkCmdCopyImage", reinterpret_cast<PFN_vkVoidFunction>(copy)},
        {"vkCmdBlitImage", reinterpret_cast<PFN_vkVoidFunction>(blit)},
    };
    for (const auto &h : hooks)
        if (whole_device && !strcmp(name, h.name)) return h.hook;
    return vkGetDeviceProcAddr(dev, name);
}
static PFN_vkVoidFunction instance_proc(VkInstance i, const char *name) {
    if (!strcmp(name, "vkGetDeviceProcAddr")) return reinterpret_cast<PFN_vkVoidFunction>(device_proc);
    if (!strcmp(name, "vkEnumerateDeviceExtensionProperties")) return reinterpret_cast<PFN_vkVoidFunction>(extensions);
    if (!strcmp(name, "vkGetPhysicalDeviceImageFormatProperties2"))
        return reinterpret_cast<PFN_vkVoidFunction>(image_format);
    return vkGetInstanceProcAddr(i, name);
}
} // namespace mock_ahb
