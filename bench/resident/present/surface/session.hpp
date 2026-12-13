// Run the checked-out scheduler and main surface egress on a private reader.
// Slot contents are fixed throughout the run. Only the publication ids advance.
#pragma once
#include "draw.hpp"
#include "control.hpp"
#include "targets.hpp"
#include "zerofg_host/host.h"
#include "xenia/ui/vulkan/zerofg_config.h"
#include <deque>
#include <mutex>
#include <time.h>
#include <tuple>
#include <type_traits>

namespace zr::present::surface {
using Published=Host::IngressSourcePublication;
inline uint64_t process_cpu(){
    timespec clock{};
    check(clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&clock)==0,"process CPU time");
    return uint64_t(clock.tv_sec)*1000000000ull+clock.tv_nsec;
}
struct Mailbox {
    Producer& src;
    std::mutex mutex;
    std::deque<Published> queue;
    std::shared_ptr<int> lifetime=std::make_shared<int>(1);
    size_t peak{};
    std::vector<std::pair<uint64_t,uint64_t>> stamps;
    explicit Mailbox(Producer& s):src(s){stamps.reserve(2048);}
    int slot(uint64_t id)const{
        // Play the input forward and back. Each pair including reversal
        // is a valid temporal interpolation problem without a loop cut.
        int k=(id-1)%(2*src.steps);
        return k<=src.steps?k:2*src.steps-k;
    }
    void publish(const xe::SourcePublicationTelemetry& stamp){
        Published p{};
        p.mailbox_index=(stamp.source_id-1)%Host::kMailboxCount;
        p.content_width=W;p.content_height=H;
        p.display_aspect_ratio_x=16;p.display_aspect_ratio_y=9;
        p.is_8bpc=true;
        p.publication=stamp;
        p.image=src.image[slot(stamp.source_id)].image;
        p.extent={W,H};p.layout=readable;
        p.mailbox_acquisition=p.image_lifetime=lifetime;
        std::lock_guard guard(mutex);
        stamps.emplace_back(stamp.source_id,now());
        queue.push_back(std::move(p));
        peak=std::max(queue.size(),peak);
    }
    bool acquire(Published& p){
        std::lock_guard guard(mutex);
        if(queue.empty())return false;
        p=std::move(queue.front());queue.pop_front();
        xe::RecordSourceConsumedNew();
        return true;
    }
    bool available(){
        std::lock_guard guard(mutex);
        return queue.size()<Host::kMailboxCount;
    }
};
struct ImageId {
    uint64_t previous{},current{},submitted{},ready{};
    uint32_t index{},factor{};
    VkImage image{};
};
struct Post {
    ImageId frame;
    uint64_t order,submitted;
};
struct Traces {
    std::vector<Post> posts;
    std::map<VkImage,ImageId> gen;
    uint32_t generated{},published{},releases{},polls{},yields{},errors{},real{};
    Traces(){posts.reserve(4096);}
    void analyze(Window& window,const Targets& targets,Mailbox& input,int mode,bool gpu,uint64_t elapsed,uint32_t sources,
                 uint64_t uses,uint64_t cold,uint64_t stalls){
        check(!window.error && !errors,"consumer or callback error");
        auto state=std::make_unique<State>();
        auto levels=std::make_unique<adaptive::Eighth[]>(2);
        Bytes images(outputs*bytes);
        using Key=std::tuple<int,int,int>;
        std::map<Key,std::array<Sample,outputs>> expected;
        uint64_t last_order=0,last_arrival=0,synthetics=0,reals=0,repeated=0;
        // The scheduler may submit a real Post before the intermediate
        // synthetic ones. Presentation order is logical, tokens are unique.
        std::vector<bool> seen(posts.size());
        const auto& src=input.src;
        check(input.stamps.size()==sources,"input count");
        for(size_t i=0;i<input.stamps.size();i++){
            auto [id,time]=input.stamps[i];
            check(id==input.stamps[0].first+i && (!i || time>input.stamps[i-1].second),"input sequence");
        }
        check(!targets.failed && targets.count==window.received.size(),"present/reader count");
        size_t next=0;
        puts("token,order,arrival_ns,submitted_ns,ready_ns,post_ns,a,b,index,factor,sample_sum,sample_peak,truth_sum,truth_peak,input_ns,call_ns,return_ns,target_ns,image_ns");
        for(const auto& a:window.received){
            check(a.token && a.token<=posts.size() && !seen[a.token-1],"unknown or repeated Post token");
            const auto& p=posts[a.token-1];
            const auto& f=p.frame;
            const auto& target=targets.entries[next++];
            check((!target.id || target.id==p.order) && target.start>=p.submitted &&
                  target.start<=a.ns && target.start<=target.end,"present chronology");
            check(p.submitted && a.ns>=p.submitted && a.ns>=last_arrival,"invalid Post chronology");
            seen[a.token-1]=true;last_arrival=a.ns;
            if(last_order==p.order)++repeated;
            check(p.order>=last_order,"out-of-order output");
            last_order=p.order;
            Sample ref,truth;
            bool withheld=true;
            if(f.index){
                check(f.factor>=2 && f.factor<=outputs+1 && f.index<f.factor &&
                      f.previous && f.previous<f.current && f.submitted && f.submitted<=p.submitted &&
                      (gpu || (f.ready>=f.submitted && f.ready<=p.submitted)),"generation chronology");
                int i=input.slot(f.previous),j=input.slot(f.current);
                const int mid=(i*int(f.factor-f.index)+j*int(f.index))*src.factor;
                withheld=mid%f.factor==0;
                if(withheld)truth.take(src.source.data()+(mid/f.factor)*bytes,pitch);
                if(!gpu){
                    Key key{i,j,int(f.factor)};
                    auto it=expected.find(key);
                    if(it==expected.end()){
                        Job job{state.get(),src.real(i),src.real(j),images.data(),0,mode,2,false};
                        adaptive::Work{job,levels.get(),int(f.factor)-1}.run();
                        auto& result=expected[key];
                        for(unsigned k=0;k<f.factor-1;k++)result[k].take(images.data()+k*bytes,pitch);
                        it=expected.find(key);
                    }
                    ref=it->second[f.index-1];
                }
                synthetics++;
            }else{
                check(f.current,"empty real source id");
                ref.take(src.real(input.slot(f.current)),pitch);
                truth=ref;
                reals++;
            }
            int sum=0,peak=0,hidden_sum=0,hidden_peak=0;
            for(size_t i=0;i<ref.rgb.size();i++){
                int d=diff(ref.rgb[i],a.sample.rgb[i]);
                sum+=d;peak=std::max(peak,d);
                int e=diff(truth.rgb[i],a.sample.rgb[i]);
                hidden_sum+=e;hidden_peak=std::max(hidden_peak,e);
            }
            if(gpu && f.index)sum=peak=-1;
            if(!withheld)hidden_sum=hidden_peak=-1;
            const uint64_t publication=input.stamps.at(f.current-input.stamps.front().first).second;
            check(publication<=(f.index?f.submitted:p.submitted),"source publication order");
            printf("%u,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%u,%u,%d,%d,%d,%d,%llu,%llu,%llu,%llu,%lld\n",a.token,
                (unsigned long long)p.order,(unsigned long long)a.ns,(unsigned long long)f.submitted,
                (unsigned long long)f.ready,(unsigned long long)p.submitted,(unsigned long long)f.previous,
                (unsigned long long)f.current,f.index,f.factor,sum,peak,hidden_sum,hidden_peak,
                (unsigned long long)publication,(unsigned long long)target.start,(unsigned long long)target.end,
                (unsigned long long)target.desired,(long long)a.timestamp);
        }
        fprintf(stderr,"surface time=%llu inputs=%u peak=%zu stalls=%llu batches=%llu cold=%llu "
                "submitted=%u ready=%u released=%u polls=%u yields=%u posts=%zu realposts=%u "
                "received=%zu reals=%llu synthetic=%llu repeats=%llu\n",
                (unsigned long long)elapsed,sources,input.peak,(unsigned long long)stalls,
                (unsigned long long)uses,(unsigned long long)cold,generated,published,releases,
                polls,yields,posts.size(),real,window.received.size(),
                (unsigned long long)reals,(unsigned long long)synthetics,(unsigned long long)repeated);
        check(reals && synthetics && !repeated,"no mixed output or repeated frame");
    }
};
template<class Factory>
inline void run_session(const char* clip,int factor,int mode,int seconds,int hz,
                        bool gpu_control,Factory create){
    check(seconds>=1 && seconds<=15 && hz>=15 && hz<=120,"surface test bounds");
    zerofg_host::SetLogSink([](zerofg_host::LogLevel level,std::string_view message){
        fprintf(stderr,"kit %d %.*s\n",int(level),int(message.size()),message.data());
    });
    cvars::zerofg_mode="reallyzero";
    cvars::zerofg_frame_generation=true;
    cvars::zerofg_multiplier=factor;
    Gpu g;
    auto config=g.initialize(loadTurnip, true,false,6,true,true);
    auto targets=std::make_unique<Targets>(g);
    Wrapped host(g,Targets::get);
    auto& device=*host.device;
    Window window(g);
    window.open();
    auto binding=create(device);
    // A missing generator may only select the explicitly requested control.
    check(bool(binding)!=gpu_control,"surface session");
    auto* backend=[&](){
        if constexpr(std::is_same_v<typename decltype(binding)::element_type,Kit>)
            return binding?&binding->callbacks():nullptr;
        else return binding.get();
    }();
    std::unique_ptr<Control> control;
    Linear unused;
    if(gpu_control){
        control=std::make_unique<Control>(g,device);
        control->init(config);
    }
    fprintf(stderr,"renderer=%s\n",control?"turnip":"hexagon");
    auto* integrated=getenv("RESIDENT_POST_ACQUIRE")?backend:nullptr;
    if(integrated)integrated->integrate_post();
    // This replay only uploads immutable sources. It never reads the
    // adapter's private images through the separate producer diagnostic.
    Producer src(g,unused,packed,factor);
    src.init(clip);
    Mailbox input(src);
    auto stage=std::make_unique<Draw>(g,device);
    stage->init();
    Traces data;
    std::atomic<bool> pending{};
    auto presenter=Host::Create(&device,false,4000000,
        [&](Published& p){return input.acquire(p);},
        [](){return xe::ui::Presenter::GuestOutputPaintConfig{};},
        [&](const Request& q,Result& r){
            if(!(control?control->generate(q,r):backend->generate(q,r))){
                if(r.failure_stage==Stage::kPreparationYield || r.failure_stage==Stage::kQueueBusy ||
                   r.failure_stage==Stage::kSyntheticPool)++data.yields;
                else{
                    fprintf(stderr,"generation refused stage=%u frame=%u/%u\n",unsigned(r.failure_stage),
                            q.frame_index,q.frame_count);++data.errors;
                }
                return false;
            }
            ++data.generated;
            data.gen[r.image]={q.previous_source_id,q.current_source_id,r.submit_time_ns,0,
                               q.frame_index,q.frame_count,r.image};
            return true;
        },
        [&](uint32_t s,Result& result,bool& ready){
            ++data.polls;
            bool ok=control?control->poll(s,result,ready):backend->poll(s,result,ready);
            if(!ok)++data.errors;
            if(ok && ready){++data.published;data.gen.at(result.image).ready=now();}
            return ok;
        },
        [&](uint32_t s){
            if(!(control?control->release(s):backend->release(s)))++data.errors;
            else ++data.releases;
        },[&](){if(binding)backend->shutdown();},
        [&](const Host::PostProcessRequest& q,Host::PostProcessResult& r){
            try{
                ImageId frame{};
                if(q.candidate_is_synthetic){
                    frame=data.gen.at(q.candidate_image);
                    check((frame.ready && !q.candidate_wait_semaphore) ||
                          (control && q.candidate_wait_semaphore && q.candidate_wait_value),
                          "Post before observation");
                }else{
                    frame.current=q.source_id;
                    ++data.real;
                }
                auto token=uint32_t(data.posts.size()+1);
                stage->send(q,r,token,q.candidate_is_synthetic?integrated:nullptr);
                data.posts.push_back({frame,q.logical_sequence,r.submit_time_ns});
                return true;
            }catch(const std::exception& e){
                fprintf(stderr,"Post error %s\n",e.what());
                r.failure_stage=r.submission_accepted?Host::PostFailureStage::kAcquireFenceExport:
                                                   Host::PostFailureStage::kRequestValidation;
                ++data.errors;return false;
            }
        },
        [&](uint32_t s){if(!stage->released(s))++data.errors;},
        [&]{stage.reset();},
        [&](){return device.DrainZeroFGForTeardown();});
    check(bool(presenter),"create scheduler");
    presenter->SetMainSurfaceUIRequest([&](){pending=true;});
    check(presenter->Connect(window.window,{W,H},g.format,window.surface,1),"surface connect");
    uint64_t began=now(),accepted=0,stalls=0,initial_cpu=0;
    uint32_t sent=0;
    auto handoff=[&]{
        if(presenter->main_surface_handoff_pending())presenter->MainSurfaceReleasedByA();
        pending=false;
    };
    for(int i=0;i<(seconds+3)*hz;i++){
        auto due=began+uint64_t(i)*1000000000ull/hz;
        auto t=now();
        if(t<due)std::this_thread::sleep_for(std::chrono::nanoseconds(due-t));
        handoff();
        if(presenter->main_surface_reconnect_requested() || (accepted && !presenter->accepting()))break;
        if(accepted && sent>=unsigned(seconds*hz))break;
        xe::RecordGuestPresent();
        xe::RecordSourcePresent();
        if(!presenter->accepting()){
            presenter->TryActivateFromNativeSourceCadence();
            handoff();
            continue;
        }
        if(!accepted){
            accepted=now();initial_cpu=process_cpu();
            fprintf(stderr,"active after %d sources\n",i);
        }
        bool delayed=false;
        while(!input.available() && presenter->accepting() && now()<due+100000000ull){
            delayed=true;
            if(pending)handoff();
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
        stalls+=delayed;
        if(!input.available() || !presenter->accepting())break;
        auto telemetry=xe::PrepareSourcePublicationTelemetry();
        xe::CommitSourcePublicationTelemetry(telemetry,false);
        input.publish(telemetry);
        presenter->ClaimPublicationAuthority();
        presenter->PublicationCommitted();
        sent++;
    }
    const uint64_t elapsed=accepted?now()-accepted:0;
    if(!input.stamps.empty()){
        const uint64_t cpu=process_cpu()-initial_cpu;
        fprintf(stderr,"active first_id=%llu start_ns=%llu cpu_ns=%llu\n",
                (unsigned long long)input.stamps.front().first,(unsigned long long)accepted,
                (unsigned long long)cpu);
    }
    fprintf(stderr,"closing accepted=%u sent=%u reconnect=%d\n",int(bool(accepted)),sent,
            int(presenter->main_surface_reconnect_requested()));
    std::this_thread::sleep_for(std::chrono::milliseconds(75));
    presenter->BeginSurfaceDisconnect();
    // No concurrent producer commands. All immutable test inputs have been
    // uploaded before connection. Device B drains through the callback above.
    presenter->DestroySurfaceResourcesAfterSourceIdle();
    presenter.reset();
    window.drain();
    uint64_t uses=control?control->pairs:backend->statistics().batches;
    uint64_t cold=control?control->cold:backend->statistics().cold;
    if(binding){
        auto totals=backend->statistics();
        fprintf(stderr,"bridge integrated=%d completed=%llu fence_ns=%llu rpc_ns=%llu notice_ns=%llu "
                       "publish_ns=%llu publishes=%llu acquires=%llu\n",int(bool(integrated)),
                 (unsigned long long)totals.completed,(unsigned long long)totals.waits,
                 (unsigned long long)totals.rpc,(unsigned long long)totals.notice,
                 (unsigned long long)totals.publication,(unsigned long long)totals.publish_calls,
                 (unsigned long long)totals.acquires);
        check(uses==totals.completed && (integrated?!totals.publish_calls:totals.publish_calls==uses),
              "publication accounting");
    }
    data.analyze(window,*targets,input,mode,bool(control),elapsed,sent,uses,cold,stalls);
    check(sent==unsigned(seconds*hz),"surface stopped before source limit");
    if constexpr(!std::is_same_v<typename decltype(binding)::element_type,Kit>){
        check(backend->finish(),"generator close");
        bool ready=true;
        Result result{};
        check(!backend->poll(0,result,ready) && !ready && backend->finish(),
              "closed generator accepted work");
    }
}

#ifndef RESIDENT_HOST_ONLY
inline void session(remote_handle64 h,Planes* planes,const char* clip,int factor,int mode,
                    int seconds,int hz,Adapter::Process process=Adapter::native){
    check(bool(h)==bool(planes),"surface session");
    run_session(clip,factor,mode,seconds,hz,!planes,[&](Device& device)->std::unique_ptr<Kit>{
        if(!planes)return {};
        return std::make_unique<Kit>(device,h,*planes,mode,packed,process);
    });
}
#endif
} // namespace zr::present::surface
