// Exercise the scheduler, GPU handoff and worker together, without a window.
// Issue and completion times fed to the planner are synthetic. The host and
// scalar checks deliberately wait for fences. Do not use this as a benchmark.
#include "inline.h"
#include "launch.hpp"
#include "interval.hpp"
#include "../../adaptive/pipeline.h"
#include "../../linear.hpp"
#include <zerofg/inline_pacer.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace {
using namespace zr;
using Session=std::unique_ptr<zfn_session,decltype(&zfn_close)>;

void map(zfn_session* s,Planes& planes){
    for(int i=0;i<Planes::total;i++){
        AHardwareBuffer* ahb=zfn_image(s,i);
        check(ahb,"missing buffer");
        auto& p=planes.buffers[i];
        p.fd=allocationFd(ahb,bytes,bytes+pitch*128);
        struct stat st{};
        check(!fstat(p.fd,&st) && st.st_size>=bytes && st.st_size<=bytes+pitch*128,"DMA size");
        p.size=int(st.st_size);
    }
}

struct Reference {
    std::unique_ptr<State> state=std::make_unique<State>();
    std::unique_ptr<adaptive::Eighth[]> levels=std::make_unique<adaptive::Eighth[]>(2);
    std::vector<uint8_t> expected=std::vector<uint8_t>(bytes*outputs);
    int frames=0,changed=0,peak=0;
    void compare(uint8_t* a,uint8_t* b,const zfn_pair& q,const uint8_t* actual){
        uint32_t word=link::encode(q.phase,q.count);
        Job job{state.get(),a,b,expected.data(),0,zr::latest_mode,2,false};
        check(word && job.schedule.set(word,q.count),"phase encoding");
        adaptive::Work reference{job,levels.get(),int(q.count)};
        reference.run();
        for(unsigned k=0;k<q.count;k++){
            int diff=0,worst=0;
            auto out=actual+k*bytes;
            check(!std::all_of(out,out+bytes,[](uint8_t v){return v==0;}),"empty output");
            for(int j=0;j<bytes;j++){
                int d=std::abs(int(out[j])-int(expected[k*bytes+j]));
                diff+=d!=0;
                worst=std::max(worst,d);
            }
            ++frames;changed+=diff!=0;
            peak=std::max(peak,worst);
            std::printf("image=%d slot=%d phase=%.8f step=%d span=%d diff=%d peak=%d\n",
                        frames,q.output[k],q.phase[k],job.schedule.step(k),
                        job.schedule.span(q.count),diff,worst);
        }
    }
};

void replay(zfn_session* s,const char* input){
    Planes planes({W,H});
    map(s,planes);
    Gpu gpu;
    gpu.initialize(loadTurnip,true,false,6,true);
    Linear linear;
    linear.init(gpu,planes,true);
    // Only the app sees tiled VkImages. The worker reads one newly written
    // source (two for the first pair) and writes directly into its AHBs.
    Buffer io=gpu.buffer(size_t(bytes)*(outputs+2));
    auto* data=static_cast<uint8_t*>(io.data);
    gpu.begin();
    auto game=gpu.image(W,H);
    gpu.submit();
    std::unique_ptr<FILE,decltype(&std::fclose)> f(std::fopen(input,"rb"),std::fclose);
    check(bool(f),"open source");
    std::vector<uint8_t> a(bytes),b(bytes);
    Reference ref;
    zerofg::InlinePacer pacer;
    zerofg::InlineReadiness readiness;
    constexpr uint64_t period=8333333,anchor=1000000000;
    // A deliberate mix of grid lengths, offered capacity and readiness
    // estimates. Frames skipped by the planner must still become history.
    constexpr int gap[]={4,4,6,2,3,2,1,4,5,7,3,3,6,1,2,6};
    uint64_t issue=anchor+1000000,shown=0;
    int batches=0,uneven=0,prime=0;
    for(int i=0;i<=16;i++){
        if(i==10){
            zfn_reset(s);pacer.Reset();readiness.Reset();shown=0;
        }
        check(std::fread(b.data(),1,bytes,f.get())==bytes,"source size");
        if(i)issue+=period*gap[i-1];
        pacer.SetMultiplier(4);
        pacer.ObserveVsync(period,anchor);
        auto plan=pacer.PlanPair(issue,issue+readiness.MarginNs(period),i%7==2?2:4);
        check(plan.count && plan.count<=4 && plan.outputs[plan.count-1].real,"invalid plan");
        uint64_t real=plan.outputs[plan.count-1].present_ns;
        check(real>shown && (shown || plan.count==1),"invalid real target");
        int ia=(i+2)%3,ib=i%3;
        std::memcpy(data,b.data(),bytes);
        gpu.begin();
        gpu.barrier();
        gpu.copy(game.image,W,H,io,0,true);
        gpu.barrier();
        linear.write(gpu,ib,game.image);
        gpu.submit(); // producer released B to FOREIGN and signalled the fence
        if(plan.count>1){
            zfn_pair q{uint64_t(i),uint64_t(i+1),ia,ib,plan.count-1,{},{}};
            bool odd=false;
            for(unsigned k=0;k<q.count;k++){
                auto& out=plan.outputs[k];
                check(!out.real && out.present_ns>shown && out.present_ns<real,"target range");
                double t=double(out.present_ns-shown)/double(real-shown);
                check(std::abs(t-out.phase)<1e-6,"target mismatch");
                q.phase[k]=out.phase;
                q.output[k]=3+(batches%2)*3+(k+i)%3;
                odd|=std::abs(t-double(k+1)/plan.count)>1e-6;
            }
            check(zfn_generate(s,&q)==ZFN_OK,"generation failed");
            ++batches;
            uneven+=odd;
            gpu.begin();
            for(unsigned k=0;k<q.count;k++)linear.read(gpu,q.output[k],io,k*bytes);
            linear.read(gpu,ia,io,outputs*bytes);
            linear.read(gpu,ib,io,(outputs+1)*bytes);
            gpu.hostRead();
            gpu.submit(); // all reads finished before slot reuse
            check(!std::memcmp(data+outputs*bytes,a.data(),bytes) &&
                  !std::memcmp(data+(outputs+1)*bytes,b.data(),bytes),"stale real frame");
            ref.compare(a.data(),b.data(),q,data);
        }else ++prime;
        readiness.ObserveCompleted(issue,issue+(i%6==0?19:7)*1000000);
        shown=real;
        a.swap(b);
    }
    check(uneven && prime>=2 && batches>4,"insufficient phase coverage");
    std::printf("inline Vulkan height=%d pairs=%d skipped=%d uneven=%d images=%d changed=%d peak=%d\n",
                H,batches,prime,uneven,ref.frames,ref.changed,ref.peak);
}
} // namespace

int main(int argc,char** argv){
    try{
        if(argc!=3)return 2;
        zr::link::Child child;
        zfn_session* s=nullptr;
        constexpr zfn_options options{zr::W,zr::H,zr::latest_mode,4,1};
        check(zfn_open(&s,child.start(argv[1]),&options)==ZFN_OK,"open");
        Session session(s,zfn_close);
        replay(s,argv[2]);
        check(zfn_close(session.release())==ZFN_OK && child.reap(),"finish");
        return 0;
    }catch(const std::exception& e){
        std::fprintf(stderr,"inline Vulkan error: %s\n",e.what());
        return 3;
    }
}
