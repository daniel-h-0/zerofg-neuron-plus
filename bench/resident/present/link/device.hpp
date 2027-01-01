// A Vulkan device for the plane-import checks, on the system driver or, with
// ZEROFG_TURNIP, on that Turnip build. It enables each import extension the
// driver lists, as a host has to, and leaves the choice to the code under test.
#pragma once
#include "../../../gpu.hpp"
#include <algorithm>
#include <cstring>
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

namespace zr::link {
struct TestDevice {
    Dispatch loader;
    Gpu g;
    VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    bool dmabuf=false,ahb=false;

    TestDevice(){
        loader.openLoader(loadTurnip);
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.apiVersion=VK_API_VERSION_1_3;
        // ZeroFG's host wrapper insists on the presentation entry points.
        const char* surface[]={VK_KHR_SURFACE_EXTENSION_NAME,VK_KHR_ANDROID_SURFACE_EXTENSION_NAME};
        VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ic.pApplicationInfo=&app;
        ic.enabledExtensionCount=2;ic.ppEnabledExtensionNames=surface;
        VkInstance instance{};
        VK(loader.vkCreateInstance(&ic,nullptr,&instance));
        loader.bindInstance(instance);
        uint32_t n=1;
        VkPhysicalDevice physical{};
        const VkResult listed=loader.vkEnumeratePhysicalDevices(instance,&n,&physical);
        check((listed==VK_SUCCESS || listed==VK_INCOMPLETE) && n,"no Vulkan device");
        VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,&driver};
        loader.vkGetPhysicalDeviceProperties2(physical,&props);
        loader.verifyDriver(driver);
        fprintf(stderr,"device=%s version=%u api=%u.%u\n",props.properties.deviceName,props.properties.driverVersion,
                VK_API_VERSION_MAJOR(props.properties.apiVersion),VK_API_VERSION_MINOR(props.properties.apiVersion));
        VK(loader.vkEnumerateDeviceExtensionProperties(physical,nullptr,&n,nullptr));
        std::vector<VkExtensionProperties> list(n);
        VK(loader.vkEnumerateDeviceExtensionProperties(physical,nullptr,&n,list.data()));
        std::vector<const char*> enabled{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
        auto add=[&](std::initializer_list<const char*> names){
            for(auto* name:names)
                if(std::none_of(list.begin(),list.end(),[&](auto& e){return !strcmp(e.extensionName,name);}))return false;
            for(auto* name:names)
                if(std::none_of(enabled.begin(),enabled.end(),[&](auto* e){return !strcmp(e,name);}))enabled.push_back(name);
            return true;
        };
        dmabuf=add({VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME,
                    VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME,VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME});
        ahb=add({VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME,
                 VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME});
        uint32_t family=0;
        loader.vkGetPhysicalDeviceQueueFamilyProperties(physical,&n,nullptr);
        std::vector<VkQueueFamilyProperties> families(n);
        loader.vkGetPhysicalDeviceQueueFamilyProperties(physical,&n,families.data());
        while(family<n && !(families[family].queueFlags&VK_QUEUE_GRAPHICS_BIT))++family;
        check(family<n,"no graphics queue");
        const float priority=1;
        VkDeviceQueueCreateInfo qc{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qc.queueFamilyIndex=family;qc.queueCount=1;qc.pQueuePriorities=&priority;
        VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        f12.timelineSemaphore=VK_TRUE;
        VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,&f12};
        f13.synchronization2=VK_TRUE;
        VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,&f13};
        dc.queueCreateInfoCount=1;dc.pQueueCreateInfos=&qc;
        dc.enabledExtensionCount=uint32_t(enabled.size());dc.ppEnabledExtensionNames=enabled.data();
        VkDevice device{};
        VK(loader.vkCreateDevice(physical,&dc,nullptr,&device));
        loader.bindDevice(device);
        VkQueue queue{};
        loader.vkGetDeviceQueue(device,family,0,&queue);
        g.borrow(loader.vkGetInstanceProcAddr,instance,physical,device,family,queue);
        g.mask=UINT64_MAX>>(64-std::max(1u,families[family].timestampValidBits));
        g.usPerTick=props.properties.limits.timestampPeriod/1000.;
        fprintf(stderr,"driver lists DMA-BUF import=%d Android buffers=%d\n",dmabuf,ahb);
    }
    TestDevice(const TestDevice&)=delete;
    // One per process, which exits with it.
};

// The worker's view of a plane: its mapped bytes, with the CPU cache calls.
inline std::vector<uint32_t> plane_read(int fd,size_t pixels){
    void* p=mmap(nullptr,pixels*4,PROT_READ,MAP_SHARED,fd,0);
    check(p!=MAP_FAILED,"map plane");
    dma_buf_sync s{DMA_BUF_SYNC_START|DMA_BUF_SYNC_READ};
    check(!ioctl(fd,DMA_BUF_IOCTL_SYNC,&s),"plane sync");
    const auto* q=static_cast<const uint32_t*>(p);
    std::vector<uint32_t> out(q,q+pixels);
    s.flags=DMA_BUF_SYNC_END|DMA_BUF_SYNC_READ;
    check(!ioctl(fd,DMA_BUF_IOCTL_SYNC,&s) && !munmap(p,pixels*4),"plane sync");
    return out;
}
inline void plane_write(int fd,const std::vector<uint32_t>& in){
    void* p=mmap(nullptr,in.size()*4,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    check(p!=MAP_FAILED,"map plane");
    dma_buf_sync s{DMA_BUF_SYNC_START|DMA_BUF_SYNC_WRITE};
    check(!ioctl(fd,DMA_BUF_IOCTL_SYNC,&s),"plane sync");
    memcpy(p,in.data(),in.size()*4);
    s.flags=DMA_BUF_SYNC_END|DMA_BUF_SYNC_WRITE;
    check(!ioctl(fd,DMA_BUF_IOCTL_SYNC,&s) && !munmap(p,in.size()*4),"plane sync");
}
inline size_t differing(const std::vector<uint32_t>& a,const std::vector<uint32_t>& b){
    check(a.size()==b.size(),"compared sizes");
    size_t n=0;
    for(size_t i=0;i<a.size();i++)n+=a[i]!=b[i];
    return n;
}
} // namespace zr::link
