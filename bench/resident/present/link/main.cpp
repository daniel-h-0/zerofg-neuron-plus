// Run the actual portable presenter with no FastRPC library in this binary.
#include "consumer.hpp"
#include "launch.hpp"
#include "../surface/session.hpp"
#include <charconv>
#include <cstdlib>

namespace {
int number(const char* arg,int lo,int hi){
    int v=0;
    auto end=arg+strlen(arg);
    auto res=std::from_chars(arg,end,v);
    if(res.ec!=std::errc{} || res.ptr!=end || v<lo || v>hi)throw std::runtime_error("argument");
    return v;
}
}
int main(int argc,char** argv){
    using namespace zr;
    try{
        if(argc!=10 || !getenv("RESIDENT_WINDOW") || !getenv("RESIDENT_PLANES") ||
           getenv("RESIDENT_GPU_CONTROL") || !getenv("RESIDENT_VTCM"))
            throw std::runtime_error("expect private reader with shared slots");
        int f=number(argv[2],2,4),mode=number(argv[3],24,latest_mode);
        int seconds=number(argv[4],1,15),hz=number(argv[5],15,120);
        int w=number(argv[6],1,4),corner=number(argv[7],1,3);
        int flags=H==720?3:18;
        number(getenv("RESIDENT_VTCM"),flags,flags);
        number(argv[8],0,0);
        link::Child child;
        using zerofg_hexagon::Generator;
        zerofg_hexagon::Options opts{{W,H},present::packed,mode,w,corner};
        check(Generator::supports(opts),"unsupported client options");
        fprintf(stderr,"resident geometry=%dx%d pitch=%d\nlocal memory flags=%d\n",W,H,pitch,flags);
        present::surface::run_session(argv[1],f,mode,seconds,hz,false,[&](present::Device& device){
            auto controller=Generator::open(device,child.start(getenv("RESIDENT_OWNER")),opts);
            if(getenv("RESIDENT_IDLE_SETUP")){
                uint64_t begin=link::mono();
                std::this_thread::sleep_for(std::chrono::seconds(23));
                fprintf(stderr,"link idle_ns=%llu\n",(unsigned long long)(link::mono()-begin));
            }
            return controller;
        });
        if(!child.reap())throw std::runtime_error("owner exit status");
        fprintf(stderr,"link reaped=1\nresident done factor=%d mode=%d rounds=%d hz=%d workers=%d corner=%d\n",
                f,mode,seconds,hz,w,corner);
    }catch(const std::exception& e){
        fprintf(stderr,"host failed: %s\n",e.what());
        return 1;
    }
}
