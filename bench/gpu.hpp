#pragma once
// One compute queue and one in-flight command buffer. All tests use the
// same Vulkan device, timestamp clock, descriptor slots and output format.
#include "bridge.h"
#define VK_NO_PROTOTYPES
#include "probe.h"
#ifdef __ANDROID__
#include <vulkan/vulkan_android.h>
#endif
#include <zerofg/zerofg.h>
#include <unistd.h>
#include <cstdio>
#include <vector>
#include "dispatch.hpp"

inline void vkcheck(VkResult result, const char* what) {
    if (result != VK_SUCCESS)
        throw std::runtime_error(std::string(what) + " returned " + std::to_string(result));
}
#define VK(call) vkcheck(call, #call)

struct Buffer {
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    uint8_t* data{};
};

struct Gpu : Dispatch {
    VkInstance instance{};
    VkPhysicalDevice physical{};
    VkDevice device{};
    VkQueue queue{};
    uint32_t family{};
    VkCommandPool pool{};
    VkCommandBuffer cmd{};
    VkQueryPool queries{};
    VkFence fence{};
    double usPerTick{};
    uint64_t mask{};
    std::vector<Buffer> buffers;
    std::vector<zerofg::Image> images;
    std::vector<VkDeviceMemory> imageMemory;
    bool owns_device=true;
    bool display_timing=false;

    static constexpr auto format = VK_FORMAT_R8G8B8A8_UNORM;
    static constexpr auto dma = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
    static constexpr VkBufferUsageFlags usage =
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;

    void allocateCommands() {
        VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pc.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pc.queueFamilyIndex = family;
        VK(vkCreateCommandPool(device, &pc, nullptr, &pool));
        VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ca.commandPool = pool;
        ca.commandBufferCount = 1;
        VK(vkAllocateCommandBuffers(device, &ca, &cmd));
        VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VK(vkCreateFence(device, &fc, nullptr, &fence));
    }

    // The host owns queue synchronization, device and instance lifetime.
    // Bind through the supplied loader even if a system Vulkan library exists.
    void borrow(PFN_vkGetInstanceProcAddr entry, VkInstance in, VkPhysicalDevice phys,
                VkDevice dev, uint32_t index, VkQueue q) {
        check(!instance && entry && in && phys && dev && q, "borrowed device");
        owns_device=false;
        vkGetInstanceProcAddr=entry;
        instance=in;physical=phys;device=dev;family=index;queue=q;
        bindInstance(instance);
        bindDevice(device);
        allocateCommands();
    }

    zerofg::CreateInfo initialize(DriverLoader custom, bool external, bool ahb = false, uint32_t timestamps = 6,
                                  bool modifiers = false, bool presenter = false) {
        openLoader(custom);
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.apiVersion = VK_API_VERSION_1_3;
        VkInstanceCreateInfo inst{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        inst.pApplicationInfo = &app;
#ifdef VK_USE_PLATFORM_ANDROID_KHR
        const char* surface[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_ANDROID_SURFACE_EXTENSION_NAME};
        if (presenter) {
            check(external && modifiers && !ahb, "presenter requires modifier imports");
            inst.enabledExtensionCount = 2;
            inst.ppEnabledExtensionNames = surface;
        }
#endif
        VK(vkCreateInstance(&inst, nullptr, &instance));
        bindInstance(instance);
        uint32_t count = 0;
        VK(vkEnumeratePhysicalDevices(instance, &count, nullptr));
        check(count > 0, "no Vulkan device");
        std::vector<VkPhysicalDevice> devices(count);
        VK(vkEnumeratePhysicalDevices(instance, &count, devices.data()));
        physical = devices.front();

        VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
        VkPhysicalDeviceVulkan13Properties v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES, &driver};
        VkPhysicalDeviceSubgroupProperties sg{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES, &v13};
        VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &sg};
        vkGetPhysicalDeviceProperties2(physical, &props);
        verifyDriver(driver);
        const auto& p = props.properties;
        fprintf(stderr, "device=%s driver=%u subgroup=%u min=%u\n",
                p.deviceName, p.driverVersion, sg.subgroupSize, v13.minSubgroupSize);
        check(p.apiVersion >= VK_API_VERSION_1_3, "need Vulkan 1.3");
        usPerTick = p.limits.timestampPeriod / 1000.;
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, nullptr);
        std::vector<VkQueueFamilyProperties> families(count);
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, families.data());
        for (; family < count; ++family) {
            auto& f = families[family];
            if ((f.queueFlags & VK_QUEUE_COMPUTE_BIT) && f.timestampValidBits &&
                (!presenter || (f.queueFlags & VK_QUEUE_GRAPHICS_BIT))) break;
        }
        check(family < count, "no compute queue with timestamps");
        mask = UINT64_MAX >> (64 - families[family].timestampValidBits);
        float priority = 1;
        VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        q.queueFamilyIndex = family;
        q.queueCount = 1;
        q.pQueuePriorities = &priority;
        VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        f13.synchronization2 = f13.maintenance4 = VK_TRUE;
        VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        if (presenter) {
            f12.timelineSemaphore = VK_TRUE;
            f13.pNext = &f12;
        }
        VkPhysicalDeviceFeatures features{};
        vkGetPhysicalDeviceFeatures(physical, &features);
        check(features.shaderStorageImageExtendedFormats, "extended storage formats required");
        VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &f13};
        dc.queueCreateInfoCount = 1;
        dc.pQueueCreateInfos = &q;
        dc.pEnabledFeatures = &features;
        const char* ext[] = {VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,
                             VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME,
                             VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME,
                             VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME,
                             VK_KHR_SWAPCHAIN_EXTENSION_NAME, VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME,
                             "VK_ANDROID_external_memory_android_hardware_buffer",
                             VK_GOOGLE_DISPLAY_TIMING_EXTENSION_NAME};
        VK(vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, nullptr));
        std::vector<VkExtensionProperties> extensions(count);
        VK(vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, extensions.data()));
        auto has = [&](std::string_view name) {
            for (const auto& e : extensions) if (name == e.extensionName) return true;
            return false;
        };
        fprintf(stderr, "fd=%d dma_buf=%d foreign=%d ahb=%d\n",
                has(ext[0]), has(ext[1]), has(ext[2]), has("VK_ANDROID_external_memory_android_hardware_buffer"));
        if (external) {
            display_timing = presenter && getenv("RESIDENT_DISPLAY_TIMING") && has(ext[7]);
            dc.enabledExtensionCount = presenter ? (display_timing ? 8 : 7) : modifiers ? 4 : 3;
            if (presenter)
                fprintf(stderr, "display_timing advertised=%d enabled=%d\n",has(ext[7]),display_timing);
            dc.ppEnabledExtensionNames = ext;
#ifdef __ANDROID__
            if (ahb) {
                ext[0] = VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME;
                ext[1] = ext[2];
                dc.enabledExtensionCount = 2;
            }
#endif
            for (unsigned i = 0; i < dc.enabledExtensionCount; ++i)
                if (!has(ext[i])) throw std::runtime_error(std::string("missing ") + ext[i]);
        }
        VK(vkCreateDevice(physical, &dc, nullptr, &device));
        bindDevice(device);
        vkGetDeviceQueue(device, family, 0, &queue);
        allocateCommands();
        VkQueryPoolCreateInfo qc{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qc.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qc.queryCount = timestamps;
        VK(vkCreateQueryPool(device, &qc, nullptr, &queries));

        zerofg::CreateInfo info;
        info.vulkan = {instance, physical, device, vkGetInstanceProcAddr};
        info.mode = zerofg::Mode::kReallyZero;
        info.frame_context_count = 5;
        auto& cap = info.capabilities;
        cap.effective_api_version = VK_API_VERSION_1_3;
        cap.synchronization2_enabled = true;
        cap.shader_storage_image_extended_formats_enabled = true;
        cap.subgroup_size = sg.subgroupSize;
        cap.subgroup_supported_stages = sg.supportedStages;
        cap.subgroup_supported_operations = sg.supportedOperations;
        cap.subgroup_min_size = v13.minSubgroupSize;
        cap.subgroup_max_size = v13.maxSubgroupSize;
        return info;
    }

    uint32_t type(uint32_t bits, VkMemoryPropertyFlags flags) {
        VkPhysicalDeviceMemoryProperties mp;
        vkGetPhysicalDeviceMemoryProperties(physical, &mp);
        for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
            if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & flags) == flags) return i;
        throw std::runtime_error("no compatible Vulkan memory type");
    }

    Buffer buffer(size_t bytes, int fd = -1, AHardwareBuffer* blob = nullptr, VkBufferUsageFlags extra = 0) {
        auto& b = buffers.emplace_back();
        VkExternalMemoryBufferCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO};
        ext.handleTypes = dma;
#ifdef __ANDROID__
        if (blob) ext.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID;
#endif
        VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, fd < 0 ? nullptr : &ext};
        bc.size = bytes;
        bc.usage = usage | extra;
        VK(vkCreateBuffer(device, &bc, nullptr, &b.buffer));
        VkMemoryRequirements mr;
        vkGetBufferMemoryRequirements(device, b.buffer, &mr);
        VkMemoryAllocateInfo ma{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ma.allocationSize = mr.size;
        if (fd < 0) {
            ma.memoryTypeIndex = type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                        VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            VK(vkAllocateMemory(device, &ma, nullptr, &b.memory));
            void* ptr{};
            VK(vkMapMemory(device, b.memory, 0, VK_WHOLE_SIZE, 0, &ptr));
            b.data = static_cast<uint8_t*>(ptr);
        } else {
            VkPhysicalDeviceExternalBufferInfo query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_BUFFER_INFO};
            query.handleType = VkExternalMemoryHandleTypeFlagBits(ext.handleTypes);
            query.usage = bc.usage;
            VkExternalBufferProperties props{VK_STRUCTURE_TYPE_EXTERNAL_BUFFER_PROPERTIES};
            vkGetPhysicalDeviceExternalBufferProperties(physical, &query, &props);
            check(props.externalMemoryProperties.externalMemoryFeatures &
                  VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT, "driver cannot import external buffers");
            check(mr.size <= bytes, "external allocation too small");
#ifdef __ANDROID__
            if (blob) {
                auto getAHB = reinterpret_cast<PFN_vkGetAndroidHardwareBufferPropertiesANDROID>(
                    vkGetDeviceProcAddr(device, "vkGetAndroidHardwareBufferPropertiesANDROID"));
                check(getAHB, "no AHardwareBuffer query");
                VkAndroidHardwareBufferPropertiesANDROID ahp{VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID};
                VK(getAHB(device, blob, &ahp));
                check(ahp.allocationSize >= mr.size, "short AHB allocation");
                VkImportAndroidHardwareBufferInfoANDROID imp{VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID};
                imp.buffer = blob;
                ma.allocationSize = ahp.allocationSize;
                ma.memoryTypeIndex = type(mr.memoryTypeBits & ahp.memoryTypeBits, 0);
                ma.pNext = &imp;
                VK(vkAllocateMemory(device, &ma, nullptr, &b.memory));
                VK(vkBindBufferMemory(device, b.buffer, b.memory, 0));
                return b;
            }
#endif
            auto get = reinterpret_cast<PFN_vkGetMemoryFdPropertiesKHR>(
                vkGetDeviceProcAddr(device, "vkGetMemoryFdPropertiesKHR"));
            check(get, "no memory fd query");
            VkMemoryFdPropertiesKHR bits{VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR};
            VK(get(device, dma, fd, &bits));
            ma.memoryTypeIndex = type(mr.memoryTypeBits & bits.memoryTypeBits, 0);
            VkMemoryDedicatedAllocateInfo ded{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
            ded.buffer = b.buffer;
            VkImportMemoryFdInfoKHR imp{VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR, &ded};
            imp.handleType = dma;
            imp.fd = dup(fd);
            check(imp.fd >= 0, "dup import fd");
            ma.pNext = &imp;
            auto result = vkAllocateMemory(device, &ma, nullptr, &b.memory);
            if (result != VK_SUCCESS) close(imp.fd);  // success transfers only the duplicate
            vkcheck(result, "import rpcmem");
        }
        VK(vkBindBufferMemory(device, b.buffer, b.memory, 0));
        return b;
    }

    zerofg::Image image(uint32_t w, uint32_t h, VkFormat imageFormat = format, bool storage = true) {
        auto& im = images.emplace_back();
        auto& mem = imageMemory.emplace_back();
        VkImageCreateInfo ic{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ic.imageType = VK_IMAGE_TYPE_2D;
        ic.format = imageFormat;
        ic.extent = {w,h,1};
        ic.mipLevels = ic.arrayLayers = 1;
        ic.samples = VK_SAMPLE_COUNT_1_BIT;
        ic.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                   VK_IMAGE_USAGE_SAMPLED_BIT;
        if (storage) ic.usage |= VK_IMAGE_USAGE_STORAGE_BIT;
        VK(vkCreateImage(device, &ic, nullptr, &im.image));
        VkMemoryRequirements mr;
        vkGetImageMemoryRequirements(device, im.image, &mr);
        VkMemoryAllocateInfo ma{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ma.allocationSize = mr.size;
        ma.memoryTypeIndex = type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        VK(vkAllocateMemory(device, &ma, nullptr, &mem));
        VK(vkBindImageMemory(device, im.image, mem, 0));
        VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vc.image = im.image;
        vc.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vc.format = imageFormat;
        vc.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        VK(vkCreateImageView(device, &vc, nullptr, &im.view));
        im.format = imageFormat;
        im.width = w;
        im.height = h;
        im.usage = ic.usage;
        im.layout = VK_IMAGE_LAYOUT_GENERAL;
        im.creation_facts_known = true;
        VkImageMemoryBarrier bar{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        bar.srcQueueFamilyIndex = bar.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        bar.newLayout = im.layout;
        bar.image = im.image;
        bar.subresourceRange = vc.subresourceRange;
        bar.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &bar);
        return im;
    }

    void begin() {
        VK(vkResetCommandBuffer(cmd, 0));
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VK(vkBeginCommandBuffer(cmd, &bi));
    }
    void submit() {
        kick();
        wait();
    }
    void kick() {
        VK(vkEndCommandBuffer(cmd));
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd;
        VK(vkResetFences(device, 1, &fence));
        VK(vkQueueSubmit(queue, 1, &si, fence));
    }
    void wait() {
        VK(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX));
    }
    void stamp(uint32_t i) {
        vkCmdWriteTimestamp(cmd, i == 0 || i == 3 ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT :
                            VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, queries, i);
    }
    void barrier() {
        VkMemoryBarrier bar{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        bar.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
        bar.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             0, 1, &bar, 0, nullptr, 0, nullptr);
    }
    void hostRead() {
        VkMemoryBarrier bar{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        bar.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        bar.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                             0, 1, &bar, 0, nullptr, 0, nullptr);
    }
    void ownership(Buffer input, Buffer output, bool acquire) {
        VkBufferMemoryBarrier barriers[2]{};
        for (int i = 0; i < 2; ++i) {
            auto& b = barriers[i];
            b.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
            b.srcQueueFamilyIndex = acquire ? VK_QUEUE_FAMILY_FOREIGN_EXT : family;
            b.dstQueueFamilyIndex = acquire ? family : VK_QUEUE_FAMILY_FOREIGN_EXT;
            b.buffer = i ? output.buffer : input.buffer;
            b.size = VK_WHOLE_SIZE;
            if (acquire) b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
            else b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        }
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             0, 0, nullptr, 2, barriers, 0, nullptr);
    }
    void copy(VkImage image, uint32_t w, uint32_t h, Buffer b, size_t offset, bool upload) {
        VkBufferImageCopy region{};
        region.bufferOffset = offset;
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        region.imageExtent = {w,h,1};
        if (upload) vkCmdCopyBufferToImage(cmd, b.buffer, image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
        else vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_GENERAL, b.buffer, 1, &region);
    }

    ~Gpu() {
        if (ready) {
            if (owns_device) vkDeviceWaitIdle(device);
            vkDestroyCommandPool(device, pool, nullptr);
            vkDestroyQueryPool(device, queries, nullptr);
            vkDestroyFence(device, fence, nullptr);
            for (auto& im : images) {
                vkDestroyImageView(device, im.view, nullptr);
                vkDestroyImage(device, im.image, nullptr);
            }
            for (auto m : imageMemory) vkFreeMemory(device, m, nullptr);
            for (auto b : buffers) {
                if (b.data) vkUnmapMemory(device, b.memory);
                vkDestroyBuffer(device, b.buffer, nullptr);
                vkFreeMemory(device, b.memory, nullptr);
            }
        }
        if (owns_device && device && vkDestroyDevice) vkDestroyDevice(device, nullptr);
        if (owns_device && instance && vkDestroyInstance) vkDestroyInstance(instance, nullptr);
    }
};
