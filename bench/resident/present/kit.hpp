// Host-facing constructor. All objects belong to one Device B connection.
// No new Vulkan loader, instance, queue, or graphics device is created here.
#pragma once
#include "adapter.hpp"
#include <memory>

namespace zr::present {
using Device=xe::ui::vulkan::VulkanDevice;
using Instance=xe::ui::vulkan::VulkanInstance;
class Kit {
    Device& device;
    Gpu resources;
    Linear images;
    std::unique_ptr<Adapter> service;
public:
    // Initialize during setup, before publishing sources. The session and
    // attached planes must outlive this binding. The host enables the fd,
    // DMA-BUF, foreign queue and DRM modifier extensions on its own device.
    Kit(Device& d,remote_handle64 h,Planes& planes,int mode,VkFormat input=packed,
        Adapter::Process process=Adapter::native):device(d){
        const uint32_t family=device.queue_family_graphics_compute();
        check(device.properties().timelineSemaphore,"host must enable timeline semaphores");
        auto* instance=device.vulkan_instance();
        {
            auto access=device.AcquireQueue(family,0);
            resources.borrow(instance->functions().vkGetInstanceProcAddr,instance->instance(),
                device.physical_device(),device.device(),family,access.queue());
            images.init(resources,planes,true);
        }
        service=std::make_unique<Adapter>(resources,images,h,mode,input,[this,family]{
            return device.TryAcquireQueue(family,0);
        },process);
    }
    Kit(const Kit&)=delete;
    Adapter& callbacks(){return *service;}
    Linear& diagnostic_images(){return images;}
    // Retire the presenter's downstream consumers and stop all callbacks
    // before destroying this binding. It never waits the host device idle.
};
} // namespace zr::present
