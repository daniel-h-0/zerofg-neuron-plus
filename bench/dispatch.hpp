#pragma once
// Resolve every call, including
// ZeroFG's own dispatch, through the same loader selected before instance
// creation. A requested Turnip run must never silently use the system ICD.
#include <cerrno>
#include <cstdlib>
#include <dlfcn.h>
#include <fstream>
#include <string_view>
#include <sys/stat.h>
#ifdef ZEROFG_ADRENOTOOLS
#include <adrenotools/driver.h>
#endif

#define Z_INSTANCE(X) \
    X(DestroyInstance) X(EnumeratePhysicalDevices) X(GetPhysicalDeviceProperties2) \
    X(GetPhysicalDeviceQueueFamilyProperties) X(GetPhysicalDeviceFeatures) \
    X(GetPhysicalDeviceMemoryProperties) X(GetPhysicalDeviceExternalBufferProperties) \
    X(EnumerateDeviceExtensionProperties) X(CreateDevice) X(GetDeviceProcAddr)
#define Z_DEVICE(X) \
    X(DestroyDevice) X(DeviceWaitIdle) X(GetDeviceQueue) X(QueueSubmit) \
    X(AllocateCommandBuffers) X(AllocateMemory) X(BeginCommandBuffer) \
    X(BindBufferMemory) X(BindImageMemory) X(CmdCopyBuffer) X(CmdCopyBufferToImage) X(CmdCopyImageToBuffer) \
    X(CmdFillBuffer) X(CmdPipelineBarrier) X(CmdResetQueryPool) X(CmdWriteTimestamp) \
    X(CreateBuffer) X(CreateCommandPool) X(CreateFence) X(CreateImage) X(CreateImageView) \
    X(CreateQueryPool) X(DestroyBuffer) X(DestroyCommandPool) X(DestroyFence) X(DestroyImage) \
    X(DestroyImageView) X(DestroyQueryPool) X(EndCommandBuffer) X(FreeMemory) \
    X(GetBufferMemoryRequirements) X(GetImageMemoryRequirements) X(GetQueryPoolResults) \
    X(MapMemory) X(ResetCommandBuffer) X(ResetFences) X(UnmapMemory) X(WaitForFences) \
    X(CreateShaderModule) X(DestroyShaderModule) X(CreateComputePipelines) X(DestroyPipeline) \
    X(CreatePipelineLayout) X(DestroyPipelineLayout) X(CmdBindPipeline) X(CmdDispatch) \
    X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) X(CreateDescriptorPool) \
    X(DestroyDescriptorPool) X(AllocateDescriptorSets) X(UpdateDescriptorSets) \
    X(CmdBindDescriptorSets) X(CmdPushConstants)

// Keep Dispatch identical in the portable archive and in a harness
// compiled with a driver loader. Only instance creation selects a driver.
using DriverLoader = void* (*)(int, const std::string&);
#ifdef ZEROFG_ADRENOTOOLS
static inline void* loadTurnip(int flags, const std::string& requested) {
    size_t pos = requested.rfind('/') + 1;
    auto dir = requested.substr(0, pos);
    auto tmp = dir + "temp";
    if (mkdir(tmp.c_str(), 0700) && errno != EEXIST)
        throw std::runtime_error("cannot prepare local driver temp directory");
    return adrenotools_open_libvulkan(flags, ADRENOTOOLS_DRIVER_CUSTOM, tmp.c_str(),
                                      dir.c_str(), dir.c_str(), requested.c_str() + pos,
                                      nullptr, nullptr);
}
#else
[[maybe_unused]] static constexpr DriverLoader loadTurnip = nullptr;
#endif

struct Dispatch {
    PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr{};
    PFN_vkCreateInstance vkCreateInstance{};
    std::string requested;
    bool ready{};
#define DECLARE(name) PFN_vk##name vk##name{};
    Z_INSTANCE(DECLARE)
    Z_DEVICE(DECLARE)
#undef DECLARE

    void openLoader(DriverLoader custom) {
        // One loader per benchmark process. Keep it alive through all teardown.
        constexpr int flags = RTLD_LOCAL | RTLD_NOW;
        void* library{};
        if (auto* path = getenv("ZEROFG_TURNIP")) {
            requested = path;
            check(requested.starts_with('/') && !requested.ends_with('/'),
                  "ZEROFG_TURNIP must name an absolute Android driver file");
            check(custom, "Turnip requires the Android adrenotools build");
            library = custom(flags, requested);
            check(library, "adrenotools driver load failed");
        } else {
#ifdef __ANDROID__
            library = dlopen("libvulkan.so", flags);
#else
            library = dlopen("libvulkan.so.1", flags);
#endif
            check(library, "system Vulkan load failed");
        }
        vkGetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
            dlsym(library, "vkGetInstanceProcAddr"));
        check(vkGetInstanceProcAddr, "missing vkGetInstanceProcAddr");
        vkCreateInstance = reinterpret_cast<PFN_vkCreateInstance>(
            vkGetInstanceProcAddr(nullptr, "vkCreateInstance"));
        check(vkCreateInstance, "missing vkCreateInstance");
    }

    void bindInstance(VkInstance instance) {
#define LOAD(name) vk##name = reinterpret_cast<PFN_vk##name>(vkGetInstanceProcAddr(instance, "vk" #name)); \
                   check(vk##name, "missing vk" #name);
        Z_INSTANCE(LOAD)
#undef LOAD
    }
    void bindDevice(VkDevice device) {
#define LOAD(name) vk##name = reinterpret_cast<PFN_vk##name>(vkGetDeviceProcAddr(device, "vk" #name)); \
                   check(vk##name, "missing vk" #name);
        Z_DEVICE(LOAD)
#undef LOAD
        ready = true;
    }

    void verifyDriver(const VkPhysicalDeviceDriverProperties& props) const {
        fprintf(stderr, "loader=%s id=%d name=%s info=%s\n",
                requested.empty() ? "system" : requested.c_str(),
                int(props.driverID), props.driverName, props.driverInfo);
        if (requested.empty()) return;
        check(props.driverID == VK_DRIVER_ID_MESA_TURNIP, "requested Turnip but got another driver");
        std::ifstream maps("/proc/self/maps");
        std::string line;
        while (std::getline(maps, line))
            if (line.ends_with(" " + requested)) return;
        throw std::runtime_error("requested Turnip file is not mapped");
    }
};
#undef Z_INSTANCE
#undef Z_DEVICE
