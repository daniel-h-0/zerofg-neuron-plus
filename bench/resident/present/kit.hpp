// Host-facing constructor. All objects belong to one Device B connection.
// No new Vulkan loader, instance, queue, or graphics device is created here.
#pragma once
#include "adapter.hpp"
#include "link/transport.hpp"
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
    // attached planes must outlive this binding. On its own device the host
    // enables the foreign queue extension, and either the fd, DMA-BUF and DRM
    // modifier extensions or the Android hardware buffer one. By default the
    // first is used where both work. See link/transport.hpp.
    Kit(Device& d,remote_handle64 h,Planes& planes,int mode,VkFormat input=packed,
        Adapter::Process process=Adapter::native,int transport=neuron_ahb::kAuto):device(d){
        const uint32_t family=device.queue_family_graphics_compute();
        check(device.properties().timelineSemaphore,"host must enable timeline semaphores");
        auto* instance=device.vulkan_instance();
        {
            auto access=device.AcquireQueue(family,0);
            resources.borrow(instance->functions().vkGetInstanceProcAddr,instance->instance(),
                device.physical_device(),device.device(),family,access.queue());
            import_planes(resources,planes,images,transport);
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
