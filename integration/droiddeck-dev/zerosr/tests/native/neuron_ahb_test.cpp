// Host-side contract for Android import. No loader, display or driver is used.
#undef NDEBUG
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

static int sync_fault;            // refuse the n-th sync from here on
static unsigned long long syncs;  // the flags of every sync, one hex digit each
static int local_ioctl(int fd, unsigned long request, const void *arg);
#define ioctl local_ioctl
#include "neuron_ahb.h"
#undef ioctl
static int local_ioctl(int fd, unsigned long request, const void *arg) {
    assert(fd >= 0 && request == DMA_BUF_IOCTL_SYNC);
    syncs = syncs * 16 + static_cast<const dma_buf_sync *>(arg)->flags;
    if (sync_fault && !--sync_fault) { errno = ENOTTY; return -1; }
    return 0;
}

namespace {
using namespace neuron_ahb;
const auto dev = (VkDevice)1;
const auto gpu = (VkPhysicalDevice)2;
const auto tile = (VkImage)3;
const auto slot = (VkDeviceMemory)4;
AHardwareBuffer owned;
auto &desc = owned.desc;
enum Fault {
    none, query, size, height, compatible, importable, samples, layers, props, short_image, format_bad,
    memory_mask, create, allocate, bind, list_count, list_read, no_copy
};
Fault fault;
unsigned state, calls;
VkImageUsageFlags asked = transfer;
std::vector<const char *> extensions;

VkResult enumerate(VkPhysicalDevice pd, const char *layer, uint32_t *n, VkExtensionProperties *out) {
    assert(pd == gpu && !layer);
    if (fault == (out ? list_read : list_count)) return VK_ERROR_OUT_OF_HOST_MEMORY;
    if (out) {
        assert(*n == extensions.size());
        for (size_t i = 0; i < extensions.size(); ++i) {
            out[i] = {};
            strcpy(out[i].extensionName, extensions[i]);
        }
    }
    *n = uint32_t(extensions.size());
    return VK_SUCCESS;
}

VkResult support(VkPhysicalDevice pd, const VkPhysicalDeviceImageFormatInfo2 *info,
                 VkImageFormatProperties2 *properties) {
    assert(pd == gpu && info->type == VK_IMAGE_TYPE_2D && info->format == format && !info->flags);
    assert(info->tiling == VK_IMAGE_TILING_OPTIMAL && info->usage == asked);
    auto *ext = static_cast<const VkPhysicalDeviceExternalImageFormatInfo *>(info->pNext);
    assert(ext && ext->handleType == handle);
    auto *out = static_cast<VkExternalImageFormatProperties *>(properties->pNext);
    assert(out && out->sType == VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES);
    if (fault == query) return VK_ERROR_FORMAT_NOT_SUPPORTED;
    auto &f = properties->imageFormatProperties;
    f.maxExtent = {fault == size ? 1919u : 1920u, fault == height ? 1079u : 1080u, 1};
    f.maxArrayLayers = fault == layers ? 0 : 1;
    f.maxMipLevels = 1;
    if (fault != samples) f.sampleCounts = VK_SAMPLE_COUNT_1_BIT;
    auto &m = out->externalMemoryProperties;
    if (fault != compatible) m.compatibleHandleTypes = handle;
    if (fault != importable) m.externalMemoryFeatures = VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT;
    return VK_SUCCESS;
}

// Linear and buffer features are decoys: only optimal tiling governs these images.
void features(VkPhysicalDevice pd, VkFormat f, VkFormatProperties2 *out) {
    assert(pd == gpu && f == format && out->sType == VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2);
    out->formatProperties.linearTilingFeatures = ~0u;
    out->formatProperties.optimalTilingFeatures = VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_BLIT_SRC_BIT |
        (fault == no_copy ? 0 : VK_FORMAT_FEATURE_TRANSFER_DST_BIT);
}

VkResult describe(VkDevice d, const AHardwareBuffer *b, VkAndroidHardwareBufferPropertiesANDROID *p) {
    assert(d == dev && b == &owned && state == 0);
    ++calls;
    if (fault == props) return VK_ERROR_INVALID_EXTERNAL_HANDLE;
    auto *fmt = static_cast<VkAndroidHardwareBufferFormatPropertiesANDROID *>(p->pNext);
    assert(fmt && fmt->sType == VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_FORMAT_PROPERTIES_ANDROID);
    fmt->format = fault == format_bad ? VK_FORMAT_UNDEFINED : format;
    p->allocationSize = fault == short_image ? VkDeviceSize(desc.width) * desc.height * 4 - 1 : 8388608;
    p->memoryTypeBits = fault == memory_mask ? 6 : 15;
    return VK_SUCCESS;
}

VkResult create_image(VkDevice d, const VkImageCreateInfo *info, const VkAllocationCallbacks *, VkImage *result) {
    assert(d == dev && !state && info->format == format && info->tiling == VK_IMAGE_TILING_OPTIMAL);
    assert(info->usage == asked && info->initialLayout == VK_IMAGE_LAYOUT_UNDEFINED);
    assert(info->extent.width == desc.width && info->extent.height == desc.height && info->extent.depth == 1);
    assert(info->arrayLayers == 1 && info->mipLevels == 1 && info->samples == VK_SAMPLE_COUNT_1_BIT);
    auto *ext = static_cast<const VkExternalMemoryImageCreateInfo *>(info->pNext);
    assert(ext && ext->sType == VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO);
    assert(ext->handleTypes == handle && !ext->pNext);
    if (fault == create) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    *result = tile;
    state = 1;
    return VK_SUCCESS;
}

VkResult allocate_memory(VkDevice d, const VkMemoryAllocateInfo *info,
                         const VkAllocationCallbacks *, VkDeviceMemory *result) {
    assert(d == dev && state == 1 && info->memoryTypeIndex == 3 && info->allocationSize == 8388608);
    auto *imp = static_cast<const VkImportAndroidHardwareBufferInfoANDROID *>(info->pNext);
    assert(imp && imp->sType == VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID);
    assert(imp->buffer == &owned);
    auto *ded = static_cast<const VkMemoryDedicatedAllocateInfo *>(imp->pNext);
    assert(ded && ded->sType == VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO);
    assert(ded->image == tile && !ded->buffer && !ded->pNext);
    if (fault == allocate) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    *result = slot;
    state = 3;
    return VK_SUCCESS;
}

VkResult bind_memory(VkDevice d, VkImage image, VkDeviceMemory memory, VkDeviceSize offset) {
    assert(d == dev && state == 3 && image == tile && memory == slot && !offset);
    return fault == bind ? VK_ERROR_INVALID_EXTERNAL_HANDLE : VK_SUCCESS;
}

void destroy_image(VkDevice d, VkImage image, const VkAllocationCallbacks *) {
    assert(d == dev && image == tile && (state & 1));
    state &= ~1u;
}
void free_memory(VkDevice d, VkDeviceMemory memory, const VkAllocationCallbacks *) {
    assert(d == dev && memory == slot && state == 2);
    state = 0;
}

// Deliberately no GetImageMemoryRequirements entry. The importer must
// take allocationSize and memoryTypeBits from the native buffer.
struct Api {
    PFN_vkGetAndroidHardwareBufferPropertiesANDROID GetAndroidHardwareBufferPropertiesANDROID = describe;
    PFN_vkCreateImage CreateImage = create_image;
    PFN_vkDestroyImage DestroyImage = destroy_image;
    PFN_vkAllocateMemory AllocateMemory = allocate_memory;
    PFN_vkBindImageMemory BindImageMemory = bind_memory;
    PFN_vkFreeMemory FreeMemory = free_memory;
};

bool is(const char *got, const char *want) { return got && !strcmp(got, want); }

void check_choice() {
    assert(parse_choice(nullptr) == kAuto && parse_choice("") == kAuto && parse_choice("AHB") == kAuto);
    for (int c : {kAuto, kDmabuf, kAhb}) assert(parse_choice(choice_name(c)) == c);
    for (bool d : {false, true})
        for (bool a : {false, true}) {
            assert(choose(kAuto, d, a) == (d ? Import::dmabuf : a ? Import::ahb : Import::none));
            // An override never falls through to the other import.
            assert(choose(kDmabuf, d, a) == (d ? Import::dmabuf : Import::none));
            assert(choose(kAhb, d, a) == (a ? Import::ahb : Import::none));
        }
}

void check_probe() {
    const char *buffers = "VK_ANDROID_external_memory_android_hardware_buffer";
    const char *foreign = "VK_EXT_queue_family_foreign";
    const Queries all{enumerate, support, features, describe};
    assert(!Support{}.ok());
    fault = none;
    extensions = {"VK_KHR_swapchain", foreign, buffers};
    auto s = probe(gpu, all);
    assert(s.ok() && (s.features & VK_FORMAT_FEATURE_BLIT_SRC_BIT) && !(s.features & VK_FORMAT_FEATURE_BLIT_DST_BIT));
    asked = transfer | VK_IMAGE_USAGE_SAMPLED_BIT;
    assert(probe(gpu, all, asked).ok());
    asked = transfer;
    // The device's limit is compared with the planes the caller needs.
    assert(!probe(gpu, all, transfer, 1921, 1080).ok() && !probe(gpu, all, transfer, 1920, 1081).ok());
    fault = height;
    assert(probe(gpu, all, transfer, 1280, 720).ok());
    fault = none;

    assert(is(probe(nullptr, all).refusal, "Vulkan 1.1 queries missing"));
    for (int i = 0; i < 4; ++i) {
        Queries q = all;
        if (i == 0) q.EnumerateDeviceExtensionProperties = nullptr;
        if (i == 1) q.GetPhysicalDeviceImageFormatProperties2 = nullptr;
        if (i == 2) q.GetPhysicalDeviceFormatProperties2 = nullptr;
        if (i == 3) q.GetAndroidHardwareBufferPropertiesANDROID = nullptr;
        assert(is(probe(gpu, q).refusal, i < 3 ? "Vulkan 1.1 queries missing" :
                  "host did not enable the Android hardware buffer extension"));
    }
    const struct { Fault f; const char *why; } table[] = {
        {list_count, "extension list unavailable"}, {list_read, "extension list unavailable"},
        {query, "driver declined RGBA8 Android hardware buffer images"},
        {compatible, "RGBA8 Android hardware buffer images are not importable"},
        {importable, "RGBA8 Android hardware buffer images are not importable"},
        {size, "RGBA8 Android hardware buffer images are too small"},
        {height, "RGBA8 Android hardware buffer images are too small"},
        {samples, "RGBA8 Android hardware buffer images are too small"},
        {layers, "RGBA8 Android hardware buffer images are too small"},
        {no_copy, "RGBA8 lacks transfer support"},
    };
    for (const auto &t : table) {
        fault = t.f;
        assert(is(probe(gpu, all).refusal, t.why));
    }
    fault = none;
    extensions = {foreign};
    assert(is(probe(gpu, all).refusal, "driver lacks VK_ANDROID_external_memory_android_hardware_buffer"));
    extensions = {buffers};
    assert(is(probe(gpu, all).refusal, "driver lacks VK_EXT_queue_family_foreign"));
    extensions.clear();
    assert(!probe(gpu, all).ok());
}

void check_import() {
    Api api{};
    VkPhysicalDeviceMemoryProperties types{};
    types.memoryTypeCount = 4;
    types.memoryTypes[1].propertyFlags = VK_MEMORY_PROPERTY_PROTECTED_BIT;
    types.memoryTypes[2].propertyFlags = VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT;
    types.memoryTypes[3].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    const AHardwareBuffer_Desc good{1280, 720, 1, 1, required, 1280};
    const struct { AHardwareBuffer_Desc d; const char *why; } table[] = {
        {{1280, 720, 1, 1, required, 1328}, "padded stride"},
        {{1280, 720, 1, 1, required, 1279}, "padded stride"},
        {{1280, 720, 2, 1, required, 1280}, "layers"},
        {{1280, 720, 1, 2, required, 1280}, "format"},
        {{1280, 720, 1, 1, required | AHARDWAREBUFFER_USAGE_PROTECTED_CONTENT, 1280}, "protected content"},
        {{1280, 720, 1, 1, required & ~uint64_t(AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT), 1280}, "usage"},
        {{1280, 720, 1, 1, required & ~uint64_t(AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE), 1280}, "usage"},
        {{1280, 720, 1, 1, required & ~uint64_t(AHARDWAREBUFFER_USAGE_CPU_READ_RARELY), 1280}, "usage"},
        {{1280, 720, 1, 1, required & ~uint64_t(AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY), 1280}, "usage"},
        {{1280, 721, 1, 1, required, 1280}, "size"},
        {{960, 540, 1, 1, required, 960}, "size"},
    };
    assert(!refusal(good, 1280, 720) && is(refusal({}, 0, 0), "size"));
    for (const auto &bad : table) {
        desc = bad.d;
        VkImage img{};
        VkDeviceMemory mem{};
        assert(is(import_image(api, dev, types, &owned, 1280, 720, img, mem), bad.why));
        assert(!state && !calls && !img && !mem);
    }
    for (auto geometry : {good, AHardwareBuffer_Desc{1920, 1080, 1, 1, required, 1920}}) {
        desc = geometry;
        for (auto f : {props, short_image, format_bad, memory_mask, create, allocate, bind, none}) {
            fault = f;
            asked = f == none ? transfer | VK_IMAGE_USAGE_SAMPLED_BIT : transfer;
            VkImage img{};
            VkDeviceMemory mem{};
            calls = 0;
            auto run = [&]() { return import_image(api, dev, types, &owned, desc.width, desc.height, img, mem, asked); };
            assert(!run() == (f == none));
            assert(calls == 1);
            if (f == none) {
                assert(img == tile && mem == slot && state == 3);
                assert(is(run(), "invalid arguments") && calls == 1);
                destroy_image(dev, img, nullptr);
                free_memory(dev, mem, nullptr);
            } else assert(!img && !mem);
            assert(!state);
        }
    }
    asked = transfer;
    VkImage img{};
    VkDeviceMemory mem{};
    calls = 0;
    assert(import_image(api, dev, types, nullptr, 1920, 1080, img, mem));
    types.memoryTypeCount = VK_MAX_MEMORY_TYPES + 1;
    assert(import_image(api, dev, types, &owned, 1920, 1080, img, mem));
    types.memoryTypeCount = 4;
    api.GetAndroidHardwareBufferPropertiesANDROID = nullptr;
    assert(is(import_image(api, dev, types, &owned, 1920, 1080, img, mem), "missing entry points"));
    assert(!state && !calls && !img && !mem);
}

// A GPU whose images keep pixel (x, y) at address(x, y), over the bytes the CPU and NPU see as rows.
using Address = std::function<size_t(uint32_t, uint32_t)>;
constexpr uint32_t planes = 9;
struct Memory {
    std::vector<std::vector<uint32_t>> plane;
    explicit Memory(size_t pixels) : plane(planes, std::vector<uint32_t>(pixels)) {}
    void copy(const Address &at, uint32_t from, uint32_t to, const VkImageCopy &r) {
        for (uint32_t y = 0; y < r.extent.height; ++y)
            for (uint32_t x = 0; x < r.extent.width; ++x)
                plane[to][at(r.dstOffset.x + x, r.dstOffset.y + y)] = plane[from][at(r.srcOffset.x + x, r.srcOffset.y + y)];
    }
};

uint32_t prove(const Address &at, uint32_t w, uint32_t h, bool visible = true) {
    Memory m(size_t(w + 64) * (h + 64));
    for (uint32_t i = 0; i < planes; ++i) assert(paint(m.plane[i].data(), w, h, i, planes));
    VkImageCopy r[windows];
    assert(window_copies(w, h, r) == windows);
    Memory gpu_side = m;
    for (uint32_t i = 0; i < planes; ++i)
        for (const auto &region : r) (visible ? m : gpu_side).copy(at, i, (i + 1) % planes, region);
    uint32_t bad = 0;
    for (uint32_t i = 0; i < planes; ++i) bad += check(m.plane[i].data(), w, h, i, planes);
    return bad;
}

void check_layout() {
    for (const uint32_t h : {720u, 1080u}) {
        const uint32_t w = h * 16 / 9;
        Window at[windows];
        assert(window_layout(w, h, at));
        // Inside the image, disjoint, and moved by an odd distance both ways.
        for (int i = 0; i < windows; ++i) {
            const auto &a = at[i];
            assert(a.sx + window_w <= w && a.dx + window_w <= w && a.sy + window_h <= h && a.dy + window_h <= h);
            assert((a.sx ^ a.dx) & 1 && (a.sy ^ a.dy) & 1);
        }
        std::vector<uint8_t> used(size_t(w) * h);
        for (const auto &a : at)
            for (uint32_t y = 0; y < window_h; ++y)
                for (uint32_t x = 0; x < window_w; ++x) {
                    assert(!used[size_t(a.sy + y) * w + a.sx + x]++);
                    assert(!used[size_t(a.dy + y) * w + a.dx + x]++);
                }

        const Address rows = [=](uint32_t x, uint32_t y) { return size_t(y) * w + x; };
        const Address tiled = [=](uint32_t x, uint32_t y) {
            return (size_t(y / 4) * (w / 4) + x / 4) * 16 + (y % 4) * 4 + x % 4;
        };
        const Address swapped = [=](uint32_t x, uint32_t y) { return size_t(y ^ 1) * w + x; };
        assert(!prove(rows, w, h));
        const struct { const char *name; Address at; } wrong[] = {
            {"4x4 tiles", tiled}, {"rows exchanged in pairs", swapped},
            {"pixels exchanged in pairs", [=](uint32_t x, uint32_t y) { return size_t(y) * w + (x ^ 1); }},
            {"padded rows", [=](uint32_t x, uint32_t y) { return size_t(y) * (w + 64) + x; }},
            {"a header before the rows", [=](uint32_t x, uint32_t y) { return size_t(y) * w + x + 1024; }},
        };
        for (const auto &bad : wrong) {
            const uint32_t n = prove(bad.at, w, h);
            assert(n);
            printf("%ux%u %s: %u wrong\n", w, h, bad.name, n);
        }
        assert(prove(rows, w, h, false));  // written somewhere the NPU cannot see

        // Why the copies are displaced: between planes tiled alike, a copy to the
        // same place returns every byte, and the layout stays hidden.
        Memory m(size_t(w) * h);
        for (size_t i = 0; i < m.plane[0].size(); ++i) m.plane[0][i] = uint32_t(i);
        VkImageCopy whole{};
        whole.extent = {w, h, 1};
        m.copy(tiled, 0, 1, whole);
        assert(m.plane[1] == m.plane[0]);

        // One wrong pixel in either half is seen, and so is an untouched plane.
        std::vector<uint32_t> px(size_t(w) * h);
        assert(paint(px.data(), w, h, 0, 2));
        assert(check(px.data(), w, h, 0, 2) == windows * window_w * window_h);
    }
    uint32_t one = 0;
    VkImageCopy r[windows];
    assert(!paint(nullptr, 1280, 720, 0, 9) && !paint(&one, 1280, 720, 9, 9) && !paint(&one, 1280, 720, 0, 1));
    assert(!paint(&one, 640, 720, 0, 9) && !window_copies(1280, 100, r));
    assert(check(nullptr, 1280, 720, 0, 9) == UINT32_MAX && check(&one, 640, 480, 0, 9) == UINT32_MAX);
}

void check_rows() {
    const size_t bytes = 8192;
    const int fd = memfd_create("plane", MFD_CLOEXEC);
    assert(fd >= 0 && !ftruncate(fd, off_t(bytes)));
    {
        Rows rows(fd, bytes, true);
        assert(rows.data());
        rows.data()[2047] = 0x12345678;
        assert(rows.done() && !rows.data() && !rows.done());
    }
    assert(syncs == 0x37);  // RW start, RW end, and no third call
    {
        Rows rows(fd, bytes, false);
        assert(rows.data() && rows.data()[2047] == 0x12345678);
    }
    assert(syncs == 0x3715);  // the destructor ends the read
    sync_fault = 1;
    assert(!Rows(fd, bytes, true).data());
    sync_fault = 2;
    Rows rows(fd, bytes, true);
    assert(rows.data() && !rows.done());
    sync_fault = 0;
    syncs = 0;
    assert(!Rows(-1, bytes, true).data() && !Rows(fd, 0, true).data() && !syncs);
    assert(!close(fd));
}
} // namespace

int main() {
    check_choice();
    check_probe();
    check_import();
    check_layout();
    check_rows();
}
