// Make the linear presentation path a first-class Vulkan comparator. Each
// hardware buffer is imported through its DMA-BUF and an explicit pitch,
// matching the compositor. Refuse unsupported format / modifier pairs.
#pragma once
#include "planes.hpp"
#include "gpu.hpp"
namespace zr {
struct Linear {
    Geometry geometry;
    zerofg::Image slots[Planes::total]{};
    PFN_vkCmdCopyImage copy{};
    using Order=Planes::Order;
    void owner(Gpu& g,int index,bool take,bool discard=false,VkCommandBuffer cmd={}){
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.image=slots[index].image;
        b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        b.oldLayout=discard?VK_IMAGE_LAYOUT_UNDEFINED:VK_IMAGE_LAYOUT_GENERAL;
        b.newLayout=VK_IMAGE_LAYOUT_GENERAL;
        b.srcQueueFamilyIndex=take?VK_QUEUE_FAMILY_FOREIGN_EXT:g.family;
        b.dstQueueFamilyIndex=take?g.family:VK_QUEUE_FAMILY_FOREIGN_EXT;
        constexpr VkAccessFlags access=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
        if(take)b.dstAccessMask=access;
        else b.srcAccessMask=access;
        g.vkCmdPipelineBarrier(cmd?cmd:g.cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                               0,0,nullptr,0,nullptr,1,&b);
    }
    void write(Gpu& g,int index,VkImage tiled){
        owner(g,index,true);
        VkImageCopy region{};
        region.srcSubresource=region.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        region.extent={uint32_t(geometry.width),uint32_t(geometry.height),1};
        copy(g.cmd,tiled,VK_IMAGE_LAYOUT_GENERAL,slots[index].image,VK_IMAGE_LAYOUT_GENERAL,1,&region);
        owner(g,index,false);
    }
    void upload(Gpu& g,const Order& ids,bool cold,VkImage a,VkImage b){
        if(cold)write(g,ids[0],a);
        write(g,ids[1],b);
    }
    void read(Gpu& g,int index,Buffer output,int offset){
        owner(g,index,true);
        g.copy(slots[index].image,geometry.width,geometry.height,output,offset,false);
        owner(g,index,false);
    }
    void init(Gpu& g,const Planes& planes,bool sampled=false){
        geometry=planes.geometry;
        check(geometry.supported(),"unsupported plane geometry");
        const uint32_t w=geometry.width,h=geometry.height;
        const uint32_t row_bytes=geometry.stride();
        auto properties=reinterpret_cast<PFN_vkGetPhysicalDeviceImageFormatProperties2>(
            g.vkGetInstanceProcAddr(g.instance,"vkGetPhysicalDeviceImageFormatProperties2"));
        auto fdProps=reinterpret_cast<PFN_vkGetMemoryFdPropertiesKHR>(
            g.vkGetDeviceProcAddr(g.device,"vkGetMemoryFdPropertiesKHR"));
        auto layout=reinterpret_cast<PFN_vkGetImageSubresourceLayout>(
            g.vkGetDeviceProcAddr(g.device,"vkGetImageSubresourceLayout"));
        copy=reinterpret_cast<PFN_vkCmdCopyImage>(g.vkGetDeviceProcAddr(g.device,"vkCmdCopyImage"));
        check(properties && fdProps && layout && copy,"linear import entry points");

        constexpr auto tiling=VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
        const VkImageUsageFlags flags=VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                      VK_IMAGE_USAGE_STORAGE_BIT | (sampled?VK_IMAGE_USAGE_SAMPLED_BIT:0);
        VkPhysicalDeviceImageDrmFormatModifierInfoEXT mod{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT};
        mod.drmFormatModifier=0; // DRM_FORMAT_MOD_LINEAR
        mod.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
        VkPhysicalDeviceExternalImageFormatInfo ext{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO,&mod};
        ext.handleType=Gpu::dma;
        VkPhysicalDeviceImageFormatInfo2 probe{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,&ext};
        probe.format=g.format; probe.type=VK_IMAGE_TYPE_2D;probe.tiling=tiling;probe.usage=flags;
        VkExternalImageFormatProperties external{VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
        VkImageFormatProperties2 result{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2,&external};
        VK(properties(g.physical,&probe,&result));
        check((external.externalMemoryProperties.externalMemoryFeatures&VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT)
              && result.imageFormatProperties.maxExtent.width>=w && result.imageFormatProperties.maxExtent.height>=h,
              "unsupported linear storage");
        VkSubresourceLayout row{};
        row.rowPitch=row_bytes;
        VkImageDrmFormatModifierExplicitCreateInfoEXT drm{VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT};
        drm.drmFormatModifier=0;drm.drmFormatModifierPlaneCount=1;drm.pPlaneLayouts=&row;
        VkExternalMemoryImageCreateInfo link{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,&drm};
        link.handleTypes=Gpu::dma;
        VkImageCreateInfo spec{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,&link};
        spec.imageType=VK_IMAGE_TYPE_2D;spec.format=g.format;spec.extent={w,h,1};
        spec.mipLevels=spec.arrayLayers=1;spec.samples=VK_SAMPLE_COUNT_1_BIT;
        spec.tiling=tiling;spec.usage=flags;
        g.begin();
        for(int i=0;i<Planes::total;i++){
            const Plane& p=planes.buffers[i];
            auto& im=g.images.emplace_back();
            auto& memory=g.imageMemory.emplace_back();
            VK(g.vkCreateImage(g.device,&spec,nullptr,&im.image));
            VkMemoryRequirements mr{};
            g.vkGetImageMemoryRequirements(g.device,im.image,&mr);
            check(mr.size<=size_t(p.size),"short linear allocation");
            VkMemoryFdPropertiesKHR mask{VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR};
            VK(fdProps(g.device,Gpu::dma,p.fd,&mask));
            VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
            dedicated.image=im.image;
            VkImportMemoryFdInfoKHR imp{VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR,&dedicated};
            imp.handleType=Gpu::dma;
            VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,&imp};
            alloc.allocationSize=p.size;
            alloc.memoryTypeIndex=g.type(mr.memoryTypeBits&mask.memoryTypeBits,0);
            imp.fd=dup(p.fd);
            check(imp.fd>=0,"dup plane");
            auto rc=g.vkAllocateMemory(g.device,&alloc,nullptr,&memory);
            if(rc!=VK_SUCCESS)::close(imp.fd);
            vkcheck(rc,"import plane");
            VK(g.vkBindImageMemory(g.device,im.image,memory,0));
            VkImageSubresource sub{VK_IMAGE_ASPECT_MEMORY_PLANE_0_BIT_EXT,0,0};
            VkSubresourceLayout got{};
            layout(g.device,im.image,&sub,&got);
            check(got.offset==0 && got.rowPitch==row_bytes,"linear layout mismatch");
            VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            vc.format=g.format;vc.image=im.image;vc.viewType=VK_IMAGE_VIEW_TYPE_2D;
            vc.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            VK(g.vkCreateImageView(g.device,&vc,nullptr,&im.view));
            im.width=w;im.height=h;im.format=g.format;
            im.usage=flags;im.layout=VK_IMAGE_LAYOUT_GENERAL;
            im.tiling=tiling;im.creation_facts_known=true;
            slots[i]=im;
            owner(g,i,true,true);
            owner(g,i,false);
        }
        g.submit();
        fprintf(stderr,"linear import=%d pitch=%u storage=1 rotation=1\n",Planes::total,row_bytes);
    }
};
} // namespace zr
