// reallyzero_replay CLIP.rgba FIRST N GAP HEIGHT MULT LOOPS [OUT.rgba]: what one pair costs the GPU generator (ReallyZero) by GPU timestamps.
// The clip is 1280x720 RGBA. Every pair is recorded as DroidDeck does it: the phases one after another in one command buffer, then the
// copy of the newer picture to the history. Before it a second generator runs the same pair LOOPS-1 times so that the
// clock is up; the measured one sees each pair once and in order, and so may reuse what it prepared for the pair before.
#include "zerofg/zerofg.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define OK(x)                                                      \
    do {                                                           \
        VkResult r_ = (x);                                         \
        if (r_ != VK_SUCCESS) {                                    \
            std::fprintf(stderr, "vk %d line %d\n", r_, __LINE__); \
            return 1;                                              \
        }                                                          \
    } while (0)
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL gipa(VkInstance i, const char* n) { return vkGetInstanceProcAddr(i, n); }
int main(int c, char** v) {
    if (c < 8) return 2;
    const int first = atoi(v[2]), n = atoi(v[3]), gap = atoi(v[4]), H = atoi(v[5]), W = H * 16 / 9, mult = atoi(v[6]),
              loops = std::max(1, atoi(v[7])), phases = mult - 1;
    constexpr int w = 1280, h = 720;
    constexpr size_t raw = size_t(w) * h * 4;
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ii.pApplicationInfo = &app;
    VkInstance inst;
    OK(vkCreateInstance(&ii, nullptr, &inst));
    uint32_t k = 1;
    VkPhysicalDevice pd;
    VkResult er = vkEnumeratePhysicalDevices(inst, &k, &pd);
    if (er < 0 || !k) return 1;
    VkPhysicalDeviceVulkan13Properties v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES};
    VkPhysicalDeviceSubgroupProperties sg{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES, &v13};
    VkPhysicalDeviceProperties2 pr{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &sg};
    vkGetPhysicalDeviceProperties2(pd, &pr);
    VkPhysicalDeviceVulkan13Features h13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceFeatures2 have{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &h13};
    vkGetPhysicalDeviceFeatures2(pd, &have);
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    f13.synchronization2 = h13.synchronization2;
    f13.maintenance4 = h13.maintenance4;
    f13.subgroupSizeControl = h13.subgroupSizeControl;
    f13.computeFullSubgroups = h13.computeFullSubgroups;
    VkPhysicalDeviceFeatures f{};
    f.shaderStorageImageExtendedFormats = have.features.shaderStorageImageExtendedFormats;
    float one = 1;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueCount = 1;
    qi.pQueuePriorities = &one;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &f13};
    di.queueCreateInfoCount = 1;
    di.pQueueCreateInfos = &qi;
    di.pEnabledFeatures = &f;
    VkDevice d;
    OK(vkCreateDevice(pd, &di, nullptr, &d));
    VkQueue q;
    vkGetDeviceQueue(d, 0, 0, &q);
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    auto mem = [&](VkMemoryRequirements r, VkMemoryPropertyFlags want) {
        VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        a.allocationSize = r.size;
        while (a.memoryTypeIndex < mp.memoryTypeCount &&
               (!(r.memoryTypeBits >> a.memoryTypeIndex & 1) || (mp.memoryTypes[a.memoryTypeIndex].propertyFlags & want) != want))
            a.memoryTypeIndex++;
        VkDeviceMemory m = VK_NULL_HANDLE;
        vkAllocateMemory(d, &a, nullptr, &m);
        return m;
    };
    auto buffer = [&](size_t s, VkBufferUsageFlags u, void** p) {
        VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        b.size = s;
        b.usage = u;
        VkBuffer x;
        vkCreateBuffer(d, &b, nullptr, &x);
        VkMemoryRequirements r;
        vkGetBufferMemoryRequirements(d, x, &r);
        auto m = mem(r, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        vkBindBufferMemory(d, x, m, 0);
        vkMapMemory(d, m, 0, VK_WHOLE_SIZE, 0, p);
        return x;
    };
    void *up, *down;
    VkBuffer ub = buffer(raw, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &up),
             db = buffer(size_t(W) * H * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &down);
    const VkFormat fmt = VK_FORMAT_R8G8B8A8_UNORM;
    auto image = [&](int iw, int ih) {
        zerofg::Image im{};
        im.format = fmt;
        im.width = iw;
        im.height = ih;
        im.layout = VK_IMAGE_LAYOUT_GENERAL;
        im.usage =
            VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        VkImageCreateInfo i{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        i.imageType = VK_IMAGE_TYPE_2D;
        i.format = fmt;
        i.extent = {uint32_t(iw), uint32_t(ih), 1};
        i.mipLevels = i.arrayLayers = 1;
        i.samples = VK_SAMPLE_COUNT_1_BIT;
        i.usage = im.usage;
        vkCreateImage(d, &i, nullptr, &im.image);
        VkMemoryRequirements r;
        vkGetImageMemoryRequirements(d, im.image, &r);
        vkBindImageMemory(d, im.image, mem(r, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT), 0);
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = im.image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = fmt;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCreateImageView(d, &vi, nullptr, &im.view);
        return im;
    };
    zerofg::Image small = image(w, h), cur = image(W, H), prev = image(W, H), out[3];
    for (int i = 0; i < phases; i++) out[i] = image(W, H);
    zerofg::CreateInfo info{};
    info.vulkan = {inst, pd, d, gipa};
    info.frame_context_count = 5;  // N + 1 for x4, matching DroidDeck.
    info.mode = zerofg::Mode::kReallyZero;  // as DroidDeck: ZeroFG 1.3.0 holds a second engine and takes that one unless told
    auto& cap = info.capabilities;
    cap.effective_api_version = std::min<uint32_t>(pr.properties.apiVersion, VK_API_VERSION_1_3);
    cap.synchronization2_enabled = f13.synchronization2;
    cap.shader_storage_image_extended_formats_enabled = f.shaderStorageImageExtendedFormats;
    cap.subgroup_size = sg.subgroupSize;
    cap.subgroup_supported_stages = sg.supportedStages;
    cap.subgroup_supported_operations = sg.supportedOperations;
    cap.subgroup_min_size = v13.minSubgroupSize;
    cap.subgroup_max_size = v13.maxSubgroupSize;
    auto fg = zerofg::Interpolator::Create(info), heat = zerofg::Interpolator::Create(info);
    if (!fg || !heat || fg->Resize(W, H, fmt, fmt) != zerofg::Status::kSuccess ||
        heat->Resize(W, H, fmt, fmt) != zerofg::Status::kSuccess) {
        std::fprintf(stderr, "no generator\n");
        return 1;
    }
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool pool;
    OK(vkCreateCommandPool(d, &pi, nullptr, &pool));
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = pool;
    ai.commandBufferCount = 1;
    VkCommandBuffer cb;
    OK(vkAllocateCommandBuffers(d, &ai, &cb));
    VkQueryPoolCreateInfo qp{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qp.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qp.queryCount = 8;
    VkQueryPool ts;
    OK(vkCreateQueryPool(d, &qp, nullptr, &ts));
    auto begin = [&] {
        VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        b.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cb, &b);
    };
    auto wall = [&] {
        VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        b.srcAccessMask = b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
    };
    auto go = [&] {
        vkEndCommandBuffer(cb);
        VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        s.commandBufferCount = 1;
        s.pCommandBuffers = &cb;
        VkResult r = vkQueueSubmit(q, 1, &s, VK_NULL_HANDLE);
        return r ? r : vkQueueWaitIdle(q);
    };
    begin();
    for (auto* im : {&small, &cur, &prev, &out[0], &out[1], &out[2]})
        if (im->image) {
            VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            b.image = im->image;
            b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1,
                                 &b);
        }
    OK(go());
    FILE* in = fopen(v[1], "rb");
    if (!in) return 3;
    FILE* o = c > 8 ? fopen(v[8], "wb") : nullptr;
    auto load = [&](int i, zerofg::Image& to) {
        if (fseeko(in, off_t(first + i) * raw, SEEK_SET) || fread(up, 1, raw, in) != raw) return false;
        begin();
        wall();
        VkBufferImageCopy bc{};
        bc.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        bc.imageExtent = {w, h, 1};
        vkCmdCopyBufferToImage(cb, ub, small.image, VK_IMAGE_LAYOUT_GENERAL, 1, &bc);
        wall();
        VkImageBlit b{};
        b.srcSubresource = b.dstSubresource = bc.imageSubresource;
        b.srcOffsets[1] = {w, h, 1};
        b.dstOffsets[1] = {W, H, 1};
        vkCmdBlitImage(cb, small.image, VK_IMAGE_LAYOUT_GENERAL, to.image, VK_IMAGE_LAYOUT_GENERAL, 1, &b, VK_FILTER_LINEAR);
        wall();
        return go() == VK_SUCCESS;
    };
    auto copy = [&](zerofg::Image& a, zerofg::Image& b) {
        VkImageCopy ic{};
        ic.srcSubresource = ic.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        ic.extent = {uint32_t(W), uint32_t(H), 1};
        vkCmdCopyImage(cb, a.image, VK_IMAGE_LAYOUT_GENERAL, b.image, VK_IMAGE_LAYOUT_GENERAL, 1, &ic);
    };
    if (!load(0, prev)) return 3;
    std::vector<double> all, stage[5];
    uint64_t seq = 1;
    const double tick = pr.properties.limits.timestampPeriod * 1e-6;
    for (int i = gap; i < n; i += gap) {
        if (!load(i, cur)) return 3;
        double got[5]{};
        for (int l = 0; l < loops; l++) {
            const bool real = l + 1 == loops;
            auto& g = real ? fg : heat;
            prev.sequence = real ? seq : 1000000 + 2 * l;
            cur.sequence = prev.sequence + 1;
            seq += real;
            begin();
            wall();
            vkCmdResetQueryPool(cb, ts, 0, 8);
            vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, ts, 0);
            for (int p = 0; p < phases; p++) {
                if (g->Interpolate(cb, p, prev, cur, float(p + 1) / mult, out[p]) != zerofg::Status::kSuccess) {
                    std::fprintf(stderr, "interpolate\n");
                    return 1;
                }
                wall();
                vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, ts, p + 1);
            }
            if (l + 1 == loops) copy(cur, prev);
            wall();
            vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, ts, phases + 1);
            OK(go());
            uint64_t t[8];
            OK(vkGetQueryPoolResults(d, ts, 0, phases + 2, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
            for (int p = 0; p <= phases; p++) got[p] = double(t[p + 1] - t[p]) * tick;
            got[4] = double(t[phases + 1] - t[0]) * tick;
        }
        all.push_back(got[4]);
        for (int p = 0; p <= phases; p++) stage[p].push_back(got[p]);
        if (o)
            for (int p = 0; p < phases; p++) {
                begin();
                wall();
                VkBufferImageCopy bc{};
                bc.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                bc.imageExtent = {uint32_t(W), uint32_t(H), 1};
                vkCmdCopyImageToBuffer(cb, out[p].image, VK_IMAGE_LAYOUT_GENERAL, db, 1, &bc);
                wall();
                OK(go());
                fwrite(down, 1, size_t(W) * H * 4, o);
            }
    }
    auto mid = [](std::vector<double> x) {
        std::sort(x.begin(), x.end());
        return x[x.size() / 2];
    };
    printf("gpufg %dx%d x%d %zu pairs: median %.3f max %.3f ms | phases", W, H, mult, all.size(), mid(all),
           *std::max_element(all.begin(), all.end()));
    for (int p = 0; p < phases; p++) printf(" %.3f", mid(stage[p]));
    printf(" copy %.3f | %s\n", mid(stage[phases]), pr.properties.deviceName);
    if (o) fclose(o);
    vkDeviceWaitIdle(d);
    fg.reset();
    heat.reset();
    return 0;
}
