// One app binary and one borrowed Device B across both owner geometries.
// Exercise completed images across a pause, a pinned slot and disconnect.
#include "consumer.hpp"
#include "launch.hpp"
#include "../producer.hpp"
#include <fcntl.h>
#include <algorithm>
#include <thread>

namespace {
using namespace zr::present;
using namespace zr::link;
using zerofg_hexagon::Generator;
using zerofg_hexagon::Options;

Options options(int height){
    return {{uint32_t(height*16/9),uint32_t(height)},VK_FORMAT_R8G8B8A8_UNORM,38};
}
void shape_tests(Device& device,const char* owner){
    auto opts=options(720);
    check(Generator::supports(opts),"720");
    opts.extent.width=1279;
    check(!Generator::supports(opts),"bad width");
    opts=options(1080);
    check(Generator::supports(opts),"1080");
    opts.mode=99;
    check(!Generator::supports(opts),"bad mode");
    int pair[2];
    check(!socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,pair),"stream");
    Channel peer(pair[0]);
    bool declined=false;
    try{auto unexpected=Generator::open(device,pair[1],options(720));}
    catch(const std::invalid_argument&){declined=true;}
    check(declined && fcntl(pair[1],F_GETFD)==-1 && errno==EBADF,"fd not consumed");
    Child incompatible;
    declined=false;
    try{auto unexpected=Generator::open(device,incompatible.start(owner),options(1080));}
    catch(const std::runtime_error&){declined=true;}
    check(declined && !incompatible.reap(),"wrong owner accepted");
    fprintf(stderr,"bad mode, extent, socket and mismatched owner rejected\n");
}

// Deterministic textured translation. The known middle shifts are only
// used to measure the published pixels after the renderer has completed.
uint32_t color(unsigned x,unsigned y){
    uint32_t a=(x/6)*337u+(y/6)*919u;
    a^=a>>13;
    a*=0x9e3779b1u;
    return 0xff000000u|(a&0xe0e0e0u)|((x*11u+y*17u)&31u)*0x10101u;
}
struct Input {
    Gpu& gpu;
    int w,h;
    zerofg::Image images[3]{};
    Buffer staging;
    VkSemaphore signal{};
    PFN_vkDestroySemaphore destroy;
    Input(Gpu& g,int height):gpu(g),w(height*16/9),h(height),
        staging(g.buffer(4*w*h)),destroy(proc<PFN_vkDestroySemaphore>(g,"vkDestroySemaphore")){
        for(int i=0;i<3;i++){
            auto* p=reinterpret_cast<uint32_t*>(staging.data);
            for(int y=0;y<h;y++)for(int x=0;x<w;x++)p[y*w+x]=color(x+4*i,y);
            g.begin();
            images[i]=g.image(w,h,g.format,false);
            g.copy(images[i].image,w,h,staging,0,true);
            transition(g,g.cmd,images[i].image,VK_IMAGE_LAYOUT_GENERAL,readable);
            g.submit();
        }
        VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
        type.semaphoreType=VK_SEMAPHORE_TYPE_TIMELINE;
        type.initialValue=1; // uploads retired synchronously
        VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,&type};
        VK(proc<PFN_vkCreateSemaphore>(g,"vkCreateSemaphore")(g.device,&info,nullptr,&signal));
    }
    ~Input(){destroy(gpu.device,signal,nullptr);}
    Host::GenerationRequest request(int i,int k)const{
        Host::GenerationRequest q{};
        q.previous_source_id=i+1;q.current_source_id=i+2;
        q.previous_image=images[i].image;q.previous_view=images[i].view;
        q.current_image=images[i+1].image;q.current_view=images[i+1].view;
        q.extent=q.source_physical_extent={uint32_t(w),uint32_t(h)};
        q.frame_count=4;q.frame_index=k;q.phase=k*.25f;
        q.input_wait_count=1;q.input_wait_semaphores[0]=signal;q.input_wait_values[0]=1;
        return q;
    }
    uint64_t read(const Result& r,int shift){
        check(r.image && r.view && r.extent.width==unsigned(w) && r.extent.height==unsigned(h),
              "output geometry");
        auto& g=gpu;
        g.begin();
        transition(g,g.cmd,r.image,readable,VK_IMAGE_LAYOUT_GENERAL);
        g.copy(r.image,w,h,staging,0,false);
        transition(g,g.cmd,r.image,VK_IMAGE_LAYOUT_GENERAL,readable);
        g.hostRead();g.submit();
        auto* p=reinterpret_cast<const uint32_t*>(staging.data);
        uint64_t hash=1,sum=0;
        for(int y=0;y<h;y++)for(int x=0;x<w;x++){
            uint32_t actual=p[y*w+x],expected=color(x+shift,y);
            check((actual>>24)==255,"opaque image");
            hash=hash*0x100000001b3ull+actual;
            for(int c=0;c<24;c+=8)sum+=std::abs(int((actual>>c)&255)-int((expected>>c)&255));
        }
        fprintf(stderr,"pan height=%d shift=%d mae=%.5f\n",h,shift,sum/(3.0*w*h));
        return hash;
    }
};

bool wait_for(Host::GenerationPollCallback& poll,uint32_t slot,Result& r){
    auto deadline=mono()+5000000000ull;
    do{
        bool ready=false;
        if(!poll(slot,r,ready)){
            check(!ready && !r.image,"failed batch exposed an image");
            return false;
        }
        if(ready)return true;
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }while(mono()<deadline);
    throw std::runtime_error("generation poll timeout");
}

void run(Device& device,Input& source,const char* owner,bool pause,bool interrupt){
    Child child;
    int fd=child.start(owner);
    Channel tap(interrupt?fcntl(fd,F_DUPFD_CLOEXEC,3):-1);
    auto live=Generator::open(device,fd,options(source.h));
    auto generate=live->generation();
    auto poll=live->polling();
    auto release=live->releasing();
    auto stop=live->stopping();
    if(interrupt)check(tap.fd>=0 && !shutdown(tap.fd,SHUT_RDWR),"disconnect");
    Result hold{};
    uint64_t hash=0;
    for(int i:{0,1}){
        if(i && pause){
            auto begin=mono();
            std::this_thread::sleep_for(std::chrono::seconds(23));
            fprintf(stderr,"between batches idle_ns=%llu\n",(unsigned long long)(mono()-begin));
        }
        auto bad=source.request(i,1);
        bad.extent=options(source.h==720?1080:720).extent;
        Result r{};
        check(!generate(bad,r) && r.failure_stage==Stage::kRequestValidation && !r.image,
              "unexpected extent");
        for(int k:{2,1,3}){
            auto q=source.request(i,k);
            check(generate(q,r) && r.submission_accepted,"job submission");
            auto slot=r.synthetic_index;
            bool ok=wait_for(poll,slot,r);
            if(interrupt){
                check(!ok && !live->finish() && !child.reap(),"owner disconnect");
                fprintf(stderr,"disconnect rejected without publication\n");
                return;
            }
            check(ok && slot==r.synthetic_index,"frame");
            auto digest=source.read(r,i*4+k);
            if(!i && k==2){hold=r;hash=digest;}
            else release(slot);
        }
    }
    check(source.read(hold,2)==hash,"pinned image changed");
    release(hold.synthetic_index);
    stop();
    check(live->finish() && live->finish(),"clean retirement");
    auto stats=live->statistics();
    check(stats.completed==2 && stats.cold==1 && stats.images==6 && stats.publish_calls==2,
          "batch accounting");
    Result r{};
    check(!generate(source.request(0,1),r) && !r.image && child.reap(),"closed client");
    fprintf(stderr,"cycle height=%d pinned=1 frames=6 close=1\n",source.h);
}
} // namespace

int main(int argc,char** argv){
    try{
        if(argc!=5)throw std::invalid_argument("owner720 path720 owner1080 path1080");
        Gpu g;
        g.initialize(loadTurnip, true,false,6,true,true);
        Wrapped host(g);
        Input small(g,720),large(g,1080);
        auto select=[](const char* path){check(!setenv("ADSP_LIBRARY_PATH",path,1),"DSP path");};
        select(argv[2]);
        shape_tests(*host.device,argv[1]);
        run(*host.device,small,argv[1],true,false);
        select(argv[4]);
        run(*host.device,large,argv[3],false,false);
        select(argv[2]);
        run(*host.device,small,argv[1],false,true);
        run(*host.device,small,argv[1],false,false);
        puts("Shared host archive passed 720 -> 1080 -> broken link -> 720");
        return 0;
    }catch(const std::exception& e){
        fprintf(stderr,"cycle failed: %s\n",e.what());
        return 1;
    }
}
