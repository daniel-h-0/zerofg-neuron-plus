#pragma once
#include "producer.hpp"

namespace zr::present {
struct Delivered {
    Result frame[outputs]{};
    int n=0;
    Bytes reference;
    void retire(Host::SyntheticReleaseCallback& release){
        while(n)release(frame[--n].synthetic_index);
    }
};

inline void timestamp(Request& q,uint32_t phase){
    q.frame_index=phase;
    q.phase=float(phase)/q.frame_count;
}
inline void rejected(Host::GenerationCallback& generate,const Request& q,Stage expected){
    Result answer;
    check(!generate(q,answer) && answer.failure_stage==expected &&
          !answer.submission_accepted && answer.image==VK_NULL_HANDLE &&
          answer.synthetic_index==UINT32_MAX,"request rejection");
}
inline void invalid(Host::GenerationCallback& generate,const Request& q){
    Request bad=q;bad.frame_count=1;rejected(generate,bad,Stage::kRequestValidation);
    bad=q;bad.phase=0;rejected(generate,bad,Stage::kRequestValidation);
    bad=q;bad.current_image=bad.previous_image;rejected(generate,bad,Stage::kRequestValidation);
    bad=q;bad.source_physical_extent.width++;rejected(generate,bad,Stage::kRequestValidation);
    bad=q;bad.input_wait_count=2;bad.input_wait_semaphores.fill(q.input_wait_semaphores[0]);
    rejected(generate,bad,Stage::kRequestValidation);
    bad=q;bad.input_wait_count=0;rejected(generate,bad,Stage::kRequestValidation);
    bad=q;bad.input_wait_values[0]=0;rejected(generate,bad,Stage::kRequestValidation);
    bad=q;bad.queue_commit_allowed=[](){return false;};
    rejected(generate,bad,Stage::kPreparationYield);
}
inline std::atomic<bool> simulate_failure{};
inline int invoke(remote_handle64 h,int sequence,int mode,const int* order,int n,int* times,int size){
    if(simulate_failure.exchange(false))return -1;
    return resident_process(h,sequence,mode,order,n,times,size);
}

// The two queue waits must be honored before the DSP reads either image.
// Always fulfill every delayed signal, including on test assertion failure.
struct ReleaseSignal {
    Producer& source;
    ~ReleaseSignal(){if(source.pending.input_wait_count)source.resolve();}
};

inline void replay(remote_handle64 h,Planes& planes,const char* clip,VkFormat input,
                   int factor,int mode,int rounds,int verify,int pause_us){
    check(verify || rounds,"no presenter work");
    Gpu g;
    g.initialize(loadTurnip, true,false,6,true,true);
    Wrapped host(g);
    Kit kit(*host.device,h,planes,mode,input,invoke);
    auto& adapter=kit.callbacks();
    Producer src(g,kit.diagnostic_images(),input,factor);
    src.init(clip);
    auto generate=adapter.generation();
    auto poll=adapter.polling();
    auto release=adapter.releasing();
    auto shutdown=adapter.stopping();
    auto state=std::make_unique<State>();
    auto levels=std::make_unique<adaptive::Eighth[]>(2);
    int count=factor-1;
    Delivered prev{};
    puts("round,slot,source_bits,factor,waits,first,claims,polls,host_ns,total_ns,fence_ns,rpc_ns,observe_ns,publish_ns");
    for(int r=verify?-1:0;r<rounds;r++){
        const bool test=r<0;
        const int n=test?verify:src.steps;
        uint64_t base=uint64_t(r+2)*100;
        for(int i=0;i<n;i++){
            auto q=src.make(i,(i+r)%2!=0,base);
            int first=i%count;
            timestamp(q,first+1);
            if(test && !i){
                { Contention stall(*host.device);rejected(generate,q,Stage::kQueueBusy); }
                invalid(generate,q);
                check(adapter.occupied()==0 && adapter.stats.batches==0,"uncommitted work");
            }
            bool late=test && i<2;
            ReleaseSignal guard{src};
            src.issue(q,late);
            Delivered cur;
            int polls=0;
            uint64_t host_ns=0;
            const auto start=now();
            for(int k=0;k<count;k++){
                int index=(first+k)%count;
                timestamp(q,index+1);
                Result& out=cur.frame[index];
                const auto t=now();
                check(generate(q,out),"generation callback");
                host_ns+=now()-t;
                check(out.submission_accepted && out.image && out.view && out.extent.width==W &&
                      out.extent.height==H && out.synthetic_index<capacity &&
                      !out.completion_semaphore && !out.signal_value,"host polling contract");
                cur.n++;
                if(test && !k){
                    rejected(generate,q,Stage::kRequestValidation);
                    if(count>1){
                        Request again=q;
                        timestamp(again,1+(index+1)%count);
                        again.input_wait_values[0]++;
                        rejected(generate,again,Stage::kRequestValidation);
                        again=q;timestamp(again,1+(index+1)%count);
                        again.queue_commit_allowed=[](){return false;};
                        rejected(generate,again,Stage::kPreparationYield);
                    }
                    if(late){
                        Result snapshot;
                        bool ready=true;
                        check(poll(out.synthetic_index,snapshot,ready) && !ready &&
                              !snapshot.image && !adapter.release(out.synthetic_index),"premature output");
                        Request other=q;
                        other.previous_source_id+=50;other.current_source_id+=50;
                        rejected(generate,other,Stage::kQueueBusy);
                        check(src.resolve(),"producer host signal");
                    }
                }
            }
            if(test && !i){
                Contention stall(*host.device);
                // Leave time for the worker to finish. Publication still
                // cannot proceed without the installer's shared queue lock.
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                bool ready=true;Result snapshot;
                check(poll(cur.frame[0].synthetic_index,snapshot,ready) && !ready,"busy publish");
            }
            for(int k=count-1;k>=0;k--){
                auto& out=cur.frame[k];
                bool ready=false;
                while(!ready){
                    Result done;
                    uint64_t t=now();
                    check(poll(out.synthetic_index,done,ready),"poll callback");
                    polls++;host_ns+=now()-t;
                    check(now()-start<2000000000ull,"presenter timeout");
                    if(ready)check(done.image==out.image && done.view==out.view &&
                            done.synthetic_index==out.synthetic_index && done.submit_to_ready_ns,
                            "published identity");
                    else if(pause_us)std::this_thread::sleep_for(std::chrono::microseconds(pause_us));
                    else std::this_thread::yield();
                }
            }
            auto total=now()-start;
            const auto& z=adapter.stats;
            printf("%d,%d,%d,%d,%u,%d,%d,%d,%llu,%llu,%llu,%llu,%llu,%llu\n",r,i,
                input==packed?10:8,factor,q.input_wait_count,first+1,count,polls,
                (unsigned long long)host_ns,(unsigned long long)total,(unsigned long long)z.fence_ns,
                (unsigned long long)z.rpc_ns,(unsigned long long)z.observed_ns,(unsigned long long)z.publish_ns);
            if(test){
                if(adapter.occupied()+count>capacity){
                    Request next=q;
                    next.previous_source_id+=50;next.current_source_id+=50;
                    rejected(generate,next,Stage::kSyntheticPool);
                }
                src.check_inputs(i);
                cur.reference.resize(count*bytes);
                Job job{state.get(),src.real(i),src.real(i+1),cur.reference.data(),i,mode,2,false};
                adaptive::Work{job,levels.get(),count}.run();
                src.check_outputs(cur.frame,cur.reference);
                if(prev.n)src.check_outputs(prev.frame,prev.reference,true);
            }
            if(prev.n){
                uint32_t old=prev.frame[0].synthetic_index;
                prev.retire(release);
                check(!adapter.release(old),"double release");
                bool ready=true;Result orphan;
                check(!poll(old,orphan,ready) && !ready,"orphan poll");
            }
            prev=std::move(cur);
        }
        prev.retire(release);
        check(adapter.healthy() && !adapter.occupied(),"leaked lease");
    }
    const auto& z=adapter.stats;
    const uint64_t expected=verify+src.steps*rounds;
    check(z.batches==expected && z.completed==expected && z.claims==expected*count &&
          z.cold==uint64_t(rounds+(verify>0)),"batch accounting");
    fprintf(stderr,"presenter bits=%d batches=%llu cold=%llu frames=%llu verified=%d poll_us=%d\n",
        input==packed?10:8,(unsigned long long)expected,(unsigned long long)z.cold,
        (unsigned long long)z.claims,verify*count,pause_us);
    if(verify){
        // Deliberate RPC refusal after ingress. A failed batch must never
        // present a stale output, nor silently invoke GPU interpolation.
        auto q=src.make(0,true,50000);
        timestamp(q,1);src.issue(q,false);
        Result out,snapshot;
        simulate_failure=true;
        check(generate(q,out),"inject failure");
        auto start=now();
        bool ready=false;
        while(poll(out.synthetic_index,snapshot,ready)){
            check(!ready && now()-start<2000000000ull,"failed batch published");
            std::this_thread::yield();
        }
        check(!adapter.healthy() && !ready && !snapshot.image &&
              z.completed==expected,"unexpected fallback");
        rejected(generate,q,Stage::kAdapter);
        fprintf(stderr,"expected refusal verified\n");
    }
    shutdown();shutdown();
    VK(g.vkDeviceWaitIdle(g.device));
}
} // namespace zr::present
