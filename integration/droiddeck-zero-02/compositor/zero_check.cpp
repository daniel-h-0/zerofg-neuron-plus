#define ZERO_CHECK
#include "zero_child.h"
// Test two real DSP services via private descriptors. No installed listener,
// GPU, Android UI or display scheduling. Run from a private bundle root.
#include "inline.h"
#include "zsr_npu_proto.h"
#include <android/hardware_buffer.h>
#include <arm_neon.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <string>
#include <stdexcept>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace {
void check(bool ok,const char* what) { if(!ok) throw std::runtime_error(what); }
double now() { timespec t{}; clock_gettime(CLOCK_MONOTONIC,&t);return 1e3*t.tv_sec+1e-6*t.tv_nsec; }
using Bytes=std::vector<unsigned char>;
constexpr int pixels=1920*1080;
#pragma once
struct Child {
    pid_t pid=-1;
    int start(const std::string& dir,const std::string& bin,bool sr) {

        (void)dir; (void)bin;
        int fd = zero_spawn(sr ? 0 : 1080, &pid);
        check(fd >= 0, "worker launch");
        return fd;
    }
    bool finish() {
        if(pid<=0)return true;
        int status=0;
        for(int i=0;i<500;i++) {
            auto rc=waitpid(pid,&status,WNOHANG);
            if(rc==pid){pid=-1;return WIFEXITED(status)&&WEXITSTATUS(status)==0;}
            if(rc<0 && errno!=EINTR){pid=-1;return false;}
            usleep(10000);
        }
        kill(pid,SIGKILL);
        while(waitpid(pid,&status,0)<0 && errno==EINTR){}
        pid=-1;return false;
    }
    ~Child(){ finish(); }
};

struct Pair {
    Child sr,fg;
    zsr_npu_client* htp=nullptr;
    zfn_session* hvx=nullptr;
    bool close_pair(){
        int rc=hvx?zfn_close(hvx):0;hvx=nullptr;
        zsr_npu_close(htp);htp=nullptr;
        bool a=fg.finish(),b=sr.finish();
        return a&&b&&rc==ZFN_OK;
    }
    ~Pair(){close_pair();}
};
struct Fixture {
    Bytes y,base;
    Fixture(const std::string& path,int n):y(n),base(pixels*4) {

        int offset=(path.back()-'0')*4;
        for(int i=0;i<n;i++) y[i]=32+((i%1280+offset)^(i/1280))%192;
        for(int i=0;i<pixels;i++) for(int k=0;k<4;k++)
            base[4*i+k]=k==3?255:32+((i%1920+offset)^(i/1920))%192;
    }
};
// Use the actual HTP residual for every source of every midpoint. The
// supplied base is spatial only. Time CPU composition separately.
void compose(AHardwareBuffer* ahb,const Fixture& source,const uint8_t* r) {
    void* ptr=nullptr;
    check(ahb && !AHardwareBuffer_lock(ahb,AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY,-1,nullptr,&ptr) && ptr,"write lock");
    auto* __restrict out=static_cast<uint8_t*>(ptr);
    const uint8_t* __restrict in=source.base.data();
    static_assert(pixels%16==0);
    for(int i=0;i<pixels;i+=16) {
        // Q15 conversion of 0.46 * 255 / 127. The full signed range fits.
        auto v=vreinterpretq_s8_u8(veorq_u8(vld1q_u8(r+i),vdupq_n_u8(128)));
        auto lo=vqrdmulhq_n_s16(vmovl_s8(vget_low_s8(v)),30265);
        auto hi=vqrdmulhq_n_s16(vmovl_high_s8(v),30265);
        auto rgb=vld4q_u8(in+4*i);
        for(int c=0;c<3;c++){
            auto x=rgb.val[c];
            auto a=vaddw_u8(vreinterpretq_u16_s16(lo),vget_low_u8(x));
            auto b=vaddw_high_u8(vreinterpretq_u16_s16(hi),x);
            rgb.val[c]=vcombine_u8(vqmovun_s16(vreinterpretq_s16_u16(a)),
                                   vqmovun_s16(vreinterpretq_s16_u16(b)));
        }
        rgb.val[3]=vdupq_n_u8(255);
        vst4q_u8(out+4*i,rgb);
    }
    check(!AHardwareBuffer_unlock(ahb,nullptr),"write unlock");
}
void sample(AHardwareBuffer* ahb,const char* name,bool append) {
    void* ptr=nullptr;
    check(ahb && !AHardwareBuffer_lock(ahb,AHARDWAREBUFFER_USAGE_CPU_READ_RARELY,-1,nullptr,&ptr) && ptr,"read lock");
    auto* p=static_cast<const uint8_t*>(ptr);
    unsigned lo=255,hi=0;uint64_t sum=0;
    for(int i=0;i<pixels;i+=103){unsigned v=p[4*i+1];lo=std::min(lo,v);hi=std::max(hi,v);sum+=v;}
    FILE* f=fopen(name,append?"ab":"wb");
    bool ok=f && fwrite(p,4,pixels,f)==pixels;
    if(f) ok=(fclose(f)==0)&&ok;
    check(!AHardwareBuffer_unlock(ahb,nullptr),"read unlock");
    printf("sample=%s low=%u high=%u green=%llu\n",name,lo,hi,(unsigned long long)sum);
    check(ok && hi>lo,"empty frame or write failure");
}
// Only write the third input. The FG owner reads the other two. Join before
// reusing the single HTP output or submitting the new AHB as an input.
struct Prep {
    std::mutex m;
    std::condition_variable cv;
    std::thread thread;
    AHardwareBuffer* dst=nullptr;
    const Fixture* src=nullptr;
    const uint8_t* residual=nullptr;
    std::exception_ptr failure;
    bool stop=false;
    void start() {
        thread=std::thread([this] {
            std::unique_lock lock(m);
            for(;;) {
                cv.wait(lock,[&]{return stop || dst;});
                if(stop)return;
                lock.unlock();
                std::exception_ptr err;
                try { compose(dst,*src,residual); } catch(...) { err=std::current_exception(); }
                lock.lock();
                failure=err;
                dst=nullptr;
                cv.notify_one();
            }
        });
    }
    void submit(AHardwareBuffer* buffer,const Fixture& source,const uint8_t* r) {
        std::lock_guard lock(m);
        check(buffer && !dst,"invalid preparation slot");
        src=&source;residual=r;dst=buffer;
        cv.notify_one();
    }
    void join_one() {
        std::unique_lock lock(m);
        cv.wait(lock,[&]{return !dst;});
        if(failure) std::rethrow_exception(failure);
    }
    ~Prep() {
        if(!thread.joinable())return;
        { std::lock_guard lock(m); stop=true; cv.notify_one(); }
        thread.join();
    }
};
void run(const std::string& root,int height,int profile,int pipeline,int runs,int mode,int frames) {
    const int w=height*16/9;
    std::vector<Fixture> clips;
    for(int k=0;k<frames;k++)clips.emplace_back(root+"/frame"+std::to_string(k),w*height);
    Pair p;
    p.htp=zsr_npu_adopt(p.sr.start(root+"/npu_sr","zsr_npud",true),w,height,1920,1080);
    check(p.htp,"HTP adoption");
    for(int i=0;i<1000 && !zsr_npu_poll_ready(p.htp);i++)usleep(10000);
    check(p.htp->ready==1,"HTP ready");
    auto submit=[&](int k) {
        memcpy(zsr_npu_in_ptr(p.htp),clips[k%frames].y.data(),size_t(w)*height);
        check(zsr_npu_submit(p.htp),"HTP submit");
    };
    uint32_t exec=0,unfold=0;
    auto finish=[&](){check(zsr_npu_finish(p.htp,500,&exec,&unfold),"HTP completion");};
    submit(0);finish();
    // Check every output position outside the measurement. This checks
    // the address permutation independently of the HTP's CNN numerics.
    const auto side=p.htp->lay.side;
    const auto raw=p.htp->mem+p.htp->lay.raw_out_off;
    const auto lin=zsr_npu_out_ptr(p.htp);
    for(unsigned y=0;y<1080;y++)for(unsigned x=0;x<1920;x++){
        unsigned k=((y/side)*(1920/side)+x/side)*side*side+(y%side)*side+x%side;
        check(lin[y*1920+x]==raw[k],"residual layout mismatch");
    }
    printf("residual_layout_verified=%d\n",pixels);
    printf("HTP ready %u us + %u us\n",exec,unfold);
    zfn_options opts{1920,1080,mode,4,1};
    int fd=p.fg.start(root+"/neuron_fg","owner1080",false);
    check(zfn_open_cached(&p.hvx,fd,&opts,profile)==ZFN_OK,"HVX handshake");
    printf("both open height=%d mode=%d cache=%d pipeline=%d frames=%d\n",height,mode,profile,pipeline,frames);
    auto fill=[&](int k){compose(zfn_image(p.hvx,k%3),clips[k%frames],zsr_npu_out_ptr(p.htp));};
    fill(0);submit(1);finish();fill(1);
    Prep prep;
    if(pipeline==2)prep.start();
    constexpr int warm=8;
    printf("i,execute_us,unfold_us,fg_ms,service_ms,prepare_ms,loop_ms\n");
    for(int i=0;i<runs+warm;i++) {
        const int next=i+2;
        zfn_pair pair{};
        pair.a_id=i+1;pair.b_id=i+2;pair.a=i%3;pair.b=(i+1)%3;
        pair.count=1;pair.phase[0]=0.5f;pair.output[0]=3+(i&1)*3;
        double a=now();
        submit(next);
        if(pipeline!=1)finish();
        if(pipeline==2)prep.submit(zfn_image(p.hvx,next%3),clips[next%frames],zsr_npu_out_ptr(p.htp));
        double b=now();
        check(zfn_generate(p.hvx,&pair)==ZFN_OK,"HVX generation");
        double c=now();
        if(pipeline==1)finish();
        double d=now();
        if(pipeline==2)prep.join_one();
        else fill(next);
        double e=now();
        if(i>=warm) printf("%d,%u,%u,%.4f,%.4f,%.4f,%.4f\n",i-warm,exec,unfold,c-b,d-a,e-d,e-a);
        if(i==warm-1) {
            auto r=zsr_npu_out_ptr(p.htp);
            unsigned nz=0;for(int k=0;k<pixels;k+=37)nz+=r[k]!=128;
            printf("residual_non_neutral=%u\n",nz);check(nz>0,"empty SR residual");
        }
        if(i==warm-1 || (frames>warm && i<warm))
            sample(zfn_image(p.hvx,pair.output[0]),"/dev/null",frames>warm && i>0);
    }
    check(p.close_pair(),"owner drain");
    printf("PASS pairs=%d\n",runs);
}
}
int main(int argc,char** argv) {
    setvbuf(stdout,nullptr,_IOLBF,0);signal(SIGPIPE,SIG_IGN);
    char cwd[4096];
    if((argc!=6 && argc!=7)||!getcwd(cwd,sizeof(cwd)))return 2;
    int frames=argc==7?atoi(argv[6]):4;
    if(frames<4 || frames>32)return 2;
    int h=atoi(argv[1]),cache=atoi(argv[2]),pip=atoi(argv[3]),runs=atoi(argv[4]),mode=atoi(argv[5]);
    if((h!=720&&h!=540)||(cache!=ZFN_CACHE_DIRECT&&cache!=ZFN_CACHE_LEVELS&&cache!=ZFN_CACHE_PAIR)||
       (cache==ZFN_CACHE_PAIR && pip==1)||
       pip<0||pip>2||runs<2||runs>600||mode<52||mode>70)return 2;
    try{run(cwd,h,cache,pip,runs,mode,frames);return 0;}
    catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
}
