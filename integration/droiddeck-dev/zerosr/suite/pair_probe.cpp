// Test two real DSP services via private descriptors. No installed listener,
// GPU, Android UI or display scheduling. Run from a private bundle root.
#ifdef ZERO_CHECK
#include "zero_transport.h"
#include "zsr_unfold.h"
#include "pair_check.hpp"
#endif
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
#include "private_child.hpp"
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
    Fixture(const std::string& path,int n,bool needBase):y(n),base(needBase?pixels*4:0) {
#ifdef ZERO_CHECK
        const int w=n==1280*720 ? 1280 : 960, offset=zero_check::phase(path.back()-'0');
        // The SR input is a row-major grid of 2×2 luma cells. Match the
        // ordering of the compositor's fold, including the edge cells.
        for(int i=0;i<n;i++) {
            const int x=i%w, row=i/w;
            y[((row/2)*(w/2)+x/2)*4+(row%2)*2+x%2]=zero_check::luma(x+offset,row);
        }
        if(needBase)for(int i=0;i<pixels;i++) for(int k=0;k<4;k++)
            base[4*i+k]=k==3?255:zero_check::luma((i%1920)*w/1920+offset,(i/1920)*w/1920);
#else
        FILE* f=fopen(path.c_str(),"rb");check(f,"fixture open");
        bool ok=fread(y.data(),1,n,f)==size_t(n) && fread(base.data(),1,base.size(),f)==base.size()
                && fgetc(f)==EOF && !ferror(f);
        fclose(f);check(ok,"fixture size");
#endif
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
#ifdef ZERO_CHECK
// Both locks occur outside zfn_generate. Sampling after prep.join_one()
// also keeps the input residual alive until composition has finished.
template<class F>
void access_slot(AHardwareBuffer* ahb,uint64_t usage,F fn){
    void* ptr=nullptr;
    check(ahb && !AHardwareBuffer_lock(ahb,usage,-1,nullptr,&ptr) && ptr,"midpoint lock");
    fn(static_cast<uint8_t*>(ptr));
    check(!AHardwareBuffer_unlock(ahb,nullptr),"midpoint unlock");
}
struct MidpointChecks {
    int w,sourceWidth,verified=0,slots[2]{};
    void mark(AHardwareBuffer* dst) const {
        access_slot(dst,AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY,
                    [&](uint8_t* data){zero_check::mark(data,w);});
    }
    void verify(AHardwareBuffer* dst,int slot,int index){
        zero_check::Midpoint frame;
        bool good=false;
        access_slot(dst,AHARDWAREBUFFER_USAGE_CPU_READ_RARELY,[&](uint8_t* data) {
            good=frame.observe(data,index,sourceWidth,w);
        });
        printf("mid index=%d slot=%d span=%d unwritten=%d error=%d left=%d right=%d\n",
               index,slot,frame.span,frame.untouched,frame.center,frame.left,frame.right);
        check(good,"unexpected midpoint pixels");
        check(slot==3 || slot==6,"midpoint slot");
        ++slots[slot==6];
        ++verified;
    }
    void report(const char* route) const {
        printf("%s_check=1 samples=%d verified=%d slot3=%d slot6=%d\n",
               route,zero_check::samples(w),verified,slots[0],slots[1]);
    }
};
#else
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
#endif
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
zfn_pair midpoint(int i){
    zfn_pair pair{};
    pair.a_id=i+1;pair.b_id=i+2;pair.a=i%3;pair.b=(i+1)%3;
    pair.count=1;pair.phase[0]=0.5f;pair.output[0]=3+(i&1)*3;
    return pair;
}
constexpr int warm=8;
#ifdef ZERO_CHECK
// Only the HTP stage. The compositor draws the final image.
template<class Probe> void packed(){
    constexpr bool knots=Probe::channels==4;
    const char* name=knots?"knot":"feature";
    Pair p;
    p.htp=zsr_npu_handshake(p.sr.start_private(0),Probe::w,Probe::h,
                            zero_check::width,zero_check::height,1,knots?0:-1);
    check(p.htp,"HTP adoption");
    for(int i=0;i<1000 && !zsr_npu_poll_ready(p.htp);i++)usleep(10000);
    check(p.htp->ready==1,"HTP ready");
    // poll_ready validated the requested dimensions and mapped range.
    const auto& m=p.htp->lay;
    check(m.side==(knots?ZSR_KNOTS:ZSR_FEATURES) && m.pad==ZSR_CELLS &&
          zsr_result_bytes(m.in_w,m.in_h,m.out_w,m.out_h,knots)==Probe::bytes,
          knots?"knot layout mismatch":"feature layout mismatch");
    Probe probe;
    for(int i=-1;i<Probe::runs;i++){
        auto input=zsr_npu_in_ptr(p.htp);
        check(input,"HTP input");
        Probe::fill(input,i);
        uint32_t exec=0,unfold=0;
        check(zsr_npu_submit_layout(p.htp,1),"HTP submit");
        check(zsr_npu_finish(p.htp,500,&exec,&unfold),"HTP completion");
        check(p.htp->returned_cells!=0,"HTP output is not packed");
        if(i<0){
            printf("%s_layout_verified=%d\n",name,Probe::bytes);
            printf("HTP ready %u us + %u us\n",exec,unfold);
        }
        check(probe.observe(p.htp->mem+m.raw_out_off,i),
              knots?"unexpected SR knots":"stale or empty SR features");
    }
    check(p.close_pair(),"owner drain");
    printf("%s_check=1 samples=%d verified=%d\n",name,Probe::samples,Probe::runs);
    printf("PASS %ss=%d\n",name,Probe::h);
}
// A single private FG owner, no HTP context or SR worker. Use the
// session lease that the app requests when Neuron+ runs by itself.
void neuron(int h){
    const int w=h*16/9;
    Pair p;
    zfn_options opts{w,h,70,4,1};
    check(zfn_open(&p.hvx,p.fg.start_private(h),&opts)==ZFN_OK,"HVX handshake");
    auto fill=[&](int k){
        access_slot(zfn_image(p.hvx,k%3),AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY,[&](uint8_t* data){
            for(int y=0;y<h;y++)for(int x=0;x<w;x++){
                auto* pixel=data+4*(y*w+x);
                pixel[0]=pixel[1]=pixel[2]=zero_check::luma(x+zero_check::phase(k),y);
                pixel[3]=255;
            }
        });
    };
    fill(0);
    MidpointChecks images{w,w};
    for(int i=0;i<warm+6;i++){
        fill(i+1);
        auto pair=midpoint(i);
        auto* dst=zfn_image(p.hvx,pair.output[0]);
        if(i>=warm)images.mark(dst);
        check(zfn_generate(p.hvx,&pair)==ZFN_OK,"HVX generation");
        if(i>=warm)images.verify(dst,pair.output[0],i-warm);
    }
    check(p.close_pair(),"owner drain");
    images.report("neuron");
    printf("PASS neuron=%d\n",h);
}
#endif
void run(const std::string& root,int height,int profile,int pipeline,int runs,int mode,int frames,bool srOnly=false) {
    const int w=height*16/9;
    std::vector<Fixture> clips;
    for(int k=0;k<frames;k++)clips.emplace_back(root+"/frame"+std::to_string(k),w*height,!srOnly);
    Pair p;
    int htp_fd=p.sr.start(root+"/npu_sr","zsr_npud",true);
#ifdef ZERO_CHECK
    // Match the app's one-surface transport, including the negotiated byte layout.
    p.htp=zsr_npu_adopt_cells(htp_fd,w,height,1920,1080);
    Bytes linear(pixels);
    const auto output=[&]() -> const uint8_t* {return linear.data();};
#else
    p.htp=zsr_npu_adopt(htp_fd,w,height,1920,1080);
    const auto output=[&](){return zsr_npu_out_ptr(p.htp);};
#endif
    check(p.htp,"HTP adoption");
    for(int i=0;i<1000 && !zsr_npu_poll_ready(p.htp);i++)usleep(10000);
    check(p.htp->ready==1,"HTP ready");
    auto submit=[&](int k) {
        auto input=zsr_npu_in_ptr(p.htp);
        check(input,"HTP input");
        memcpy(input,clips[k%frames].y.data(),size_t(w)*height);
#ifdef ZERO_CHECK
        // The Android client negotiates a single packed output surface.
        // A linear RUN would be rejected locally before reaching the DSP.
        check(zsr_npu_submit_layout(p.htp,1),"HTP submit");
#else
        check(zsr_npu_submit(p.htp),"HTP submit");
#endif
    };
    uint32_t exec=0,unfold=0;
    auto finish=[&](){
        check(zsr_npu_finish(p.htp,500,&exec,&unfold),"HTP completion");
#ifdef ZERO_CHECK
        check(p.htp->returned_cells!=0,"HTP output is not packed");
        const auto cells=p.htp->mem+p.htp->lay.raw_out_off;
        if(p.htp->lay.side==3)unfold_zsr15(cells,height/2,w/2,linear.data());
        else unfold_zsr20(cells,height/2,w/2,linear.data());
#endif
    };
    submit(0);finish();
    // Check every output position outside the measurement. This checks
    // the address permutation independently of the HTP's CNN numerics.
    const auto side=p.htp->lay.side;
    const auto raw=p.htp->mem+p.htp->lay.raw_out_off;
    const auto lin=output();
    for(unsigned y=0;y<1080;y++)for(unsigned x=0;x<1920;x++){
        unsigned k=((y/side)*(1920/side)+x/side)*side*side+(y%side)*side+x%side;
        check(lin[y*1920+x]==raw[k],"residual layout mismatch");
    }
    printf("residual_layout_verified=%d\n",pixels);
    printf("HTP ready %u us + %u us\n",exec,unfold);
#ifdef ZERO_CHECK
    zero_check::Residual sr;
    auto inspect=[&](int i){
        const bool good=sr.observe(output(),i<0);
        printf("sr index=%d samples=%d active=%d changed=%d varying=%d\n",
               i,sr.count,sr.active,sr.changed,sr.varying);
        check(good,"stale or empty SR output");
    };
    if(srOnly){
        inspect(-1);
        for(int i=0;i<runs;i++){
            submit(i+1);finish();
            inspect(i);
        }
        check(p.close_pair(),"owner drain");
        printf("sr_check=1 samples=%d verified=%d\n",sr.count,runs);
        printf("PASS sr=%d\n",height);
        return;
    }
#endif
    zfn_options opts{1920,1080,mode,4,1};
    int fd=p.fg.start(root+"/neuron_fg","owner1080",false);
    check(zfn_open_cached(&p.hvx,fd,&opts,profile)==ZFN_OK,"HVX handshake");
    printf("both open height=%d mode=%d cache=%d pipeline=%d frames=%d\n",height,mode,profile,pipeline,frames);
    auto fill=[&](int k){compose(zfn_image(p.hvx,k%3),clips[k%frames],output());};
    fill(0);submit(1);finish();fill(1);
    Prep prep;
    if(pipeline==2)prep.start();
#ifdef ZERO_CHECK
    MidpointChecks images{1920,w};
#endif
    printf("i,execute_us,unfold_us,fg_ms,service_ms,prepare_ms,loop_ms\n");
    for(int i=0;i<runs+warm;i++) {
        const int next=i+2;
        auto pair=midpoint(i);
#ifdef ZERO_CHECK
        auto* dst=zfn_image(p.hvx,pair.output[0]);
        if(i>=warm)images.mark(dst);
#endif
        double a=now();
        submit(next);
        if(pipeline!=1)finish();
        if(pipeline==2)prep.submit(zfn_image(p.hvx,next%3),clips[next%frames],output());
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
            auto r=output();
            unsigned nz=0;for(int k=0;k<pixels;k+=37)nz+=r[k]!=128;
            printf("residual_non_neutral=%u\n",nz);check(nz>0,"empty SR residual");
        }
#ifdef ZERO_CHECK
        if(i>=warm-1)inspect(i-warm);
        if(i>=warm)images.verify(dst,pair.output[0],i-warm);
#else
        if(i==warm-1 || (frames>warm && i<warm))
            sample(zfn_image(p.hvx,pair.output[0]),"mid.rgba",frames>warm && i>0);
#endif
    }
    check(p.close_pair(),"owner drain");
#ifdef ZERO_CHECK
    images.report("pair");
#endif
    printf("PASS pairs=%d\n",runs);
}
int command(int argc,char** argv) {
#ifdef ZERO_CHECK
    if(argc==2 && !strcmp(argv[1],"--features")){
        packed<zero_check::Features>();
        return 0;
    }
    if(argc==2 && !strcmp(argv[1],"--knots")){
        packed<zero_check::Knots>();
        return 0;
    }
    if(argc==2 && !strcmp(argv[1],"--sr")){
        run("",720,0,0,6,70,4,true);
        return 0;
    }
    if(argc==3 && !strcmp(argv[1],"--neuron")){
        if(strcmp(argv[2],"720") && strcmp(argv[2],"1080"))return 2;
        neuron(atoi(argv[2]));
        return 0;
    }
#endif
    char cwd[4096];
    if((argc!=6 && argc!=7)||!getcwd(cwd,sizeof(cwd)))return 2;
    int frames=argc==7?atoi(argv[6]):4;
#ifdef ZERO_CHECK
    if(frames!=4)return 2;
#endif
    if(frames<4 || frames>32)return 2;
    int h=atoi(argv[1]),cache=atoi(argv[2]),pip=atoi(argv[3]),runs=atoi(argv[4]),mode=atoi(argv[5]);
    if((h!=720&&h!=540)||(cache!=ZFN_CACHE_DIRECT&&cache!=ZFN_CACHE_LEVELS&&cache!=ZFN_CACHE_PAIR)||
       (cache==ZFN_CACHE_PAIR && pip==1)||
       pip<0||pip>2||runs<2||runs>600||mode<52||mode>70)return 2;
    run(cwd,h,cache,pip,runs,mode,frames);
    return 0;
}
}
int main(int argc,char** argv) {
    setvbuf(stdout,nullptr,_IOLBF,0);signal(SIGPIPE,SIG_IGN);
    try{return command(argc,argv);}
    catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
}
