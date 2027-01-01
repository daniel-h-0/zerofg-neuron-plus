/* Neuron+ planes as native Android images, for drivers without DMA-BUF and
 * DRM modifier import (Qualcomm's own Adreno driver).
 *
 * Nothing here names a GPU or a driver version. A device qualifies by what it
 * reports, and every session then proves the part Vulkan cannot report: that
 * the GPU reads and writes these planes as the plain rows the NPU uses.
 *
 * Allocation, DSP access, fences, foreign ownership and the nine-slot ring
 * stay with the host. The ZeroFG kit carries an identical copy of this file
 * in present/link. tests/native/startup_test.py keeps the two the same.
 */
#pragma once
#include <android/hardware_buffer.h>
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_android.h>
#include <errno.h>
#include <linux/dma-buf.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <vector>

namespace neuron_ahb {
constexpr VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
// Copies and blits need only these. A host that samples a plane adds SAMPLED.
constexpr VkImageUsageFlags transfer = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
constexpr auto handle = VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID;
constexpr uint64_t required = AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT |
                              AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
                              AHARDWAREBUFFER_USAGE_CPU_READ_RARELY |
                              AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY;

/* ── Which import to use ─────────────────────────────────────────────────── */

enum class Import { none, dmabuf, ahb };
enum Choice : int { kAuto = 0, kDmabuf = 1, kAhb = 2 };

inline int parse_choice(const char *v) {
    if (!v) return kAuto;
    return !strcmp(v, "dmabuf") ? kDmabuf : !strcmp(v, "ahb") ? kAhb : kAuto;
}
inline const char *choice_name(int c) { return c == kDmabuf ? "dmabuf" : c == kAhb ? "ahb" : "auto"; }

// DMA-BUF states its modifier and pitch, so it stays first. An override never
// falls through to the other import.
inline Import choose(int choice, bool dmabuf, bool ahb) {
    if (choice == kDmabuf) return dmabuf ? Import::dmabuf : Import::none;
    if (choice == kAhb) return ahb ? Import::ahb : Import::none;
    return dmabuf ? Import::dmabuf : ahb ? Import::ahb : Import::none;
}

/* ── What the device reports ─────────────────────────────────────────────── */

struct Queries {
    PFN_vkEnumerateDeviceExtensionProperties EnumerateDeviceExtensionProperties = nullptr;
    PFN_vkGetPhysicalDeviceImageFormatProperties2 GetPhysicalDeviceImageFormatProperties2 = nullptr;
    PFN_vkGetPhysicalDeviceFormatProperties2 GetPhysicalDeviceFormatProperties2 = nullptr;
    // Null unless the host enabled the Android extension on this device. That
    // extension requires VK_EXT_queue_family_foreign to be enabled with it.
    PFN_vkGetAndroidHardwareBufferPropertiesANDROID GetAndroidHardwareBufferPropertiesANDROID = nullptr;
};

struct Support {
    const char *refusal = "not checked";  // null when the import can be used
    VkFormatFeatureFlags features = 0;    // for blits and sampling of the imported planes
    bool ok() const { return !refusal; }
};

inline bool lists(const std::vector<VkExtensionProperties> &all, const char *name) {
    for (const auto &e : all)
        if (!strcmp(e.extensionName, name)) return true;
    return false;
}

inline Support probe(VkPhysicalDevice gpu, const Queries &vk, VkImageUsageFlags usage = transfer,
                     uint32_t max_w = 1920, uint32_t max_h = 1080) {
    Support s;
    auto refuse = [&](const char *why) { s.refusal = why; return s; };
    if (!gpu || !vk.EnumerateDeviceExtensionProperties || !vk.GetPhysicalDeviceImageFormatProperties2 ||
        !vk.GetPhysicalDeviceFormatProperties2)
        return refuse("Vulkan 1.1 queries missing");
    uint32_t n = 0;
    if (vk.EnumerateDeviceExtensionProperties(gpu, nullptr, &n, nullptr) != VK_SUCCESS)
        return refuse("extension list unavailable");
    std::vector<VkExtensionProperties> list(n);
    if (n && vk.EnumerateDeviceExtensionProperties(gpu, nullptr, &n, list.data()) != VK_SUCCESS)
        return refuse("extension list unavailable");
    list.resize(n);
    if (!lists(list, VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME))
        return refuse("driver lacks VK_ANDROID_external_memory_android_hardware_buffer");
    if (!lists(list, VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME))
        return refuse("driver lacks VK_EXT_queue_family_foreign");
    if (!vk.GetAndroidHardwareBufferPropertiesANDROID)
        return refuse("host did not enable the Android hardware buffer extension");

    VkPhysicalDeviceExternalImageFormatInfo ext{};
    ext.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO;
    ext.handleType = handle;
    VkPhysicalDeviceImageFormatInfo2 info{};
    info.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2;
    info.pNext = &ext;
    info.type = VK_IMAGE_TYPE_2D;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.format = format;
    info.usage = usage;
    VkExternalImageFormatProperties external{};
    external.sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES;
    VkImageFormatProperties2 props{};
    props.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2;
    props.pNext = &external;
    if (vk.GetPhysicalDeviceImageFormatProperties2(gpu, &info, &props) != VK_SUCCESS)
        return refuse("driver declined RGBA8 Android hardware buffer images");
    const auto &f = props.imageFormatProperties;
    const auto &m = external.externalMemoryProperties;
    if (!(m.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT) ||
        !(m.compatibleHandleTypes & handle))
        return refuse("RGBA8 Android hardware buffer images are not importable");
    if (f.maxExtent.width < max_w || f.maxExtent.height < max_h || !f.maxExtent.depth ||
        !f.maxArrayLayers || !f.maxMipLevels || !(f.sampleCounts & VK_SAMPLE_COUNT_1_BIT))
        return refuse("RGBA8 Android hardware buffer images are too small");

    // A plane is created with a real VkFormat, never an external format, so
    // the format's optimal-tiling features are the ones that govern it.
    VkFormatProperties2 fp{};
    fp.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2;
    vk.GetPhysicalDeviceFormatProperties2(gpu, format, &fp);
    s.features = fp.formatProperties.optimalTilingFeatures;
    constexpr VkFormatFeatureFlags copies = VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
    if ((s.features & copies) != copies) return refuse("RGBA8 lacks transfer support");
    s.refusal = nullptr;
    return s;
}

/* ── One plane ───────────────────────────────────────────────────────────── */

// Null for a plane the worker and the GPU can share, else what is wrong with
// it. The worker's rows are exactly 4*w bytes, so a padded stride is refused.
inline const char *refusal(const AHardwareBuffer_Desc &d, uint32_t w, uint32_t h) {
    if (!w || !h || d.width != w || d.height != h) return "size";
    if (d.layers != 1) return "layers";
    if (d.format != AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM) return "format";
    if (d.stride != w) return "padded stride";
    if (d.usage & AHARDWAREBUFFER_USAGE_PROTECTED_CONTENT) return "protected content";
    if ((d.usage & required) != required) return "usage";
    return nullptr;
}

// Vulkan requires a dedicated allocation for an imported AHB image.
// The AHB supplies the size and allowed memory types. Querying the image
// memory requirements before binding it is invalid for this handle type.
// Returns null and sets both handles, or the reason and leaves both alone.
template<class Api>
const char *import_image(Api &vk, VkDevice dev, const VkPhysicalDeviceMemoryProperties &types,
                         AHardwareBuffer *buffer, uint32_t w, uint32_t h,
                         VkImage &image, VkDeviceMemory &memory, VkImageUsageFlags usage = transfer) {
    if (image || memory || !buffer || !dev) return "invalid arguments";
    if (!vk.GetAndroidHardwareBufferPropertiesANDROID || !vk.CreateImage || !vk.DestroyImage ||
        !vk.AllocateMemory || !vk.BindImageMemory || !vk.FreeMemory || types.memoryTypeCount > VK_MAX_MEMORY_TYPES)
        return "missing entry points";
    AHardwareBuffer_Desc desc{};
    AHardwareBuffer_describe(buffer, &desc);
    if (const char *why = refusal(desc, w, h)) return why;
    VkAndroidHardwareBufferFormatPropertiesANDROID fmt{};
    fmt.sType = VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_FORMAT_PROPERTIES_ANDROID;
    VkAndroidHardwareBufferPropertiesANDROID props{};
    props.sType = VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID;
    props.pNext = &fmt;
    if (vk.GetAndroidHardwareBufferPropertiesANDROID(dev, buffer, &props) != VK_SUCCESS)
        return "driver declined the buffer";
    if (fmt.format != format) return "driver format";
    if (props.allocationSize < VkDeviceSize(w) * h * 4) return "allocation size";
    uint32_t index = UINT32_MAX;
    for (uint32_t i = 0; i < types.memoryTypeCount; ++i) {
        const auto flags = types.memoryTypes[i].propertyFlags;
        if (!(props.memoryTypeBits & (1u << i)) ||
            (flags & (VK_MEMORY_PROPERTY_PROTECTED_BIT | VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT))) continue;
        index = i;
        if (flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) break;
    }
    if (index == UINT32_MAX) return "memory type";
    VkExternalMemoryImageCreateInfo ext{};
    ext.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
    ext.handleTypes = handle;
    VkImageCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.pNext = &ext;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = format;
    ci.extent = {w, h, 1};
    ci.mipLevels = ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = usage;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImage local{};
    if (vk.CreateImage(dev, &ci, nullptr, &local) != VK_SUCCESS) return "image creation";
    VkMemoryDedicatedAllocateInfo dedicated{};
    dedicated.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
    dedicated.image = local;
    VkImportAndroidHardwareBufferInfoANDROID imp{};
    imp.sType = VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID;
    imp.pNext = &dedicated;
    imp.buffer = buffer;
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.pNext = &imp;
    ai.allocationSize = props.allocationSize;
    ai.memoryTypeIndex = index;
    VkDeviceMemory storage{};
    if (vk.AllocateMemory(dev, &ai, nullptr, &storage) != VK_SUCCESS) {
        vk.DestroyImage(dev, local, nullptr);
        return "memory import";
    }
    if (vk.BindImageMemory(dev, local, storage, 0) != VK_SUCCESS) {
        vk.DestroyImage(dev, local, nullptr);
        vk.FreeMemory(dev, storage, nullptr);
        return "memory binding";
    }
    image = local;
    memory = storage;
    return nullptr;
}

/* ── Do the GPU and the NPU see the same rows? ───────────────────────────── */

/* Vulkan has no query for the layout behind an optimal-tiling image, and a
 * driver may tile or compress it. The NPU reads the allocation as tight rows.
 *
 * So at session start the CPU paints small windows straight into the mapped
 * allocation, the GPU copies each one to a different place in the next plane,
 * and the CPU compares the destination. The distance moved is odd in x and y.
 * A copy to the same place would not do: if source and destination are tiled
 * alike, the bytes survive it and the mistake stays hidden.
 *
 * Call paint() on every plane, submit window_copies() from plane i to plane
 * (i+1) % count, wait for the fence, then check() every plane. */
constexpr uint32_t window_w = 93, window_h = 23;
constexpr int windows = 3;
struct Window { uint32_t sx, sy, dx, dy; };

// Together these touch all four corners, so a wrong pitch or offset shows up.
inline bool window_layout(uint32_t w, uint32_t h, Window out[windows]) {
    if (w < 8 * window_w || h < 8 * window_h) return false;
    const uint32_t r = w - window_w, b = h - window_h;
    const Window all[windows] = {
        {0, 0, r, b}, {r, 0, 0, b}, {w / 2 - 2 * window_w, h / 2 - 2 * window_h, w / 2 + 7, h / 2 + 5}};
    for (int i = 0; i < windows; ++i) out[i] = all[i];
    return true;
}

inline uint32_t window_pixel(uint32_t plane, int window, uint32_t x, uint32_t y) {
    uint32_t v = 0x9e3779b9u * (plane + 1) ^ 0x85ebca6bu * uint32_t(window + 1) ^ (y * window_w + x);
    v = (v ^ (v >> 15)) * 0x2c1b3c6du;
    return v ^ (v >> 13);
}

// rows: w*4 bytes each. The destination starts as the inverse of the answer.
inline bool paint(uint32_t *rows, uint32_t w, uint32_t h, uint32_t plane, uint32_t count) {
    Window at[windows];
    if (!rows || count < 2 || plane >= count || !window_layout(w, h, at)) return false;
    const uint32_t from = (plane + count - 1) % count;
    for (int i = 0; i < windows; ++i)
        for (uint32_t y = 0; y < window_h; ++y)
            for (uint32_t x = 0; x < window_w; ++x) {
                rows[size_t(at[i].sy + y) * w + at[i].sx + x] = window_pixel(plane, i, x, y);
                rows[size_t(at[i].dy + y) * w + at[i].dx + x] = ~window_pixel(from, i, x, y);
            }
    return true;
}

inline uint32_t window_copies(uint32_t w, uint32_t h, VkImageCopy out[windows]) {
    Window at[windows];
    if (!window_layout(w, h, at)) return 0;
    for (int i = 0; i < windows; ++i) {
        out[i] = {};
        out[i].srcSubresource = out[i].dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        out[i].srcOffset = {int32_t(at[i].sx), int32_t(at[i].sy), 0};
        out[i].dstOffset = {int32_t(at[i].dx), int32_t(at[i].dy), 0};
        out[i].extent = {window_w, window_h, 1};
    }
    return windows;
}

// Pixels that are not where tight rows put them. Zero is the only pass.
inline uint32_t check(const uint32_t *rows, uint32_t w, uint32_t h, uint32_t plane, uint32_t count) {
    Window at[windows];
    if (!rows || count < 2 || plane >= count || !window_layout(w, h, at)) return UINT32_MAX;
    const uint32_t from = (plane + count - 1) % count;
    uint32_t bad = 0;
    for (int i = 0; i < windows; ++i)
        for (uint32_t y = 0; y < window_h; ++y)
            for (uint32_t x = 0; x < window_w; ++x) {
                bad += rows[size_t(at[i].dy + y) * w + at[i].dx + x] != window_pixel(from, i, x, y);
                // The copy must leave the source as the CPU wrote it.
                bad += rows[size_t(at[i].sy + y) * w + at[i].sx + x] != window_pixel(plane, i, x, y);
            }
    return bad;
}

/* The allocation itself, as the NPU maps it. AHardwareBuffer_lock is not used
 * here: a gralloc may hand back a converted view, which would hide the fault. */
class Rows {
    void *ptr = MAP_FAILED;
    size_t size = 0;
    int fd = -1;
    uint64_t access = 0;
    bool sync(uint64_t how) const {
        dma_buf_sync s{};
        s.flags = how | access;
        int rc;
        do rc = ioctl(fd, DMA_BUF_IOCTL_SYNC, &s); while (rc < 0 && errno == EINTR);
        return rc == 0;
    }
public:
    // Borrows fd, which must stay open until this object is gone.
    Rows(int plane, size_t bytes, bool write) : size(bytes), fd(plane) {
        if (fd < 0 || !size) return;
        access = write ? DMA_BUF_SYNC_RW : DMA_BUF_SYNC_READ;
        ptr = mmap(nullptr, size, write ? PROT_READ | PROT_WRITE : PROT_READ, MAP_SHARED, fd, 0);
        if (ptr != MAP_FAILED && !sync(DMA_BUF_SYNC_START)) {
            munmap(ptr, size);
            ptr = MAP_FAILED;
        }
    }
    Rows(const Rows &) = delete;
    Rows &operator=(const Rows &) = delete;
    ~Rows() { done(); }
    uint32_t *data() const { return ptr == MAP_FAILED ? nullptr : static_cast<uint32_t *>(ptr); }
    // False if the CPU's writes could not be handed over.
    bool done() {
        if (ptr == MAP_FAILED) return false;
        const bool ok = sync(DMA_BUF_SYNC_END);
        munmap(ptr, size);
        ptr = MAP_FAILED;
        return ok;
    }
};
} // namespace neuron_ahb
