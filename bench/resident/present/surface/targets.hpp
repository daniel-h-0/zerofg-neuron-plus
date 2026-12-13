// Forward the presenter test's single Vulkan queue unchanged. The egress
// thread is the sole writer. Inspect only after presenter teardown.
#pragma once
#include "../producer.hpp"

namespace zr::present::surface {
struct Target {
    uint64_t start,end,desired;
    uint32_t id;
};
struct Targets {
    std::array<Target,8192> entries{};
    uint32_t count{};
    bool failed{};
    PFN_vkGetInstanceProcAddr instance;
    PFN_vkGetDeviceProcAddr device;
    PFN_vkQueuePresentKHR present;
    inline static Targets* self=nullptr;
    explicit Targets(Gpu& g):instance(g.vkGetInstanceProcAddr){
        device=PFN_vkGetDeviceProcAddr(instance(g.instance,"vkGetDeviceProcAddr"));
        check(device && !self,"queue observer");
        present=PFN_vkQueuePresentKHR(device(g.device,"vkQueuePresentKHR"));
        check(bool(present),"queue function");
        self=this;
    }
    ~Targets(){self=nullptr;}
    static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL get(VkInstance h,const char* name){
        if(h && !strcmp(name,"vkGetDeviceProcAddr"))return PFN_vkVoidFunction(get_device);
        return self->instance(h,name);
    }
    static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL get_device(VkDevice d,const char* name){
        if(!strcmp(name,"vkQueuePresentKHR"))return PFN_vkVoidFunction(record);
        return self->device(d,name);
    }
    static VKAPI_ATTR VkResult VKAPI_CALL record(VkQueue queue,const VkPresentInfoKHR* info){
        auto& log=*self;
        Target t{};
        for(auto* p=static_cast<const VkBaseInStructure*>(info->pNext);p;p=p->pNext){
            if(p->sType!=VK_STRUCTURE_TYPE_PRESENT_TIMES_INFO_GOOGLE)continue;
            auto& times=*reinterpret_cast<const VkPresentTimesInfoGOOGLE*>(p);
            if(times.swapchainCount==1 && times.pTimes){
                t.id=times.pTimes[0].presentID;
                t.desired=times.pTimes[0].desiredPresentTime;
            }else log.failed=true;
        }
        t.start=now();
        auto result=log.present(queue,info);
        t.end=now();
        if((result==VK_SUCCESS || result==VK_SUBOPTIMAL_KHR) && info->swapchainCount==1 &&
           log.count<log.entries.size())log.entries[log.count++]=t;
        else log.failed=true;
        return result;
    }
};
} // namespace zr::present::surface
