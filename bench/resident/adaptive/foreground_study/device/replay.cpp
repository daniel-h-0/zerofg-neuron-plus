// Read an ordered sequence of endpoint-only streams. Android uses the same
// inline API, source ring and alternating output banks as framegen_neuron.
// Host uses the unclocked mode 70 worker, including persistent plans.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <vector>
#include <zlib.h>
#ifdef __ANDROID__
#include "launch.hpp"
#include "timing.h"
#include <android/hardware_buffer.h>
#else
#include "pipeline.h"
#include "interval.hpp"
#endif
using Frame=std::vector<uint8_t>;
static void require(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
static void read_exact(gzFile f,void* p,int n){require(gzread(f,p,n)==n,"truncated endpoints");}
static uint32_t crc(const Frame& data){return crc32(0,data.data(),data.size());}
static const char* arm;
static int height;
static int size;
struct Clip{
    int fps,gap,count;
    std::vector<Frame> frames;
    explicit Clip(gzFile input){
        uint8_t request[3]{};
        read_exact(input,request,3);
        fps=request[0];gap=request[1];count=request[2];
        require(fps && gap>=2 && gap<=4 && count>0 && count<=12,"clip bounds");
        for(int t=0;t<=count;t++){
            auto& pixels=frames.emplace_back(size);
            read_exact(input,pixels.data(),size);
        }
    }
};
static void log_frame(bool lease,int pair,int gap,int k,const Frame& data){
    std::printf("%sframe %s %d pair_%d_%d 0 %d %08x\n",lease?"pair_":"",arm,height,pair,gap,k+1,crc(data));
}
static void log_decision(bool lease,int pair,int gap,int cut){
    std::printf("%sdecision %s %d pair_%d_%d %d\n",lease?"pair_":"",arm,height,pair,gap,cut);
}
#ifdef __ANDROID__
static void transfer(zfn_session* s,int id,Frame& frame,bool write){
    auto buffer=zfn_image(s,id);
    void* ptr=nullptr;
    uint64_t use=write?AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY:AHARDWAREBUFFER_USAGE_CPU_READ_RARELY;
    require(buffer && !AHardwareBuffer_lock(buffer,use,-1,nullptr,&ptr),"buffer lock");
    if(ptr){
        if(write)std::memcpy(ptr,frame.data(),size);
        else std::memcpy(frame.data(),ptr,size);
    }
    require(!AHardwareBuffer_unlock(buffer,nullptr) && ptr,"buffer unlock");
}
struct Client{
    zr::link::Child child;
    std::unique_ptr<zfn_session,decltype(&zfn_close)> session{nullptr,zfn_close};
    Frame poison=Frame(size,0x7e),out=Frame(size);
    uint64_t identity=1;
    unsigned seq=0;
    bool lease;
    Client(bool pair,const char* owner,int corner):lease(pair){
        zfn_options opts{height*16/9,height,70,4,corner};
        zfn_session* raw=nullptr;
        int rc=zfn_open_cached(&raw,child.start(owner),&opts,pair?ZFN_CACHE_PAIR:ZFN_CACHE_DEFAULT);
        session.reset(raw);
        require(rc==ZFN_OK && raw,"open failed");
    }
    void end(){
        require(zfn_close(session.release())==ZFN_OK && child.reap(),"close failed");
    }
    void run(Clip& clip,int index,int repetitions){
        auto s=session.get();
        for(int rep=0;rep<=repetitions;rep++){
            zfn_reset(s);
            zfn_pair_timing z{};
            require(zfn_last_timing(s,&z)==ZFN_INVALID && !z.b_id,"stale timing");
            int a=(index+rep)%ZFN_INPUTS;
            ++identity;
            transfer(s,a,clip.frames[0],true);
            for(int t=0;t<clip.count;t++){
                int b=(a+1)%ZFN_INPUTS;
                transfer(s,b,clip.frames[t+1],true);
                zfn_pair p{identity,identity+1,a,b,unsigned(clip.gap-1),{},{}};
                int base=ZFN_INPUTS+ZFN_OUTPUTS*int(seq++&1);
                for(unsigned k=0;k<p.count;k++){
                    p.output[k]=base+int(k);
                    p.phase[k]=float(k+1)/float(p.count+1);
                    if(!rep)transfer(s,p.output[k],poison,true);
                }
                uint64_t start=zr::link::mono();
                require(zfn_generate(s,&p)==ZFN_OK,"generate failed");
                uint64_t dt=zr::link::mono()-start;
                require(zfn_last_timing(s,&z)==ZFN_OK && z.a_id==p.a_id && z.b_id==p.b_id &&
                    z.owner_ns && z.owner_ns<=z.round_trip_ns && z.round_trip_ns<=dt,"timing");
                if(!rep){
                    for(unsigned k=0;k<p.count;k++){
                        transfer(s,p.output[k],out,false);
                        require(out!=poison,"untouched output");
                        log_frame(lease,index+t,clip.gap,k,out);
                    }
                    log_decision(lease,index+t,clip.gap,z.cut);
                    transfer(s,a,out,false);require(out==clip.frames[t],"input A changed");
                    transfer(s,b,out,false);require(out==clip.frames[t+1],"input B changed");
                }else{
                    unsigned last=z.input_ticks+z.prepare_ticks+z.search_ticks+z.plan_ticks+z.draw_ticks+z.flush_ticks;
                    std::printf("%stime %s %d pair_%d_%d 0 %d %llu %llu 0 %u %u\n",lease?"pair_":"",
                        arm,height,index+t,clip.gap,rep,(unsigned long long)z.round_trip_ns,
                        (unsigned long long)z.owner_ns,last,z.cut);
                    std::printf("detail %s %d pair_%d_%d %d %d %llu %u %u %u %u %u %u\n",arm,height,
                        index+t,clip.gap,int(lease),rep,(unsigned long long)dt,z.input_ticks,
                        z.prepare_ticks,z.search_ticks,z.plan_ticks,z.draw_ticks,z.flush_ticks);
                }
                a=b;++identity;
            }
        }
    }
};
#else
struct Client{
    Client(bool,const char*,int){require(height==zr::H && size==zr::bytes,"host height");}
    void end(){}
    void run(Clip& clip,int index,int repetitions){
        using namespace zr;
        using namespace zr::adaptive;
        require(!repetitions,"host timing disabled");
        auto state=std::make_unique<State>();
        auto levels=std::make_unique<Eighth[]>(2);
        auto plans=std::make_unique<Plans>();
        int n=clip.gap-1;
        Frame output(n*size);
        float phases[3]={};
        for(int k=0;k<n;k++)phases[k]=float(k+1)/float(n+1);
        uint32_t word=link::encode(phases,n);
        require(word==(n==1?0x102u:n==2?0x20103u:0x3020104u),"schedule");
        for(int t=0;t<clip.count;t++){
            Job j{state.get(),clip.frames[t].data(),clip.frames[t+1].data(),output.data(),t,70,2,false};
            require(j.schedule.set(word,n),"invalid schedule");
            Work w{j,levels.get(),n,false,plans.get()};
            w.run();
            for(int k=0;k<n;k++){
                Frame pixels(output.begin()+k*size,output.begin()+(k+1)*size);
                log_frame(false,index+t,clip.gap,k,pixels);
            }
            log_decision(false,index+t,clip.gap,j.cut);
        }
    }
};
#endif
static void play(const char* owner,int repetitions,int corner,const char* file,bool lease){
    auto source=gzopen(file,"rb");
    require(source,"endpoints");
    uint8_t header[5]{};
    read_exact(source,header,5);
    require(!std::memcmp(header,"AGF1",4) && header[4] && header[4]<=12,"endpoint header");
    Client client(lease,owner,corner);
    int index=0;
    for(int i=0;i<header[4];i++){
        Clip clip(source);
        client.run(clip,index,repetitions);
        index+=clip.count;
    }
    require(gzgetc(source)==-1 && gzeof(source) && gzclose(source)==Z_OK,"trailing bytes");
    client.end();
    std::printf("%scomplete %s %d 0\n",lease?"pair_":"",arm,height);
}
int main(int argc,char** argv){
    try{
        require(argc==8 && !std::strcmp(argv[6],"--sequence"),"arguments");
        height=std::atoi(argv[1]);arm=argv[2];
        int reps=std::atoi(argv[4]),corner=std::atoi(argv[5]);
        require((height==720||height==1080)&&reps>=0&&reps<=50&&corner>=1&&corner<=3,"limits");
        size=height*(height*16/9)*4;
        play(argv[3],reps,corner,argv[7],false);
#ifdef __ANDROID__
        play(argv[3],reps,corner,argv[7],true);
#endif
        return 0;
    }catch(const std::exception& e){std::fprintf(stderr,"inline check failed: %s\n",e.what());return 2;}
}
