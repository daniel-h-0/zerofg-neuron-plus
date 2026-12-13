// Explicit, separate GPU control for the private scheduler benchmark.
// This renderer is never constructed in a Hexagon session.
#pragma once
#include "../producer.hpp"

namespace zr::present::surface {
class Control {
    Gpu& g;
    Device& device;
    VkCommandPool pool{};
    struct Entry {
        VkCommandBuffer cmd{};
        zerofg::Image frame{};
        VkSemaphore done{};
        Result accepted{};
        uint64_t value{};
        bool held{};
    };
    static constexpr uint32_t n=Host::kSyntheticPoolSize;
    Entry slots[n]{};
    std::unique_ptr<zerofg::Interpolator> renderer;
    PFN_vkDestroySemaphore destroy{};
    PFN_vkGetSemaphoreCounterValue counter{};
    bool fatal=false;
    static zerofg::Image source(VkImage image,VkImageView view,uint64_t id){
        zerofg::Image r{};
        r.image=image;r.view=view;r.format=packed;r.width=W;r.height=H;
        r.usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        r.layout=readable;r.creation_facts_known=true;r.sequence=id;
        return r;
    }
    static bool refuse(Result& r,Stage reason){r.failure_stage=reason;return false;}
public:
    uint64_t pairs{},cold{},last_a{},last_b{};
    Control(Gpu& gpu,Device& d):g(gpu),device(d){}
    void init(zerofg::CreateInfo info){
        auto create=proc<PFN_vkCreateSemaphore>(g,"vkCreateSemaphore");
        destroy=proc<PFN_vkDestroySemaphore>(g,"vkDestroySemaphore");
        counter=proc<PFN_vkGetSemaphoreCounterValue>(g,"vkGetSemaphoreCounterValue");
        info.frame_context_count=n;
        renderer=zerofg::Interpolator::Create(info);
        check(renderer && renderer->Resize(W,H,packed,g.format)==zerofg::Status::kSuccess,
              "GPU control initialization");
        VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pc.queueFamilyIndex=g.family;pc.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        VK(g.vkCreateCommandPool(g.device,&pc,nullptr,&pool));
        g.begin();
        for(auto& s:slots){
            VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
            ai.commandPool=pool;ai.commandBufferCount=1;
            VK(g.vkAllocateCommandBuffers(g.device,&ai,&s.cmd));
            VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
            type.semaphoreType=VK_SEMAPHORE_TYPE_TIMELINE;
            VkSemaphoreCreateInfo ci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,&type};
            VK(create(g.device,&ci,nullptr,&s.done));
            s.frame=g.image(W,H);
            transition(g,g.cmd,s.frame.image,s.frame.layout,readable);
            s.frame.layout=readable;
        }
        g.submit();
    }
    ~Control(){
        if(pool)g.vkDestroyCommandPool(g.device,pool,nullptr);
        for(auto& s:slots)if(s.done)destroy(g.device,s.done,nullptr);
    }
    bool generate(const Request& q,Result& result){
        const auto t=now();result={};
        if(fatal || !valid(q,{W,H}))return refuse(result,Stage::kRequestValidation);
        uint32_t index=0;
        while(index<n && slots[index].held)++index;
        if(index==n)return refuse(result,Stage::kSyntheticPool);
        auto& s=slots[index];
        try{
            auto lock=device.TryAcquireQueue(g.family,0);
            if(!lock)return refuse(result,Stage::kQueueBusy);
            if(!q.queue_commit_allowed())return refuse(result,Stage::kPreparationYield);
            auto a=source(q.previous_image,q.previous_view,q.previous_source_id);
            auto b=source(q.current_image,q.current_view,q.current_source_id);
            VK(g.vkResetCommandBuffer(s.cmd,0));
            VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            VK(g.vkBeginCommandBuffer(s.cmd,&bi));
            auto rc=renderer->Interpolate(s.cmd,index,a,b,q.phase,s.frame);
            check(rc==zerofg::Status::kSuccess,"GPU control generation");
            VK(g.vkEndCommandBuffer(s.cmd));
            VkPipelineStageFlags mask[2]={VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT};
            VkTimelineSemaphoreSubmitInfo tl{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
            VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO,&tl};
            tl.waitSemaphoreValueCount=si.waitSemaphoreCount=q.input_wait_count;
            tl.pWaitSemaphoreValues=q.input_wait_values.data();
            si.pWaitSemaphores=q.input_wait_semaphores.data();si.pWaitDstStageMask=mask;
            si.commandBufferCount=1;si.pCommandBuffers=&s.cmd;
            si.signalSemaphoreCount=tl.signalSemaphoreValueCount=1;
            si.pSignalSemaphores=&s.done;
            ++s.value;tl.pSignalSemaphoreValues=&s.value;
            result.submit_time_ns=now();
            check(q.queue_commit_allowed(),"revoked GPU control recording");
            VK(g.vkQueueSubmit(lock->queue(),1,&si,{}));
            result.submit_host_ns=now()-result.submit_time_ns;
            result.setup_ns=result.submit_time_ns-t;
            result.submission_accepted=s.held=true;
            result.synthetic_index=index;
            result.image=s.frame.image;result.view=s.frame.view;result.extent={W,H};
            result.signal_value=s.value;
            result.completion_semaphore=s.done;result.completion_per_context=true;
            s.accepted=result;
            if(last_a!=a.sequence || last_b!=b.sequence){
                ++pairs;cold+=last_b!=a.sequence;
                last_a=a.sequence;last_b=b.sequence;
            }
            return true;
        }catch(const std::exception& e){
            fprintf(stderr,"control error %s\n",e.what());fatal=true;
            return refuse(result,Stage::kRecord);
        }
    }
    bool poll(uint32_t i,Result& result,bool& ready){
        ready=false;
        if(i>=n || !slots[i].held)return false;
        auto& s=slots[i];uint64_t value=0;
        if(counter(g.device,s.done,&value)!=VK_SUCCESS)return false;
        if(value>=s.value){
            ready=true;result=s.accepted;
            result.submit_to_ready_ns=now()-result.submit_time_ns;
        }
        return true;
    }
    bool release(uint32_t i){
        if(i>=n || !slots[i].held)return false;
        slots[i].held=false;
        return true;
    }
};
} // namespace zr::present::surface
