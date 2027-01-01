// What a device's Vulkan driver does with the worker's planes. No worker, NPU,
// application or display: safe to run on any Android device over adb.
//
// It prints the probe's answer, imports nine planes as the compositor does,
// proves their layout, moves whole pictures between them and ordinary images
// in both directions, and times those copies on the GPU's own clock.
#define VK_NO_PROTOTYPES
#include "device.hpp"
#include "dma_handle.hpp"
#include "neuron_ahb.h"
#include <chrono>

using Pixels = std::vector<uint32_t>;
constexpr int kPlanes = 9, kRounds = 40;
static unsigned failures;
static double now_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

template <class T> static T entry(Gpu &g, const char *name) {
    auto p = reinterpret_cast<T>(g.vkGetDeviceProcAddr(g.device, name));
    return p ? p : reinterpret_cast<T>(g.vkGetInstanceProcAddr(g.instance, name));
}

static void owner(Gpu &g, VkImage image, bool take, bool discard = false) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    b.oldLayout = discard ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_GENERAL;
    b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.srcQueueFamilyIndex = take ? VK_QUEUE_FAMILY_FOREIGN_EXT : g.family;
    b.dstQueueFamilyIndex = take ? g.family : VK_QUEUE_FAMILY_FOREIGN_EXT;
    (take ? b.dstAccessMask : b.srcAccessMask) = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    g.vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr,
                           0, nullptr, 1, &b);
}

static void size(Gpu &g, uint32_t w, uint32_t h) {
    AHardwareBuffer_Desc desc{};
    desc.width = w;
    desc.height = h;
    desc.layers = 1;
    desc.format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
    desc.usage = neuron_ahb::required | AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY;
    AHardwareBuffer *buffer[kPlanes]{};
    int fd[kPlanes];
    VkImage plane[kPlanes]{};
    VkDeviceMemory memory[kPlanes]{};
    const size_t pixels = size_t(w) * h;
    for (int i = 0; i < kPlanes; ++i) {
        check(!AHardwareBuffer_allocate(&desc, &buffer[i]), "allocate a plane");
        fd[i] = allocationFd(buffer[i], off_t(pixels * 4), off_t(pixels * 4 + w * 4 * 128));
    }
    AHardwareBuffer_Desc got{};
    AHardwareBuffer_describe(buffer[0], &got);
    printf("%ux%u: plane stride=%u pixels\n", w, h, got.stride);

    struct {
        PFN_vkGetAndroidHardwareBufferPropertiesANDROID GetAndroidHardwareBufferPropertiesANDROID;
        PFN_vkCreateImage CreateImage;
        PFN_vkDestroyImage DestroyImage;
        PFN_vkAllocateMemory AllocateMemory;
        PFN_vkBindImageMemory BindImageMemory;
        PFN_vkFreeMemory FreeMemory;
    } api{entry<PFN_vkGetAndroidHardwareBufferPropertiesANDROID>(g, "vkGetAndroidHardwareBufferPropertiesANDROID"),
          g.vkCreateImage, g.vkDestroyImage, g.vkAllocateMemory, g.vkBindImageMemory, g.vkFreeMemory};
    VkPhysicalDeviceMemoryProperties types{};
    g.vkGetPhysicalDeviceMemoryProperties(g.physical, &types);
    double t = now_ms();
    for (int i = 0; i < kPlanes; ++i)
        if (auto *why = neuron_ahb::import_image(api, g.device, types, buffer[i], w, h, plane[i], memory[i]))
            throw std::runtime_error(std::string("plane import: ") + why);
    g.begin();
    for (auto p : plane) owner(g, p, true, true), owner(g, p, false);
    g.submit();
    const double import_ms = now_ms() - t;

    auto copy_image = entry<PFN_vkCmdCopyImage>(g, "vkCmdCopyImage");
    auto blit_image = entry<PFN_vkCmdBlitImage>(g, "vkCmdBlitImage");
    t = now_ms();
    for (int i = 0; i < kPlanes; ++i) {
        neuron_ahb::Rows rows(fd[i], pixels * 4, true);
        check(neuron_ahb::paint(rows.data(), w, h, i, kPlanes) && rows.done(), "map a plane");
    }
    VkImageCopy move[neuron_ahb::windows];
    const uint32_t n = neuron_ahb::window_copies(w, h, move);
    g.begin();
    for (auto p : plane) owner(g, p, true);
    for (int i = 0; i < kPlanes; ++i)
        copy_image(g.cmd, plane[i], VK_IMAGE_LAYOUT_GENERAL, plane[(i + 1) % kPlanes], VK_IMAGE_LAYOUT_GENERAL, n, move);
    for (auto p : plane) owner(g, p, false);
    g.submit();
    uint32_t moved = 0;
    for (int i = 0; i < kPlanes; ++i) {
        neuron_ahb::Rows rows(fd[i], pixels * 4, false);
        check(rows.data(), "map a plane");
        moved += neuron_ahb::check(rows.data(), w, h, i, kPlanes);
    }
    printf("  import of nine=%.1f ms, layout check=%.1f ms, misplaced pixels=%u: %s\n", import_ms, now_ms() - t, moved,
           moved ? "NOT tight rows, such planes are refused" : "tight rows");
    failures += moved != 0;

    // Whole pictures: CPU -> plane -> ordinary image -> next plane -> CPU.
    g.begin();
    const VkImage a = g.image(w, h, Gpu::format, false).image, b = g.image(w, h, Gpu::format, false).image;
    g.submit();
    VkImageCopy whole{};
    whole.srcSubresource = whole.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    whole.extent = {w, h, 1};
    VkImageBlit same{};
    same.srcSubresource = same.dstSubresource = whole.srcSubresource;
    same.srcOffsets[1] = same.dstOffsets[1] = {int32_t(w), int32_t(h), 1};
    auto between = [&] {
        VkMemoryBarrier m{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        m.srcAccessMask = m.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        g.vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &m, 0,
                               nullptr, 0, nullptr);
    };
    size_t wrong = 0;
    for (int i = 0; i < kPlanes; ++i) {
        Pixels px(pixels);
        for (size_t k = 0; k < pixels; ++k) px[k] = (uint32_t(k) * 0x25a39b17u ^ uint32_t(k >> 9)) + 0x7b377725u * i;
        const int next = (i + 1) % kPlanes;
        zr::link::plane_write(fd[i], px);
        g.begin();
        owner(g, plane[i], true);
        copy_image(g.cmd, plane[i], VK_IMAGE_LAYOUT_GENERAL, a, VK_IMAGE_LAYOUT_GENERAL, 1, &whole);
        owner(g, plane[i], false);
        between();
        owner(g, plane[next], true);
        copy_image(g.cmd, a, VK_IMAGE_LAYOUT_GENERAL, plane[next], VK_IMAGE_LAYOUT_GENERAL, 1, &whole);
        owner(g, plane[next], false);
        g.submit();
        wrong += zr::link::differing(zr::link::plane_read(fd[next], pixels), px);
    }
    printf("  whole pictures through nine planes: differing pixels=%zu\n", wrong);
    failures += wrong != 0;

    // GPU time of one transfer each. The control has an ordinary image on both sides.
    VkQueryPool pool{};
    VkQueryPoolCreateInfo qc{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qc.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qc.queryCount = 2;
    VK(g.vkCreateQueryPool(g.device, &qc, nullptr, &pool));
    auto timed = [&](const char *name, VkImage plane_used, auto &&record) {
        std::vector<double> v;
        for (int i = 0; i < kRounds; ++i) {
            g.begin();
            g.vkCmdResetQueryPool(g.cmd, pool, 0, 2);
            if (plane_used) owner(g, plane_used, true);
            between();
            g.vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, pool, 0);
            record();
            g.vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, pool, 1);
            if (plane_used) owner(g, plane_used, false);
            g.submit();
            uint64_t ticks[2]{};
            VK(g.vkGetQueryPoolResults(g.device, pool, 0, 2, sizeof ticks, ticks, 8,
                                       VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
            v.push_back(double((ticks[1] - ticks[0]) & g.mask) * g.usPerTick / 1000);
        }
        std::sort(v.begin(), v.end());
        printf("  GPU ms %-22s min=%.3f median=%.3f\n", name, v.front(), v[v.size() / 2]);
    };
    constexpr auto general = VK_IMAGE_LAYOUT_GENERAL;
    timed("image to image copy", VK_NULL_HANDLE, [&] { copy_image(g.cmd, a, general, b, general, 1, &whole); });
    timed("image to plane copy", plane[0], [&] { copy_image(g.cmd, a, general, plane[0], general, 1, &whole); });
    timed("plane to image copy", plane[0], [&] { copy_image(g.cmd, plane[0], general, b, general, 1, &whole); });
    timed("plane to image blit", plane[0],
          [&] { blit_image(g.cmd, plane[0], general, b, general, 1, &same, VK_FILTER_LINEAR); });
    g.vkDestroyQueryPool(g.device, pool, nullptr);
    for (int i = 0; i < kPlanes; ++i) {
        g.vkDestroyImage(g.device, plane[i], nullptr);
        g.vkFreeMemory(g.device, memory[i], nullptr);
        close(fd[i]);
        AHardwareBuffer_release(buffer[i]);
    }
}

int main() {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    try {
        zr::link::TestDevice dev;
        Gpu &g = dev.g;
        const auto ahb = neuron_ahb::probe(
            g.physical, {g.vkEnumerateDeviceExtensionProperties,
                         entry<PFN_vkGetPhysicalDeviceImageFormatProperties2>(g, "vkGetPhysicalDeviceImageFormatProperties2"),
                         entry<PFN_vkGetPhysicalDeviceFormatProperties2>(g, "vkGetPhysicalDeviceFormatProperties2"),
                         entry<PFN_vkGetAndroidHardwareBufferPropertiesANDROID>(g, "vkGetAndroidHardwareBufferPropertiesANDROID")});
        printf("driver=%s %s\nDMA-BUF extensions: %s\nAndroid buffers: %s, features=0x%x\n", dev.driver.driverName,
               dev.driver.driverInfo, dev.dmabuf ? "listed" : "missing", ahb.ok() ? "available" : ahb.refusal, ahb.features);
        check(ahb.ok(), "Android planes are not importable here");
        size(g, 1280, 720);
        size(g, 1920, 1080);
    } catch (const std::exception &e) {
        printf("FAIL: %s\n", e.what());
        ++failures;
    }
    puts(failures ? "FAILED" : "PASS Android planes on this driver");
    fflush(nullptr);
    _exit(failures ? 1 : 0);  // keep the driver mapped, skip its exit handlers
}
