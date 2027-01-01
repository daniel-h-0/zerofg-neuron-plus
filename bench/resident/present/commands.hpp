// Queue submissions happen on the presenter thread. Only wait() runs on the
// worker. A dedicated pool and fence isolate this adapter from Post's recording.
#pragma once
#include "lease.hpp"

namespace zr::present {
template<class T>
inline T proc(Gpu& gpu,const char* name){
    auto p=reinterpret_cast<T>(gpu.vkGetDeviceProcAddr(gpu.device,name));
    check(p,name);
    return p;
}

inline void transition(Gpu& g,VkCommandBuffer cmd,VkImage image,VkImageLayout from,VkImageLayout to){
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask=b.srcAccessMask;
    b.oldLayout=from;b.newLayout=to;
    b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    b.image=image;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    g.vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                           0,0,nullptr,0,nullptr,1,&b);
}

// A plane is either an imported Android image with optimal tiling, or a
// DMA-BUF with the linear modifier. Each has its own feature list.
inline void require_blit(Gpu& g,VkImageTiling tiling){
    auto props=reinterpret_cast<PFN_vkGetPhysicalDeviceFormatProperties2>(
        g.vkGetInstanceProcAddr(g.instance,"vkGetPhysicalDeviceFormatProperties2"));
    check(props,"format properties");
    VkFormatProperties2 src{VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2};
    props(g.physical,packed,&src);
    check(src.formatProperties.optimalTilingFeatures&VK_FORMAT_FEATURE_BLIT_SRC_BIT,"packed blit source");
    if(tiling==VK_IMAGE_TILING_OPTIMAL){
        VkFormatProperties2 plane{VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2};
        props(g.physical,Gpu::format,&plane);
        check(plane.formatProperties.optimalTilingFeatures&VK_FORMAT_FEATURE_BLIT_DST_BIT,"RGBA8 blit destination");
        return;
    }
    VkDrmFormatModifierPropertiesListEXT list{VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_EXT};
    VkFormatProperties2 dst{VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2,&list};
    props(g.physical,Gpu::format,&dst);
    std::vector<VkDrmFormatModifierPropertiesEXT> formats(list.drmFormatModifierCount);
    list.pDrmFormatModifierProperties=formats.data();
    props(g.physical,Gpu::format,&dst);
    for(auto& f:formats)
        if(!f.drmFormatModifier && (f.drmFormatModifierTilingFeatures&VK_FORMAT_FEATURE_BLIT_DST_BIT))
            return;
    throw std::runtime_error("missing linear RGBA8 blit destination");
}

struct Commands {
    Gpu& g;
    Linear& linear;
    PFN_vkGetFenceStatus status;
    PFN_vkCmdBlitImage blit{};
    VkCommandPool pool{};
    VkCommandBuffer cmd{};
    VkFence fence{};
    bool submitted=false;
    static constexpr auto general=VK_IMAGE_LAYOUT_GENERAL;

    Commands(Gpu& gpu,Linear& linear):g(gpu),linear(linear),status(proc<PFN_vkGetFenceStatus>(gpu,"vkGetFenceStatus")){}
    Commands(const Commands&)=delete;
    void init(VkFormat format){
        check(format==packed || format==Gpu::format,"unsupported presenter source");
        if(format==packed){
            require_blit(g,linear.slots[0].tiling);
            blit=proc<PFN_vkCmdBlitImage>(g,"vkCmdBlitImage");
        }
        for(const auto& slot:linear.slots)
            check(slot.usage&VK_IMAGE_USAGE_SAMPLED_BIT,"output missing sampled usage");
        VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pc.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pc.queueFamilyIndex=g.family;
        VK(g.vkCreateCommandPool(g.device,&pc,nullptr,&pool));
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool=pool;ai.commandBufferCount=1;
        VK(g.vkAllocateCommandBuffers(g.device,&ai,&cmd));
        VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VK(g.vkCreateFence(g.device,&fc,nullptr,&fence));
    }
    ~Commands(){
        if(submitted)wait();
        if(pool)g.vkDestroyCommandPool(g.device,pool,nullptr);
        if(fence)g.vkDestroyFence(g.device,fence,nullptr);
    }
    void begin(){
        check(!submitted,"adapter work still submitted");
        VK(g.vkResetCommandBuffer(cmd,0));
        VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        b.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VK(g.vkBeginCommandBuffer(cmd,&b));
    }
    void write(VkImage image,int id){
        transition(g,cmd,image,readable,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        linear.owner(g,id,true,false,cmd);
        VkImageSubresourceLayers sub={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        if(blit){
            // The portable kit's Residency images are A2B10G10R10. CopyImage
            // would silently reinterpret packed bits as four byte channels.
            VkImageBlit region{};
            region.srcSubresource=region.dstSubresource=sub;
            region.srcOffsets[1]=region.dstOffsets[1]={linear.geometry.width,linear.geometry.height,1};
            blit(cmd,image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,linear.slots[id].image,general,
                 1,&region,VK_FILTER_NEAREST);
        }else{
            VkImageCopy region{};
            region.srcSubresource=region.dstSubresource=sub;
            region.extent={uint32_t(linear.geometry.width),uint32_t(linear.geometry.height),1};
            linear.copy(cmd,image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,linear.slots[id].image,general,1,&region);
        }
        linear.owner(g,id,false,false,cmd);
        transition(g,cmd,image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readable);
    }
    void capture(const Batch& b,const Leases& leases){
        begin();
        // Release only those outputs for which the presenter has relinquished
        // its lease. Unrequested phases are recycled at the next pair.
        for(uint32_t k=1;k<b.parts;k++)if(leases.slots[b.slot(k)].readable_now){
            int i=b.order[1+k];
            transition(g,cmd,linear.slots[i].image,readable,general);
            linear.owner(g,i,false,false,cmd);
        }
        if(!b.sequence)write(b.a.image,b.order[0]);
        write(b.b.image,b.order[1]);
        VK(g.vkEndCommandBuffer(cmd));
    }
    void acquire(VkCommandBuffer target,int i){
        linear.owner(g,i,true,false,target);
        transition(g,target,linear.slots[i].image,general,readable);
    }
    void publish(const Batch& b){
        begin();
        for(uint32_t k=1;k<b.parts;k++)acquire(cmd,b.order[1+k]);
        VK(g.vkEndCommandBuffer(cmd));
    }
    // Caller owns queue access for the duration of this method only.
    Stage submit(const Request* q=nullptr){
        VkPipelineStageFlags mask[2]={VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT};
        VkTimelineSemaphoreSubmitInfo values{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount=1;submit.pCommandBuffers=&cmd;
        if(q){
            submit.pNext=&values;
            submit.waitSemaphoreCount=values.waitSemaphoreValueCount=q->input_wait_count;
            values.pWaitSemaphoreValues=q->input_wait_values.data();
            submit.pWaitSemaphores=q->input_wait_semaphores.data();submit.pWaitDstStageMask=mask;
        }
        VK(g.vkResetFences(g.device,1,&fence));
        if(q && q->queue_commit_allowed && !q->queue_commit_allowed())return Stage::kPreparationYield;
        VK(g.vkQueueSubmit(g.queue,1,&submit,fence));
        submitted=true;
        return Stage::kNone;
    }
    VkResult wait(){
        VkResult rc=g.vkWaitForFences(g.device,1,&fence,VK_TRUE,UINT64_MAX);
        if(rc==VK_SUCCESS)submitted=false;
        return rc;
    }
    bool published(){
        auto rc=status(g.device,fence);
        if(rc==VK_NOT_READY)return false;
        vkcheck(rc,"publish fence");
        submitted=false;
        return true;
    }
};
} // namespace zr::present
