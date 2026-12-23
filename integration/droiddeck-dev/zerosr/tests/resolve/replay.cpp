// Offline two-pipeline comparison of DroidDeck's half-resolution motion map,
// camera gate and full-resolution fragment resolve. See compare.py for the wire format.
#ifdef RESOLVE_TURNIP
#define VK_NO_PROTOTYPES
extern "C" {
#include "vk_loader.h"
}
// Use the same driver selection and dispatch table as the DD compositor.
#define X(n) static auto &vk##n = g_vk.n;
VK_GLOBAL_FUNCS(X)
VK_INSTANCE_FUNCS(X)
VK_DEVICE_FUNCS(X)
#undef X
#define QUERY_FUNCS(X) X(CreateQueryPool) X(DestroyQueryPool) X(CmdResetQueryPool) \
    X(CmdWriteTimestamp) X(GetQueryPoolResults) X(ResetCommandPool)
#define X(n) static PFN_vk##n vk##n;
QUERY_FUNCS(X)
#undef X
#else
#include <vulkan/vulkan.h>
#endif
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

using u32 = uint32_t;
using u64 = uint64_t;
static void check(bool pass, const char *reason) {
    if (!pass) throw std::runtime_error(reason);
}
#define VK(call) do { auto r = call; if (r != VK_SUCCESS) throw std::runtime_error( \
    std::string(#call) + " returned " + std::to_string(r)); } while (0)

static void receive(void *dst, size_t n) {
    check(fread(dst, 1, n, stdin) == n, "truncated request");
}
static void send(const void *src, size_t n) {
    check(fwrite(src, 1, n, stdout) == n, "truncated reply");
}
static constexpr VkImageSubresourceRange full = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
static constexpr VkShaderStageFlags both = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
static constexpr u32 maxRounds = 128;
struct Image {
    VkImage img{};
    VkDeviceMemory mem{};
    VkImageView view{};
    VkFramebuffer fb{};
    VkBufferImageCopy copy{};
    u32 width{}, height{};
};
struct Pass {
    VkDescriptorSetLayout setLayout{};
    VkDescriptorSet set{}, other{}, seed{};
    VkPipelineLayout layout{};
    VkPipeline pipelines[2]{};
    Image *dest{};
    u32 bytes{};
};

struct Comparison {
    VkInstance instance{};
    VkPhysicalDevice gpu{};
    VkDevice dev{};
    VkQueue queue{};
    VkCommandPool pool{};
    VkCommandBuffer cmd{};
    VkQueryPool times{};
    VkPhysicalDeviceMemoryProperties memory{};
    VkBuffer staging{};
    VkDeviceMemory bufferMem{};
    VkRenderPass rp{}, mrt{};
    Image prior[2]{};
    VkFramebuffer fb2[2]{};
    u32 active = 0;
    bool rolling = false, live = false;
    VkDescriptorPool descriptors{};
    VkSampler sampler{};
    VkFormat fmt{};
    unsigned char *data{};
    size_t uploadBytes = 0, outputBytes = 0;
    float ns{};
    u64 mask{};
    Image history[8], residual, motion, camera, output;
    Pass passes[3]{};

    void init(u32 index, u32 w, u32 h, u32 ow, u32 oh, VkFormat format) {
        fmt = format;
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "ZeroSR resolve test";
#ifdef RESOLVE_TURNIP
        app.apiVersion = VK_API_VERSION_1_2;
#else
        app.apiVersion = VK_API_VERSION_1_1;
#endif
        VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ci.pApplicationInfo = &app;
        VK(vkCreateInstance(&ci, nullptr, &instance));
#ifdef RESOLVE_TURNIP
        vk_loader_load_instance(instance);
#endif
        u32 count = 0;
        VK(vkEnumeratePhysicalDevices(instance, &count, nullptr));
        check(index < count, "GPU index out of range");
        std::vector<VkPhysicalDevice> gpus(count);
        VK(vkEnumeratePhysicalDevices(instance, &count, gpus.data()));
        gpu = gpus[index];
#ifdef RESOLVE_TURNIP
        VkPhysicalDeviceDriverProperties driverInfo{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
        VkPhysicalDeviceProperties2 props2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        props2.pNext = &driverInfo;
        vkGetPhysicalDeviceProperties2(gpu, &props2);
        fprintf(stderr, "driver=%d name=%s info=%s\n", driverInfo.driverID, driverInfo.driverName, driverInfo.driverInfo);
        check(driverInfo.driverID == VK_DRIVER_ID_MESA_TURNIP, "custom Turnip driver was not loaded");
#endif
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(gpu, &props);
        vkGetPhysicalDeviceMemoryProperties(gpu, &memory);
        ns = props.limits.timestampPeriod;
        fprintf(stderr, "%s (driver 0x%x, timestamp %.3f ns)\n", props.deviceName, props.driverVersion, ns);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, nullptr);
        std::vector<VkQueueFamilyProperties> families(count);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, families.data());
        u32 family = 0;
        while (family < count && (!(families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT) ||
                                  !families[family].timestampValidBits)) ++family;
        check(family < count, "no graphics queue with timestamps");
        mask = UINT64_MAX >> (64 - families[family].timestampValidBits);
        float priority = 1.0f;
        VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qi.queueFamilyIndex = family; qi.queueCount = 1; qi.pQueuePriorities = &priority;
        VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        di.queueCreateInfoCount = 1; di.pQueueCreateInfos = &qi;
        VK(vkCreateDevice(gpu, &di, nullptr, &dev));
#ifdef RESOLVE_TURNIP
        vk_loader_load_device(dev);
#define X(n) vk##n = reinterpret_cast<PFN_vk##n>(vkGetDeviceProcAddr(dev, "vk" #n)); \
    check(vk##n, "missing query function vk" #n);
        QUERY_FUNCS(X)
#undef X
#endif
        vkGetDeviceQueue(dev, family, 0, &queue);
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.queueFamilyIndex = family;
        VK(vkCreateCommandPool(dev, &pi, nullptr, &pool));
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = pool; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = 1;
        VK(vkAllocateCommandBuffers(dev, &ai, &cmd));
        VkQueryPoolCreateInfo qci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qci.queryCount = 4 * maxRounds; qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
        VK(vkCreateQueryPool(dev, &qci, nullptr, &times));
        VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 40};
        VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dpi.poolSizeCount = 1; dpi.pPoolSizes = &size; dpi.maxSets = 5;
        VK(vkCreateDescriptorPool(dev, &dpi, nullptr, &descriptors));
        VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        si.magFilter = si.minFilter = VK_FILTER_LINEAR;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        VK(vkCreateSampler(dev, &si, nullptr, &sampler));

        VkAttachmentDescription att{};
        att.format = fmt;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        att.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sp{};
        sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sp.colorAttachmentCount = 1; sp.pColorAttachments = &ref;
        const VkSubpassDependency deps[] = {
            {VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
             VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_MEMORY_WRITE_BIT,
             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0},
            {0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT, 0}
        };
        VkRenderPassCreateInfo ri{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        ri.attachmentCount = 1; ri.pAttachments = &att;
        ri.subpassCount = 1; ri.pSubpasses = &sp;
        ri.dependencyCount = 2; ri.pDependencies = deps;
        VK(vkCreateRenderPass(dev, &ri, nullptr, &rp));
        if (rolling) {
            VkAttachmentDescription twin[] = {att, att};
            VkAttachmentReference refs[] = {ref, {1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}};
            sp.colorAttachmentCount = 2; sp.pColorAttachments = refs;
            ri.attachmentCount = 2; ri.pAttachments = twin;
            VK(vkCreateRenderPass(dev, &ri, nullptr, &mrt));
        }
        const u32 bpp = fmt == VK_FORMAT_R16G16B16A16_SFLOAT ? 8 : 4;
        for (Image &i : history) {
            image(i, w, h, fmt, false, uploadBytes);
            uploadBytes += size_t(w) * h * bpp;
        }
        image(residual, ow, oh, VK_FORMAT_R8_UNORM, false, uploadBytes);
        uploadBytes += size_t(ow) * oh;
        size_t start = (uploadBytes + 7) & ~size_t(7);
        image(motion, (w+1)/2, (h+1)/2, fmt, true, start);
        if (rolling) {
            for (int k = 0; k < 2; ++k) {
                image(prior[k], motion.width, motion.height, fmt, true, 0);
                VkImageView views[] = {motion.view, prior[k].view};
                VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
                fi.renderPass = mrt; fi.attachmentCount = 2; fi.pAttachments = views;
                fi.width = motion.width; fi.height = motion.height; fi.layers = 1;
                VK(vkCreateFramebuffer(dev, &fi, nullptr, &fb2[k]));
            }
        }
        image(camera, 1, 1, fmt, true, start + size_t(motion.width) * motion.height * bpp);
        image(output, ow, oh, fmt, true, camera.copy.bufferOffset + bpp);
        outputBytes = size_t(output.copy.bufferOffset - start) + size_t(ow) * oh * bpp;
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size = start + 2 * outputBytes;
        bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VK(vkCreateBuffer(dev, &bi, nullptr, &staging));
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(dev, staging, &req);
        // The same buffer carries uploads and readback. Prefer cached host reads where supported.
        VkMemoryPropertyFlags flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        const auto cached = flags | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        for (u32 i = 0; i < memory.memoryTypeCount; ++i)
            if ((req.memoryTypeBits & (1u << i)) && (memory.memoryTypes[i].propertyFlags & cached) == cached)
                flags = cached;
        bufferMem = allocate(req, flags);
        VK(vkBindBufferMemory(dev, staging, bufferMem, 0));
        void *ptr;
        VK(vkMapMemory(dev, bufferMem, 0, VK_WHOLE_SIZE, 0, &ptr));
        data = static_cast<unsigned char *>(ptr);
    }

    VkDeviceMemory allocate(VkMemoryRequirements req, VkMemoryPropertyFlags wanted) {
        VkMemoryAllocateInfo mi{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        mi.allocationSize = req.size;
        for (u32 i = 0; i < memory.memoryTypeCount; i++) {
            if ((req.memoryTypeBits & (1u << i)) && (memory.memoryTypes[i].propertyFlags & wanted) == wanted) {
                mi.memoryTypeIndex = i;
                VkDeviceMemory mem;
                VK(vkAllocateMemory(dev, &mi, nullptr, &mem));
                return mem;
            }
        }
        throw std::runtime_error("no compatible memory type");
    }

    void image(Image &i, u32 w, u32 h, VkFormat format, bool dest, size_t offset) {
        i.width = w; i.height = h;
        i.copy.imageExtent = {w, h, 1};
        i.copy.bufferOffset = offset;
        i.copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = VK_IMAGE_TYPE_2D;
        ci.extent = i.copy.imageExtent;
        ci.format = format;
        ci.mipLevels = ci.arrayLayers = 1;
        ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | (dest
            ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
            : VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        VK(vkCreateImage(dev, &ci, nullptr, &i.img));
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(dev, i.img, &req);
        i.mem = allocate(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        VK(vkBindImageMemory(dev, i.img, i.mem, 0));
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = i.img; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = format; vi.subresourceRange = full;
        VK(vkCreateImageView(dev, &vi, nullptr, &i.view));
        if (dest) {
            VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            fi.renderPass = rp; fi.attachmentCount = 1; fi.pAttachments = &i.view;
            fi.width = w; fi.height = h; fi.layers = 1;
            VK(vkCreateFramebuffer(dev, &fi, nullptr, &i.fb));
        }
    }

    VkShaderModule module(const std::string &path) {
        std::ifstream f(path, std::ios::binary | std::ios::ate);
        check(f.good(), ("missing " + path).c_str());
        auto bytes = f.tellg();
        check(bytes > 0 && bytes < 1<<20 && bytes % 4 == 0, "invalid shader size");
        std::vector<u32> words(size_t(bytes) / 4);
        f.seekg(0);
        f.read(reinterpret_cast<char *>(words.data()), bytes);
        check(f.good(), "truncated shader");
        VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        ci.codeSize = size_t(bytes); ci.pCode = words.data();
        VkShaderModule result;
        VK(vkCreateShaderModule(dev, &ci, nullptr, &result));
        return result;
    }

    void configure(const char **roots) {
        pass(passes[0], motion, 32, "jitter_motion", roots, {
            &history[0], &history[1], &history[2], &history[3],
            &history[4], &history[5], &history[6], &history[7]});
        pass(passes[1], camera, 32, "jitter_cam", roots, {&motion});
        pass(passes[2], output, 112, "jitter_sr", roots, {
            &history[0], &history[1], &history[2], &history[3], &residual, &motion, &camera});
    }

    void pass(Pass &p, Image &dest, u32 size, const char *frag, const char **roots,
              std::initializer_list<Image *> inputs) {
        p.dest = &dest; p.bytes = size;
        VkDescriptorSetLayoutBinding bindings[9]{};
        VkDescriptorImageInfo images[9]{};
        u32 count = 0;
        for (Image *src : inputs) {
            bindings[count] = {count, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT};
            images[count] = {sampler, src->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            count++;
        }
        const bool pairPass = rolling && &dest == &motion;
        if (pairPass) {
            bindings[count] = {count, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT};
            images[count++] = {sampler, prior[0].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        }
        VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        li.bindingCount = count; li.pBindings = bindings;
        VK(vkCreateDescriptorSetLayout(dev, &li, nullptr, &p.setLayout));
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = descriptors; ai.descriptorSetCount = 1; ai.pSetLayouts = &p.setLayout;
        VK(vkAllocateDescriptorSets(dev, &ai, &p.set));
        VkWriteDescriptorSet wr{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        wr.dstSet = p.set; wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        wr.descriptorCount = count; wr.pImageInfo = images;
        vkUpdateDescriptorSets(dev, 1, &wr, 0, nullptr);
        if (pairPass) {
            images[8].imageView = prior[1].view;
            VK(vkAllocateDescriptorSets(dev, &ai, &p.other));
            wr.dstSet = p.other;
            vkUpdateDescriptorSets(dev, 1, &wr, 0, nullptr);
            // One-time standalone timing prefill. Build d1,d2,d3 by
            // rendering the preceding history to bank 0 without timing it.
            for (int i = 0; i < 7; ++i) images[i].imageView = history[i+1].view;
            VK(vkAllocateDescriptorSets(dev, &ai, &p.seed));
            wr.dstSet = p.seed;
            vkUpdateDescriptorSets(dev, 1, &wr, 0, nullptr);
        }
        VkPushConstantRange range{both, 0, size};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 1; pl.pSetLayouts = &p.setLayout;
        pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &range;
        VK(vkCreatePipelineLayout(dev, &pl, nullptr, &p.layout));
        VkPipelineVertexInputStateCreateInfo vertices{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        VkViewport vp{0, 0, float(dest.width), float(dest.height), 0, 1};
        VkRect2D sc{{0, 0}, {dest.width, dest.height}};
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount = viewport.scissorCount = 1;
        viewport.pViewports = &vp; viewport.pScissors = &sc;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.lineWidth = 1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState write{};
        write.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                               VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        VkPipelineColorBlendAttachmentState masks[] = {write,write};
        blend.pAttachments = masks;
        for (int k = 0; k < 2; k++) {
            std::string path = std::string(roots[k]) + "/";
            auto vert = module(path + "quad.vert.spv");
            const bool useRoll = pairPass && k == 1;
            auto fs = module(path + (useRoll ? "jitter_rolling" : frag) + ".frag.spv");
            VkPipelineShaderStageCreateInfo stages[] = {
                {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vert, "main"},
                {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main"}};
            VkGraphicsPipelineCreateInfo gi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            gi.stageCount = 2; gi.pStages = stages;
            gi.pVertexInputState = &vertices; gi.pInputAssemblyState = &ia;
            gi.pViewportState = &viewport; gi.pRasterizationState = &rs;
            gi.pMultisampleState = &ms; gi.pColorBlendState = &blend;
            blend.attachmentCount = useRoll ? 2 : 1;
            gi.layout = p.layout; gi.renderPass = useRoll ? mrt : rp;
            auto rc = vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gi, nullptr, &p.pipelines[k]);
            vkDestroyShaderModule(dev, fs, nullptr);
            vkDestroyShaderModule(dev, vert, nullptr);
            check(rc == VK_SUCCESS, "graphics pipeline creation failed");
        }
    }

    void barrier(Image &i, VkImageLayout old, VkImageLayout next,
                 VkAccessFlags from, VkAccessFlags to,
                 VkPipelineStageFlags src, VkPipelineStageFlags dst) {
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.image = i.img; b.subresourceRange = full;
        b.oldLayout = old; b.newLayout = next;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.srcAccessMask = from; b.dstAccessMask = to;
        vkCmdPipelineBarrier(cmd, src, dst, 0, 0, nullptr, 0, nullptr, 1, &b);
    }
    void upload(Image &i) {
        barrier(i, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        vkCmdCopyBufferToImage(cmd, staging, i.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &i.copy);
        barrier(i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    }
    void download(Image &i, u32 k) {
        barrier(i, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT);
        auto region = i.copy;
        region.bufferOffset += outputBytes * k;
        vkCmdCopyImageToBuffer(cmd, i.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, staging, 1, &region);
    }

    void draw(Pass &p, u32 k, const float *pc, bool seed = false) {
        VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        const bool useRoll = rolling && p.dest == &motion && k == 1;
        const u32 bank = seed ? 1 : active;
        const VkDescriptorSet selected = seed ? p.seed : (useRoll && bank ? p.other : p.set);
        bi.renderPass = useRoll ? mrt : rp; bi.framebuffer = useRoll ? fb2[1-bank] : p.dest->fb;
        bi.renderArea.extent = {p.dest->width, p.dest->height};
        vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.pipelines[k]);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.layout, 0, 1, &selected, 0, nullptr);
        vkCmdPushConstants(cmd, p.layout, both, 0, p.bytes, pc);
        vkCmdDraw(cmd, 4, 1, 0, 0);
        vkCmdEndRenderPass(cmd);
    }

    bool step(bool report, int index) {
        u32 rounds = 0;
        const size_t n = fread(&rounds, 1, sizeof(rounds), stdin);
        if (!n && feof(stdin)) return false;
        check(n == sizeof(rounds), "truncated request header");
        bool repeat = (rounds & (1u << 31)) != 0;
        const bool link = (rounds & (1u << 30)) != 0;
        const bool cold = (rounds & (1u << 29)) != 0;
        rounds &= (1u << 29) - 1;
        check(rolling || (!link && !cold), "linked history requires --rolling");
        check(!link || live, "prior history was not initialized");
        check(!link || !cold, "cold request contradicts link");
        check(!repeat || index > 0, "first request must include data");
        check(rounds && rounds <= maxRounds, "round count out of range");
        float pc[28], gates[2];
        receive(pc, sizeof(pc)); receive(gates, sizeof(gates));
        if (!repeat) receive(data, uploadBytes);
        bool locked = pc[23] >= .5f;
        check(pc[4] == history[0].width && pc[5] == history[0].height &&
              pc[6] == output.width && pc[7] == output.height, "request dimensions mismatch");
        const float mpc[] = {-1, -1, 1, 1, pc[4], pc[5], cold ? 0.f : 1.f, 0};
        const float bootpc[] = {-1, -1, 1, 1, pc[4], pc[5], 0, 0};
        const float cpc[] = {-1, -1, 1, 1, float(motion.width), float(motion.height), gates[0], gates[1]};
        VK(vkResetCommandPool(dev, pool, 0));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VK(vkBeginCommandBuffer(cmd, &begin));
        vkCmdResetQueryPool(cmd, times, 0, rounds * 4);
        for (auto &i : history) upload(i);
        upload(residual);
        if (rolling && locked && !link) {
            active = 0;
            // Cold mode ignores the previous map, but the descriptor must be valid.
            auto &dummy = prior[cold ? 0 : 1];
            barrier(dummy, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    0, VK_ACCESS_SHADER_READ_BIT,
                    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
            if (!cold) draw(passes[0], 1, bootpc, true);
        }
        if (!locked) {
            // A spatial-only frame never samples motion or camera history.
            for (auto i : {&motion, &camera}) {
                barrier(*i, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        0, VK_ACCESS_SHADER_READ_BIT,
                        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
            }
            for (u32 k = 0; k < 2; k++)
                memset(data + motion.copy.bufferOffset + k * outputBytes, 0,
                       output.copy.bufferOffset - motion.copy.bufferOffset);
        }
        for (u32 turn = 0; turn < rounds * 2; turn++) {
            // ABBA. Include all three shader passes, no uploads or host readbacks.
            const u32 k = (turn ^ (turn / 2)) & 1;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                 VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 0, nullptr);
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, times, turn * 2);
            if (locked) {
                draw(passes[0], k, mpc);
                draw(passes[1], k, cpc);
            }
            draw(passes[2], k, pc);
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, times, turn * 2 + 1);
            if (turn >= 2 * rounds - 2) {
                if (locked) {
                    download(motion, k);
                    download(camera, k);
                }
                download(output, k);
            }
        }
        VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                             0, 1, &host, 0, nullptr, 0, nullptr);
        VK(vkEndCommandBuffer(cmd));
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1; si.pCommandBuffers = &cmd;
        VK(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE));
        VK(vkQueueWaitIdle(queue));
        u64 ticks[4 * maxRounds];
        VK(vkGetQueryPoolResults(dev, times, 0, rounds * 4, sizeof(ticks), ticks, sizeof(u64),
                                 VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
        double us[maxRounds][2];
        for (u32 turn = 0; turn < rounds * 2; turn++)
            us[turn / 2][(turn ^ (turn / 2)) & 1] =
                double((ticks[2 * turn + 1] - ticks[2 * turn]) & mask) * double(ns) / 1000.0;
        live = rolling && locked;
        if (live) active ^= 1;
        if (report) {
            auto a = data + output.copy.bufferOffset, b = a + outputBytes;
            u32 peak = 0, differences = 0;
            for (u32 i = 0; i < output.width * output.height * 4; i++) {
                u32 delta = u32(std::abs(int(a[i]) - int(b[i])));
                peak = std::max(peak, delta);
                if (delta) ++differences;
            }
            if (rolling) {
                auto m = data + motion.copy.bufferOffset;
                const size_t bytes = output.copy.bufferOffset - motion.copy.bufferOffset;
                check(memcmp(m, m + outputBytes, bytes) == 0, "intermediate motion mismatch");
            }
            auto cam = data + camera.copy.bufferOffset;
            printf("case=%d locked=%d side=%.0f gate=%d/%d differences=%u peak=%u\n",
                    index, int(locked), pc[24], cam[0], cam[outputBytes], differences, peak);
            printf("us=");
            for (u32 i = 0; i < rounds; i++) printf("%.3f,%.3f ", us[i][0], us[i][1]);
            printf("\n");
        } else {
            send(us, sizeof(us[0]) * rounds);
            send(data + motion.copy.bufferOffset, 2 * outputBytes);
        }
        check(fflush(stdout) == 0, "cannot flush response");
        return true;
    }

    void release(Image &i) {
        vkDestroyFramebuffer(dev, i.fb, nullptr);
        vkDestroyImageView(dev, i.view, nullptr);
        vkDestroyImage(dev, i.img, nullptr);
        vkFreeMemory(dev, i.mem, nullptr);
    }
    ~Comparison() {
        if (dev) {
            vkDeviceWaitIdle(dev);
            vkDestroyCommandPool(dev, pool, nullptr);
            vkDestroyDescriptorPool(dev, descriptors, nullptr);
            for (Pass &p : passes) {
                for (auto pipeline : p.pipelines) vkDestroyPipeline(dev, pipeline, nullptr);
                vkDestroyPipelineLayout(dev, p.layout, nullptr);
                vkDestroyDescriptorSetLayout(dev, p.setLayout, nullptr);
            }
            if (rolling) {
                for (auto f : fb2) vkDestroyFramebuffer(dev, f, nullptr);
                for (auto &i : prior) release(i);
                vkDestroyRenderPass(dev, mrt, nullptr);
            }
            for (Image &i : history) release(i);
            release(residual); release(motion); release(camera); release(output);
            vkDestroySampler(dev, sampler, nullptr);
            vkDestroyRenderPass(dev, rp, nullptr);
            vkDestroyQueryPool(dev, times, nullptr);
            if (data) vkUnmapMemory(dev, bufferMem);
            vkDestroyBuffer(dev, staging, nullptr);
            vkFreeMemory(dev, bufferMem, nullptr);
            vkDestroyDevice(dev, nullptr);
        }
        if (instance) vkDestroyInstance(instance, nullptr);
#ifdef RESOLVE_TURNIP
        vk_loader_close();
#endif
    }
};

int main(int argc, const char **argv) try {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
#ifdef RESOLVE_TURNIP
    check(argc >= 3 && std::string(argv[1]) == "--turnip", "supply --turnip /absolute/driver/path/");
    std::string driver(argv[2]);
    check(!driver.empty() && driver.front() == '/' && driver.back() == '/', "expected absolute driver directory");
    check(vk_loader_open(driver.c_str(), "libvulkan_freedreno.so", driver.c_str()) == 0, "cannot open Vulkan loader");
    argv += 2; argc -= 2;
#endif
    bool report = argc >= 2 && std::string(argv[1]) == "--report";
    if (report) { ++argv; --argc; }
    bool rolling = argc >= 2 && std::string(argv[1]) == "--rolling";
    if (rolling) { ++argv; --argc; }
    check(argc == 9, "usage: replay [--report] [--rolling] GPU W H OW OH FORMAT DIR_A DIR_B");
    auto dim = [&](int i) {
        int v = std::stoi(argv[i]);
        check(v > 0 && v <= 4096, "size outside 1..4096");
        return u32(v);
    };
    std::string fmt(argv[6]);
    VkFormat format = fmt == "rgba" ? VK_FORMAT_R8G8B8A8_UNORM :
                      fmt == "bgra" ? VK_FORMAT_B8G8R8A8_UNORM :
                      fmt == "rgb10" ? VK_FORMAT_A2B10G10R10_UNORM_PACK32 :
                      fmt == "half" ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_UNDEFINED;
    check(format != VK_FORMAT_UNDEFINED, "unsupported color format");
    check(!report || format == VK_FORMAT_R8G8B8A8_UNORM, "report mode expects RGBA8");
    Comparison demo;
    demo.rolling = rolling;
    demo.init(u32(std::stoi(argv[1])), dim(2), dim(3), dim(4), dim(5), format);
    demo.configure(argv + 7);
    int index = 0;
    while (demo.step(report, index)) ++index;
    check(index > 0, "empty request stream");
    if (report) printf("completed=%d\n", index);
    return 0;
} catch (const std::exception &e) {
    fprintf(stderr, "resolve test: %s\n", e.what());
    return 1;
}
