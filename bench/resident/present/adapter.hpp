// The kit normally chains Post to a GPU timeline. This backend must be
// paired with the poll-before-Post presenter change in this directory.
#pragma once
#include "commands.hpp"
#include <atomic>
#include <optional>
#include <semaphore>
#include <thread>

namespace zr::present {
class Adapter {
    enum class State { Idle, Running, Finished, Publishing, Failed };
public:
    using Lock=xe::ui::vulkan::VulkanDevice::Queue::Acquisition;
    using TryLock=std::function<std::optional<Lock>()>;
    using Process=int(*)(remote_handle64,int,int,const int*,int,int*,int);
#ifdef RESIDENT_HOST_ONLY
    static constexpr Process native=nullptr;
#else
    static constexpr Process native=&resident_process;
#endif
    struct Stats {
        uint64_t batches{},cold{},claims{},completed{};
        uint64_t fence_ns{},rpc_ns{},process_ns{},observed_ns{},publish_ns{};
        uint64_t waits{},rpc{},notice{},publication{},acquires{},publish_calls{};
    } stats;
private:
    Commands gpu;
    remote_handle64 remote;
    int mode;
    TryLock attempt;
    Process process;
    Leases pool;
    std::atomic<State> state{State::Idle};
    std::atomic<bool> stopped{false};
    std::counting_semaphore<2> wake{0};
    std::thread worker;
    struct Timing {uint64_t begin,fence,done;};
    Timing timing{};
    uint64_t publish_start{};
    bool fatal=false;
    bool integrated=false;

    // The worker owns no queue. It waits for prior Vulkan writes to retire,
    // then synchronously invokes the DSP. This is the only writer of timing.
    void run(){
        for(;;){
            wake.acquire();
            if(stopped.load())return;
            uint64_t t=now();
            VkResult rc=gpu.wait();
            uint64_t u=now();
            const auto& b=pool.last;
            int stamps[11]{};
            int e=rc==VK_SUCCESS?process(remote,b.sequence,mode,b.order.data(),b.parts+1,stamps,11):-1;
            timing={t,u,now()};
            if(e)fprintf(stderr,"failed generation wait=%d process=%d\n",int(rc),e);
            state.store(e?State::Failed:State::Finished,std::memory_order_release);
        }
    }
    void complete(){
        pool.publish(!integrated);
        ++stats.completed;
        stats.waits+=stats.fence_ns;
        stats.rpc+=stats.rpc_ns;
        stats.notice+=stats.observed_ns;
        stats.publication+=stats.publish_ns;
        state=State::Idle;
    }
    // Called by the sole owner of the presenter callbacks. No work on an
    // unrelated queue is made to wait for the DSP. There is no CPU readback.
    void advance(){
        if(state.load(std::memory_order_acquire)==State::Finished){
            uint64_t t=now();
            if(!integrated){
                auto lock=attempt();
                if(!lock)return;
                check(lock->queue()==gpu.g.queue,"unexpected publication queue");
                t=now();
                gpu.publish(pool.last);
                gpu.submit();
                ++stats.publish_calls;
                publish_start=t;
            }
            stats.fence_ns=timing.fence-timing.begin;
            stats.rpc_ns=timing.done-timing.fence;
            stats.process_ns=timing.done-timing.begin;
            stats.observed_ns=t-timing.done;
            if(integrated){
                stats.publish_ns=0;
                complete();
                return;
            }
            state=State::Publishing;
        }
        if(state==State::Publishing && gpu.published()){
            stats.publish_ns=now()-publish_start;
            complete();
        }
    }
    static bool refuse(Result& result,Stage why){
        result.failure_stage=why;
        return false;
    }
    void identify(uint32_t s,Result& result)const{
        const auto& frame=gpu.linear.slots[Planes::sources+s];
        result.image=frame.image;result.view=frame.view;result.extent={frame.width,frame.height};
        result.synthetic_index=s;
        result.pool_occupancy=pool.occupied;result.pool_high_water=pool.peak;
        result.submit_time_ns=pool.slots[s].submitted;
        result.submission_accepted=true;
        // No signal point. A live Post must be gated by poll() too.
    }
public:
    Adapter(Gpu& g,Linear& images,remote_handle64 h,int variant,VkFormat format,
            TryLock gate,Process callback=native):
        gpu(g,images),remote(h),mode(variant),attempt(std::move(gate)),process(callback){
        check(h && variant>=10 && variant<=latest_mode && attempt && process,"presenter arguments");
        pool.geometry=images.geometry;
        gpu.init(format);
        worker=std::thread([this]{run();});
    }
    Adapter(const Adapter&)=delete;
    ~Adapter(){shutdown();}
    // Optional contract with a cooperating Post callback on the same
    // queue. Poll now means the DSP finished. The first sampling command
    // must include the acquire below. No other consumer may sample first.
    void integrate_post(){
        check(healthy() && !stats.batches && state==State::Idle,"late Post integration");
        integrated=true;
    }
    uint32_t acquire_for_post(VkCommandBuffer cmd,VkImage image){
        check(integrated && cmd && image,"Post acquire contract");
        for(uint32_t s=0;s<capacity;s++){
            int i=Planes::sources+s;
            if(gpu.linear.slots[i].image!=image)continue;
            auto& v=pool.slots[s];
            check(v.held && v.produced && v.observed,"unobserved Post acquire");
            if(v.readable_now)return capacity;
            gpu.acquire(cmd,i);
            return s;
        }
        throw std::runtime_error("unknown Post acquire image");
    }
    // Recording can be abandoned. Commit only after a successful submit,
    // even if exporting the fence for a later consumer subsequently fails.
    void acquired_by_post(uint32_t s)noexcept{
        if(s<capacity){
            pool.slots[s].readable_now=true;
            ++stats.acquires;
        }
    }
    // The owner stops callbacks and drains all downstream consumers first.
    // Only teardown can block. Commands and the RPC handle must outlive run().
    void shutdown(){
        if(stopped.exchange(true))return;
        wake.release();
        worker.join();
        if(gpu.submitted && gpu.wait()!=VK_SUCCESS)fatal=true;
    }
    bool failed()const noexcept{return fatal || state==State::Failed;}
    bool healthy()const{return !stopped && !failed();}
    Stats statistics()const noexcept{return stats;}
    uint32_t occupied()const{return pool.occupied;}
    bool generate(const Request& q,Result& result)noexcept {
        const auto t=now();
        result={};
        if(!healthy())return refuse(result,Stage::kAdapter);
        try{
            Batch b{};
            bool reuse=false;
            Stage reason=pool.plan(q,state!=State::Idle,b,reuse);
            if(reason!=Stage::kNone)return refuse(result,reason);
            uint64_t start=now();
            if(reuse){
                if(q.queue_commit_allowed && !q.queue_commit_allowed())
                    return refuse(result,Stage::kPreparationYield);
            }else{
                gpu.capture(b,pool);
                const uint64_t before=now();
                auto lock=attempt();
                start=now();
                result.queue_wait_ns=start-before;
                if(!lock)return refuse(result,Stage::kQueueBusy);
                check(lock->queue()==gpu.g.queue,"unexpected capture queue");
                reason=gpu.submit(&q);
                if(reason!=Stage::kNone)return refuse(result,reason);
                result.submission_accepted=true;
                lock.reset();
                pool.start(b);
                stats.batches++;
                stats.cold+=!b.sequence;
            }
            const uint32_t s=b.slot(q.frame_index);
            pool.claim(s,start);
            if(!reuse){
                state=State::Running;
                wake.release();
            }
            stats.claims++;
            identify(s,result);
            result.setup_ns=start-t-result.queue_wait_ns;
            result.submit_host_ns=now()-start;
            result.total_ns=now()-t;
            return true;
        }catch(const std::exception& e){
            fatal=true;
            fprintf(stderr,"capture error %s\n",e.what());
            return refuse(result,Stage::kRecord);
        }
    }
    bool poll(uint32_t s,Result& result,bool& ready)noexcept {
        result={};ready=false;
        if(!healthy())return refuse(result,Stage::kAdapter);
        if(s>=capacity || !pool.slots[s].held)return refuse(result,Stage::kRequestValidation);
        try{
            if(!pool.slots[s].produced)advance();
            if(!healthy())return refuse(result,Stage::kAdapter);
            if(!pool.slots[s].produced)return true;
            identify(s,result);
            result.submit_to_ready_ns=now()-result.submit_time_ns;
            pool.slots[s].observed=ready=true;
            return true;
        }catch(const std::exception& e){
            fatal=true;
            fprintf(stderr,"publication error %s\n",e.what());
            return refuse(result,Stage::kQueueSubmit);
        }
    }
    bool release(uint32_t s){return pool.release(s);}
    Host::GenerationCallback generation(){
        return [this](const Request& q,Result& result){return generate(q,result);};
    }
    Host::GenerationPollCallback polling(){
        return [this](uint32_t s,Result& result,bool& ready){return poll(s,result,ready);};
    }
    Host::SyntheticReleaseCallback releasing(){
        return [this](uint32_t s){if(!release(s))fatal=true;};
    }
    Host::GenerationShutdownCallback stopping(){
        return [this]{shutdown();};
    }
};
} // namespace zr::present
