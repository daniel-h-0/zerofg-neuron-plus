// Offscreen kit contract exercise. The mock producer uses the two real
// timeline configurations, a real Vulkan queue and both residency formats.
// Nothing here creates a display or calls the presenter's scheduler.
#pragma once
#include "kit.hpp"
#include "../adaptive/pipeline.h"
#include <fstream>
#include <memory>

namespace zr::present {
using Bytes=std::vector<uint8_t>;
// Replay side only. Wrap the same instance and device under the upstream
// portable kit and contend for its real B:0 lock from a separate thread.
struct Wrapped {
    std::unique_ptr<Instance> instance;
    std::unique_ptr<Device> device;
    explicit Wrapped(Gpu& g,PFN_vkGetInstanceProcAddr get=nullptr){
        instance=Instance::Wrap(g.instance,get?get:g.vkGetInstanceProcAddr,VK_API_VERSION_1_3,false);
        check(bool(instance),"wrap host instance");
        Device::Description d{};
        d.instance=instance.get();
        d.physical_device=g.physical;d.device=g.device;
        d.queue_family=g.family;d.queues.push_back(g.queue);
        VkPhysicalDeviceProperties2 caps{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        g.vkGetPhysicalDeviceProperties2(g.physical,&caps);
        auto& limits=caps.properties.limits;
        d.properties={true,true,limits.maxImageDimension2D,limits.maxFramebufferWidth,
                      limits.maxFramebufferHeight};
        d.extensions.ext_KHR_swapchain=true;
        d.extensions.ext_ANDROID_external_memory_android_hardware_buffer=true;
        d.extensions.ext_KHR_external_semaphore_fd=true;
        d.extensions.ext_GOOGLE_display_timing=g.display_timing;
        device=Device::Wrap(d);
        check(bool(device),"wrap host device");
    }
};
struct Contention {
    std::binary_semaphore holding{0},finish{0};
    std::thread thread;
    explicit Contention(Device& device):thread([this,&device]{
        auto lock=device.AcquireQueue(device.queue_family_graphics_compute(),0);
        holding.release();
        finish.acquire();
    }){holding.acquire();}
    ~Contention(){finish.release();thread.join();}
};

struct Producer {
    Gpu& g;
    Linear& planes;
    Buffer io{};
    VkSemaphore sem[2]{};
    PFN_vkDestroySemaphore destroy{};
    PFN_vkSignalSemaphore signal{};
    uint64_t epoch{};
    Request pending{};
    zerofg::Image image[samples];
    Bytes source;
    VkFormat format;
    int factor,steps;
    Producer(Gpu& gpu,Linear& linear,VkFormat f,int mult):
        g(gpu),planes(linear),source(33*bytes),format(f),factor(mult),steps(32/mult){}
    ~Producer(){
        if(pending.input_wait_count)resolve();
        // This replay owns g. A failed assertion can unwind after an empty
        // producer submit but before the adapter ever waited its semaphore.
        if(destroy)g.vkDeviceWaitIdle(g.device);
        if(destroy)for(auto s:sem)if(s)destroy(g.device,s,nullptr);
    }
    void init(const char* clip){
        std::ifstream file(clip,std::ios::ate|std::ios::binary);
        check(file && file.tellg()==std::streamoff(source.size()),"presenter stream size");
        file.seekg(0);
        check(bool(file.read((char*)source.data(),source.size())),"presenter stream");
        auto create=proc<PFN_vkCreateSemaphore>(g,"vkCreateSemaphore");
        destroy=proc<PFN_vkDestroySemaphore>(g,"vkDestroySemaphore");
        signal=proc<PFN_vkSignalSemaphore>(g,"vkSignalSemaphore");
        VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
        type.semaphoreType=VK_SEMAPHORE_TYPE_TIMELINE;
        VkSemaphoreCreateInfo ci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,&type};
        for(auto& s:sem)VK(create(g.device,&ci,nullptr,&s));
        io=g.buffer(outputs*bytes);
        for(int i=0;i<=steps;i++){
            const auto* raw=real(i);
            if(format==packed){
                auto expand=[](uint32_t c){return (c*1023+127)/255;};
                for(int k=0;k<bytes;k+=4){
                    check(raw[k+3]==255,"packed source requires opaque alpha");
                    uint32_t bits=expand(raw[k])|(expand(raw[k+1])<<10)|(expand(raw[k+2])<<20)|(3u<<30);
                    memcpy(io.data+k,&bits,4);
                }
            }else memcpy(io.data,raw,bytes);
            g.begin();
            image[i]=g.image(W,H,format,false);
            g.copy(image[i].image,W,H,io,0,true);
            transition(g,g.cmd,image[i].image,VK_IMAGE_LAYOUT_GENERAL,readable);
            g.submit();
        }
    }
    const uint8_t* real(int slot)const{return source.data()+slot*factor*bytes;}
    Request make(int slot,bool two,uint64_t base){
        Request q{};
        q.previous_source_id=base+slot;
        q.current_source_id=base+slot+1;
        q.previous_image=image[slot].image;
        q.previous_view=image[slot].view;
        q.current_image=image[slot+1].image;
        q.current_view=image[slot+1].view;
        q.extent=q.source_physical_extent={W,H};
        q.frame_count=factor;
        q.input_wait_count=two?2:1;
        epoch+=2;
        q.input_wait_semaphores[0]=sem[0];q.input_wait_values[0]=epoch;
        if(two){
            q.input_wait_semaphores[1]=sem[1];q.input_wait_values[1]=epoch-1;
        }
        q.queue_commit_allowed=[](){return true;};
        return q;
    }
    void issue(const Request& q,bool defer){
        if(defer){
            pending=q;
            return;
        }
        VkTimelineSemaphoreSubmitInfo points{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
        points.signalSemaphoreValueCount=q.input_wait_count;
        points.pSignalSemaphoreValues=q.input_wait_values.data();
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO,&points};
        si.signalSemaphoreCount=q.input_wait_count;si.pSignalSemaphores=q.input_wait_semaphores.data();
        VK(g.vkQueueSubmit(g.queue,1,&si,VK_NULL_HANDLE));
    }
    bool resolve()noexcept{
        bool ok=true;
        for(uint32_t i=0;i<pending.input_wait_count;i++){
            VkSemaphoreSignalInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO};
            info.semaphore=pending.input_wait_semaphores[i];
            info.value=pending.input_wait_values[i];
            if(signal(g.device,&info)!=VK_SUCCESS)ok=false;
        }
        pending.input_wait_count=0;
        return ok;
    }
    void check_inputs(int slot){
        const auto ids=Planes::order(slot);
        g.begin();
        for(int k=0;k<2;k++)planes.read(g,ids[k],io,k*bytes);
        g.hostRead();g.submit();
        for(int k=0;k<2;k++)if(memcmp(io.data+k*bytes,real(slot+k),bytes)){
            const auto* p=io.data+k*bytes;
            for(int j=0;j<bytes;j++)if(p[j]!=real(slot+k)[j]){
                fprintf(stderr,"converted pair=%d input=%d byte=%d expected=%u got=%u\n",
                        slot,k,j,real(slot+k)[j],p[j]);
                break;
            }
            throw std::runtime_error("input conversion");
        }
    }
    void check_outputs(const Result* r,Bytes& ref,bool held=false){
        g.begin();
        for(int k=0;k<factor-1;k++){
            auto image=r[k].image;
            transition(g,g.cmd,image,readable,VK_IMAGE_LAYOUT_GENERAL);
            g.copy(image,W,H,io,k*bytes,false);
            transition(g,g.cmd,image,VK_IMAGE_LAYOUT_GENERAL,readable);
        }
        g.hostRead();g.submit();
        if(held){
            // A second observation of a held slot checks ownership alone.
            check(!memcmp(ref.data(),io.data,ref.size()),"held slot overwritten");
            return;
        }
        uint64_t sum=0,changed=0,large=0;
        int peak=0;
        for(size_t i=0;i<ref.size();i+=4){
            int largest=0;
            for(int c=0;c<3;c++){
                int delta=diff(ref[i+c],io.data[i+c]);
                largest=std::max(largest,delta);sum+=delta;
            }
            check(io.data[i+3]==255,"missing published alpha");
            peak=std::max(peak,largest);changed+=largest>0;large+=largest>=32;
        }
        fprintf(stderr,"published numerical sum=%llu changed=%llu large=%llu peak=%d\n",
                (unsigned long long)sum,(unsigned long long)changed,(unsigned long long)large,peak);
        memcpy(ref.data(),io.data,ref.size());
    }
};
} // namespace zr::present
