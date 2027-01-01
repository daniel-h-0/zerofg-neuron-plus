// How the worker's nine planes reach the host's Vulkan device.
//
// DMA-BUF with an explicit linear modifier states its own pitch, and stays the
// first choice. Drivers without it (Qualcomm's own Adreno driver) import the
// same planes as Android images. Vulkan does not say how such an image is
// stored, so that import is accepted only after the GPU and a CPU mapping of
// the allocation have agreed on where the pixels are.
//
// Call with access to the queue, before any source is published: the check
// writes test pixels into the planes.
#pragma once
#include "../../linear.hpp"
#include "neuron_ahb.h"

namespace zr::present {
// The presenter copies, blits and samples a plane, and never binds it for
// storage: that needs an AHB usage flag which the worker's planes do not have.
constexpr VkImageUsageFlags plane_usage=neuron_ahb::transfer|VK_IMAGE_USAGE_SAMPLED_BIT;

template<class T>
T entry(Gpu& g,const char* name,bool instance=false){
    return reinterpret_cast<T>(instance?g.vkGetInstanceProcAddr(g.instance,name):
                                        g.vkGetDeviceProcAddr(g.device,name));
}

// Null when Linear::init can import these planes. The host's enabled extensions
// are not visible here, so the entry points stand for them.
inline const char* dmabuf_refusal(Gpu& g,uint32_t w,uint32_t h){
    uint32_t n=0;
    if(g.vkEnumerateDeviceExtensionProperties(g.physical,nullptr,&n,nullptr)!=VK_SUCCESS)return "extension list unavailable";
    std::vector<VkExtensionProperties> list(n);
    if(n && g.vkEnumerateDeviceExtensionProperties(g.physical,nullptr,&n,list.data())!=VK_SUCCESS)
        return "extension list unavailable";
    list.resize(n);
    if(!neuron_ahb::lists(list,"VK_KHR_external_memory_fd"))return "driver lacks VK_KHR_external_memory_fd";
    if(!neuron_ahb::lists(list,"VK_EXT_external_memory_dma_buf"))return "driver lacks VK_EXT_external_memory_dma_buf";
    if(!neuron_ahb::lists(list,"VK_EXT_image_drm_format_modifier"))return "driver lacks VK_EXT_image_drm_format_modifier";
    if(!neuron_ahb::lists(list,"VK_EXT_queue_family_foreign"))return "driver lacks VK_EXT_queue_family_foreign";
    if(!entry<PFN_vkGetMemoryFdPropertiesKHR>(g,"vkGetMemoryFdPropertiesKHR") ||
       !entry<PFN_vkGetImageDrmFormatModifierPropertiesEXT>(g,"vkGetImageDrmFormatModifierPropertiesEXT"))
        return "host did not enable the DMA-BUF extensions";
    auto properties=entry<PFN_vkGetPhysicalDeviceImageFormatProperties2>(g,"vkGetPhysicalDeviceImageFormatProperties2",true);
    if(!properties)return "Vulkan 1.1 queries missing";
    // The same question Linear::init asks, including its storage usage.
    VkPhysicalDeviceImageDrmFormatModifierInfoEXT mod{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT};
    mod.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
    VkPhysicalDeviceExternalImageFormatInfo ext{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO,&mod};
    ext.handleType=Gpu::dma;
    VkPhysicalDeviceImageFormatInfo2 probe{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,&ext};
    probe.format=Gpu::format;probe.type=VK_IMAGE_TYPE_2D;
    probe.tiling=VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
    probe.usage=plane_usage|VK_IMAGE_USAGE_STORAGE_BIT;
    VkExternalImageFormatProperties external{VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
    VkImageFormatProperties2 result{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2,&external};
    if(properties(g.physical,&probe,&result)!=VK_SUCCESS ||
       !(external.externalMemoryProperties.externalMemoryFeatures&VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT) ||
       result.imageFormatProperties.maxExtent.width<w || result.imageFormatProperties.maxExtent.height<h)
        return "linear RGBA8 planes are not importable";
    return nullptr;
}

inline neuron_ahb::Support ahb_support(Gpu& g,uint32_t w,uint32_t h){
    return neuron_ahb::probe(g.physical,{g.vkEnumerateDeviceExtensionProperties,
        entry<PFN_vkGetPhysicalDeviceImageFormatProperties2>(g,"vkGetPhysicalDeviceImageFormatProperties2",true),
        entry<PFN_vkGetPhysicalDeviceFormatProperties2>(g,"vkGetPhysicalDeviceFormatProperties2",true),
        entry<PFN_vkGetAndroidHardwareBufferPropertiesANDROID>(g,"vkGetAndroidHardwareBufferPropertiesANDROID")},
        plane_usage,w,h);
}

// Every plane belongs to the queue during record(), and to the worker after it.
template<class Record>
void with_planes(Gpu& g,Linear& out,bool discard,Record&& record){
    g.begin();
    for(int i=0;i<Planes::total;i++)out.owner(g,i,true,discard);
    record();
    for(int i=0;i<Planes::total;i++)out.owner(g,i,false);
    g.submit();
}

inline void prove_rows(Gpu& g,const Planes& planes,Linear& out){
    const uint32_t w=planes.geometry.width,h=planes.geometry.height;
    for(int i=0;i<Planes::total;i++){
        neuron_ahb::Rows rows(planes.buffers[i].fd,planes.geometry.length(),true);
        check(neuron_ahb::paint(rows.data(),w,h,i,Planes::total) && rows.done(),"cannot map a plane to check its layout");
    }
    VkImageCopy move[neuron_ahb::windows];
    const uint32_t n=neuron_ahb::window_copies(w,h,move);
    with_planes(g,out,false,[&]{
        for(int i=0;i<Planes::total;i++)
            out.copy(g.cmd,out.slots[i].image,VK_IMAGE_LAYOUT_GENERAL,
                     out.slots[(i+1)%Planes::total].image,VK_IMAGE_LAYOUT_GENERAL,n,move);
    });
    for(int i=0;i<Planes::total;i++){
        neuron_ahb::Rows rows(planes.buffers[i].fd,planes.geometry.length(),false);
        check(rows.data(),"cannot map a plane to check its layout");
        check(!neuron_ahb::check(rows.data(),w,h,i,Planes::total),
              "driver does not store Android planes as the tight rows the NPU reads");
    }
}

// Counterpart of Linear::init. Images and memory belong to g, as there.
inline void import_ahb(Gpu& g,const Planes& planes,Linear& out){
    out.geometry=planes.geometry;
    check(out.geometry.supported(),"unsupported plane geometry");
    const uint32_t w=out.geometry.width,h=out.geometry.height;
    struct {
        PFN_vkGetAndroidHardwareBufferPropertiesANDROID GetAndroidHardwareBufferPropertiesANDROID;
        PFN_vkCreateImage CreateImage;
        PFN_vkDestroyImage DestroyImage;
        PFN_vkAllocateMemory AllocateMemory;
        PFN_vkBindImageMemory BindImageMemory;
        PFN_vkFreeMemory FreeMemory;
    } api{entry<PFN_vkGetAndroidHardwareBufferPropertiesANDROID>(g,"vkGetAndroidHardwareBufferPropertiesANDROID"),
          g.vkCreateImage,g.vkDestroyImage,g.vkAllocateMemory,g.vkBindImageMemory,g.vkFreeMemory};
    out.copy=entry<PFN_vkCmdCopyImage>(g,"vkCmdCopyImage");
    check(out.copy,"copy entry point");
    VkPhysicalDeviceMemoryProperties types{};
    g.vkGetPhysicalDeviceMemoryProperties(g.physical,&types);
    for(int i=0;i<Planes::total;i++){
        auto& im=g.images.emplace_back();
        auto& memory=g.imageMemory.emplace_back();
        if(auto* why=neuron_ahb::import_image(api,g.device,types,planes.buffers[i].buffer,w,h,im.image,memory,plane_usage))
            throw std::runtime_error("import Android plane "+std::to_string(i)+": "+why);
        VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vc.format=Gpu::format;vc.image=im.image;vc.viewType=VK_IMAGE_VIEW_TYPE_2D;
        vc.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        VK(g.vkCreateImageView(g.device,&vc,nullptr,&im.view));
        im.width=w;im.height=h;im.format=Gpu::format;
        im.usage=plane_usage;im.layout=VK_IMAGE_LAYOUT_GENERAL;
        im.tiling=VK_IMAGE_TILING_OPTIMAL;im.creation_facts_known=true;
        out.slots[i]=im;
    }
    with_planes(g,out,true,[]{});
    prove_rows(g,planes,out);
}

// choice: neuron_ahb::kAuto, or one import and no other. Throws with the reason
// each refused import gave.
inline neuron_ahb::Import import_planes(Gpu& g,const Planes& planes,Linear& out,int choice=neuron_ahb::kAuto){
    using neuron_ahb::Import;
    const uint32_t w=planes.geometry.width,h=planes.geometry.height;
    const char* no_dmabuf=dmabuf_refusal(g,w,h);
    const auto ahb=ahb_support(g,w,h);
    const auto use=neuron_ahb::choose(choice,!no_dmabuf,ahb.ok());
    if(use==Import::none)
        throw std::runtime_error(std::string("no plane import (")+neuron_ahb::choice_name(choice)+"). DMA-BUF: "+
            (no_dmabuf?no_dmabuf:"available")+". Android hardware buffers: "+(ahb.refusal?ahb.refusal:"available"));
    if(use==Import::dmabuf)out.init(g,planes,true);
    else import_ahb(g,planes,out);
    fprintf(stderr,"plane import=%s choice=%s planes=%d\n",use==Import::dmabuf?"dmabuf":"ahb",
            neuron_ahb::choice_name(choice),Planes::total);
    return use;
}
} // namespace zr::present
