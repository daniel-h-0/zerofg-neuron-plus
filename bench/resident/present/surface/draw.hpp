// Minimal Post consumer for the offscreen scheduler exercise. It samples
// both actual kit residency images and the generator's linear views.
#pragma once
#include "window.hpp"
#include <map>

namespace zr::present::surface {
struct Draw {
    static constexpr unsigned N=Host::kFinalOutputPoolSize;
    Gpu& g;
    Device& device;
#define ZR_PROC(name) PFN_vk##name name=proc<PFN_vk##name>(g,"vk" #name)
    ZR_PROC(CreateRenderPass);
    ZR_PROC(CreateGraphicsPipelines);
    ZR_PROC(CreateSampler);
    ZR_PROC(CreateFramebuffer);
    ZR_PROC(CreateSemaphore);
    ZR_PROC(DestroySemaphore);
    ZR_PROC(GetSemaphoreFdKHR);
    ZR_PROC(CmdBeginRenderPass);
    ZR_PROC(CmdDraw);
    ZR_PROC(CmdEndRenderPass);
    ZR_PROC(DestroyFramebuffer);
    ZR_PROC(DestroySampler);
    ZR_PROC(DestroyRenderPass);
#undef ZR_PROC
    VkPipeline program{};
    VkRenderPass pass{};
    VkShaderModule vertex{},fragment{};
    VkDescriptorSetLayout ds{};
    VkPipelineLayout pipeline_layout{};
    VkSampler sampler{};
    VkDescriptorPool descriptors{};
    VkCommandPool pool{};
    struct Slot {
        VkCommandBuffer cmd{};
        VkDescriptorSet set{};
        VkFramebuffer fb{};
        VkImageView view{};
        VkSemaphore sem{},timeline{};
        uint64_t point{};
        bool pending{};
    }slots[N]{};
    std::map<VkImage,VkImageView> views;
    Draw(Gpu& g,Device& d):g(g),device(d){}
    void shader(const uint32_t* code,size_t size,VkShaderModule& module){
        VkShaderModuleCreateInfo c{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        c.pCode=code;c.codeSize=size;
        VK(g.vkCreateShaderModule(g.device,&c,nullptr,&module));
    }
    void init(){
        static const uint32_t vs[]=
#include "vert.h"
        ;
        static const uint32_t fs[]=
#include "frag.h"
        ;
        shader(vs,sizeof(vs),vertex);
        shader(fs,sizeof(fs),fragment);
        VkSamplerCreateInfo sp{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sp.addressModeU=sp.addressModeV=sp.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        VK(CreateSampler(g.device,&sp,nullptr,&sampler));
        const VkDescriptorType type=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        VkDescriptorSetLayoutBinding binding{0,type,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
        VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        li.bindingCount=1;li.pBindings=&binding;
        VK(g.vkCreateDescriptorSetLayout(g.device,&li,nullptr,&ds));
        VkPushConstantRange tag{VK_SHADER_STAGE_FRAGMENT_BIT,0,4};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount=1;pl.pSetLayouts=&ds;pl.pushConstantRangeCount=1;pl.pPushConstantRanges=&tag;
        VK(g.vkCreatePipelineLayout(g.device,&pl,nullptr,&pipeline_layout));
        VkAttachmentDescription color{};
        color.format=g.format;color.samples=VK_SAMPLE_COUNT_1_BIT;
        color.loadOp=color.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        color.storeOp=VK_ATTACHMENT_STORE_OP_STORE;color.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
        color.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;color.finalLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        VkAttachmentReference out{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};
        sub.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount=1;sub.pColorAttachments=&out;
        VkSubpassDependency dep{0,VK_SUBPASS_EXTERNAL,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT,0};
        VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rp.attachmentCount=1;rp.pAttachments=&color;
        rp.subpassCount=1;rp.pSubpasses=&sub;rp.dependencyCount=1;rp.pDependencies=&dep;
        VK(CreateRenderPass(g.device,&rp,nullptr,&pass));
        VkPipelineShaderStageCreateInfo stage[2]{};
        for(int i=0;i<2;i++){
            stage[i].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stage[i].stage=i?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT;
            stage[i].module=i?fragment:vertex;
            stage[i].pName="main";
        }
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkViewport bounds{0,0,W,H,0,1};
        VkRect2D rect{{0,0},{W,H}};
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount=vp.scissorCount=1;vp.pViewports=&bounds;vp.pScissors=&rect;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.lineWidth=1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState blend{};
        blend.colorWriteMask=15;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount=1;cb.pAttachments=&blend;
        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gp.stageCount=2;gp.pStages=stage;gp.pVertexInputState=&vi;gp.pInputAssemblyState=&assembly;
        gp.pViewportState=&vp;gp.pRasterizationState=&raster;gp.pMultisampleState=&ms;gp.pColorBlendState=&cb;
        gp.layout=pipeline_layout;gp.renderPass=pass;
        VK(CreateGraphicsPipelines(g.device,{},1,&gp,nullptr,&program));
        VkDescriptorPoolSize n{type,N};
        VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dp.maxSets=N;dp.poolSizeCount=1;dp.pPoolSizes=&n;
        VK(g.vkCreateDescriptorPool(g.device,&dp,nullptr,&descriptors));
        VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pc.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;pc.queueFamilyIndex=g.family;
        VK(g.vkCreateCommandPool(g.device,&pc,nullptr,&pool));
        for(auto& s:slots){
            VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
            ai.commandPool=pool;ai.commandBufferCount=1;
            VK(g.vkAllocateCommandBuffers(g.device,&ai,&s.cmd));
            VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            sa.descriptorPool=descriptors;sa.descriptorSetCount=1;sa.pSetLayouts=&ds;
            VK(g.vkAllocateDescriptorSets(g.device,&sa,&s.set));
            VkExportSemaphoreCreateInfo exportable{VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO};
            exportable.handleTypes=VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT;
            VkSemaphoreCreateInfo ci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,&exportable};
            VK(CreateSemaphore(g.device,&ci,nullptr,&s.sem));
            VkSemaphoreTypeCreateInfo timeline{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
            timeline.semaphoreType=VK_SEMAPHORE_TYPE_TIMELINE;
            ci.pNext=&timeline;
            VK(CreateSemaphore(g.device,&ci,nullptr,&s.timeline));
        }
    }
    template<class Backend>
    void send(const Host::PostProcessRequest& q,Host::PostProcessResult& r,uint32_t token,Backend* adapter){
        check(q.final_output_index<N && q.final_output_format==g.format &&
              q.final_output_extent.width==W && q.final_output_extent.height==H &&
              q.candidate_storage_extent.width==W && q.candidate_storage_extent.height==H &&
              q.candidate_layout==readable && q.candidate_image && q.final_output_view,"Post dimensions");
        Slot& s=slots[q.final_output_index];
        check(!s.pending,"Post reuse before release");
        auto& view=views[q.candidate_image];
        if(!view){
            VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            vi.format=q.candidate_is_synthetic?g.format:packed;
            vi.image=q.candidate_image;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;
            vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            VK(g.vkCreateImageView(g.device,&vi,nullptr,&view));
        }
        if(!s.fb){
            VkFramebufferCreateInfo f{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            f.renderPass=pass;f.attachmentCount=1;f.pAttachments=&q.final_output_view;
            f.width=W;f.height=H;f.layers=1;
            VK(CreateFramebuffer(g.device,&f,nullptr,&s.fb));
            s.view=q.final_output_view;
        }
        check(s.view==q.final_output_view,"final slot changed");
        VkDescriptorImageInfo ii{sampler,view,readable};
        VkWriteDescriptorSet wd{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        wd.dstSet=s.set;wd.descriptorCount=1;
        wd.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;wd.pImageInfo=&ii;
        g.vkUpdateDescriptorSets(g.device,1,&wd,0,nullptr);
        VK(g.vkResetCommandBuffer(s.cmd,0));
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VK(g.vkBeginCommandBuffer(s.cmd,&bi));
        const uint32_t acquired=adapter?adapter->acquire_for_post(s.cmd,q.candidate_image):capacity;
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        begin.renderPass=pass;begin.framebuffer=s.fb;begin.renderArea.extent={W,H};
        CmdBeginRenderPass(s.cmd,&begin,VK_SUBPASS_CONTENTS_INLINE);
        g.vkCmdBindPipeline(s.cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,program);
        g.vkCmdBindDescriptorSets(s.cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline_layout,0,1,&s.set,0,nullptr);
        g.vkCmdPushConstants(s.cmd,pipeline_layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,4,&token);
        CmdDraw(s.cmd,3,1,0,0);
        CmdEndRenderPass(s.cmd);
        VK(g.vkEndCommandBuffer(s.cmd));
        VkSemaphore signals[2]={s.timeline,s.sem};
        uint64_t values[2]={++s.point,0};
        VkTimelineSemaphoreSubmitInfo tl{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
        VkPipelineStageFlags wait=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        VkSubmitInfo sub{VK_STRUCTURE_TYPE_SUBMIT_INFO,&tl};
        sub.commandBufferCount=1;sub.pCommandBuffers=&s.cmd;
        if(q.candidate_wait_semaphore){
            tl.waitSemaphoreValueCount=sub.waitSemaphoreCount=1;
            tl.pWaitSemaphoreValues=&q.candidate_wait_value;
            sub.pWaitSemaphores=&q.candidate_wait_semaphore;sub.pWaitDstStageMask=&wait;
            r.input_has_wait=true;
        }
        tl.signalSemaphoreValueCount=sub.signalSemaphoreCount=2;
        tl.pSignalSemaphoreValues=values;sub.pSignalSemaphores=signals;
        r.submit_request_ns=now();
        {
            auto lock=device.AcquireQueue(g.family,0);
            check(lock.queue()==g.queue,"unexpected Post queue");
            r.submit_time_ns=now();
            r.queue_wait_ns=r.submit_time_ns-r.submit_request_ns;
            VK(g.vkQueueSubmit(lock.queue(),1,&sub,{}));
            if(adapter)adapter->acquired_by_post(acquired);
        }
        r.submit_host_ns=now()-r.submit_time_ns;
        r.submission_accepted=s.pending=true;
        r.completion_per_slot=true;
        r.completion_semaphore=s.timeline;r.signal_value=s.point;
        VkSemaphoreGetFdInfoKHR fd{VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR};
        fd.semaphore=s.sem;fd.handleType=VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT;
        uint64_t before=now();
        VK(GetSemaphoreFdKHR(g.device,&fd,&r.acquire_fence_fd));
        r.export_host_ns=now()-before;
        r.acquire_fence_exported=true;
    }
    bool released(uint32_t index){
        if(index>=N || !slots[index].pending)return false;
        slots[index].pending=false;
        return true;
    }
    ~Draw(){
        if(pool)g.vkDestroyCommandPool(g.device,pool,nullptr);
        if(descriptors)g.vkDestroyDescriptorPool(g.device,descriptors,nullptr);
        for(auto& s:slots){
            if(s.timeline)DestroySemaphore(g.device,s.timeline,nullptr);
            if(s.sem)DestroySemaphore(g.device,s.sem,nullptr);
            if(s.fb)DestroyFramebuffer(g.device,s.fb,nullptr);
        }
        for(const auto& item:views)
            if(item.second)g.vkDestroyImageView(g.device,item.second,nullptr);
        if(program)g.vkDestroyPipeline(g.device,program,nullptr);
        if(pass)DestroyRenderPass(g.device,pass,nullptr);
        if(pipeline_layout)g.vkDestroyPipelineLayout(g.device,pipeline_layout,nullptr);
        if(ds)g.vkDestroyDescriptorSetLayout(g.device,ds,nullptr);
        if(sampler)DestroySampler(g.device,sampler,nullptr);
        if(vertex)g.vkDestroyShaderModule(g.device,vertex,nullptr);
        if(fragment)g.vkDestroyShaderModule(g.device,fragment,nullptr);
    }
};
} // namespace zr::present::surface
