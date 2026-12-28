// Private lab only. Spawn both isolated services before the Vulkan driver creates threads.
#include <sys/socket.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <stdexcept>
#include <string>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <charconv>
#define ZSR_NPU_NO_CLIENT
#include "zsr_npu_proto.h"
extern "C" int compositor_replay(const char*,int,int,const char*,int,int,int,int,int);
namespace {
void check(bool ok, const char* reason) { if(!ok) throw std::runtime_error(reason); }
#include "private_child.hpp"
int htp=-1, hvx=-1;
// Retain the legacy height argument. Explicit WxH also covers odd and
// asymmetric sources. Reject invalid requests before starting a service.
bool replay_size(const char *arg,int &width,int &height,int output_height) {
    const char *end=arg+strlen(arg);
    auto first=std::from_chars(arg,end,height);
    if(first.ec!=std::errc{} || height<64 || height>1920)return false;
    if(first.ptr==end)width=height*16/9;
    else {
        if(*first.ptr!='x')return false;
        width=height;
        auto second=std::from_chars(first.ptr+1,end,height);
        if(second.ec!=std::errc{} || second.ptr!=end)return false;
    }
    return zsr_side(width,height,output_height*16/9,output_height)!=0;
}
bool decimal(const char *arg,int &out) {
    const char *end=arg+strlen(arg);
    auto p=std::from_chars(arg,end,out);
    return p.ec==std::errc{} && p.ptr==end;
}
}
extern "C" int private_htp(void){int fd=htp;htp=-1;return fd;}
extern "C" int private_hvx(void){int fd=hvx;hvx=-1;return fd;}
int main(int argc,char**argv){
    char cwd[4096];
    if(argc<4 || argc>6 || !getcwd(cwd,sizeof(cwd)))return 2;
    const bool sequence=argc==6 && !strcmp(argv[5],"sequence");
    int width,height,frames,runs,output_height=1080,pair=0;
    if(!decimal(argv[1],frames) || !decimal(argv[2],runs)) return 2;
    if(argc==6 && !sequence) {
#ifdef ZERO_TRACE_PAIR
        const std::string spec(argv[5]), profile(argv[3]);
        if(spec.rfind("pair=720x",0)==0) output_height=720;
        else if(spec.rfind("pair=1080x",0)!=0) return 2;
        if(!decimal(argv[5]+spec.find('x')+1,pair) || pair<2 || pair>4) return 2;
        if(profile!="any" && profile!="anyj" && profile!="npu" && profile!="npuj" &&
           profile!="npuknots" && profile!="npuknotsj") return 2;
        if(frames<16 || (profile.back()=='j' && frames%4)) return 2;
#else
        return 2;
#endif
    }
    if(!replay_size(argc==4?"720":argv[4],width,height,output_height))return 2;
    setvbuf(stdout,nullptr,_IOLBF,0);
    signal(SIGPIPE,SIG_IGN);
    // The paced pair probe can cover up to 150 seconds at 120 Hz. Keep
    // sequence capture and the unpaced probes at their original limits.
    if((sequence && (frames<24 || strstr(argv[3],"60j"))) || frames<4 || frames>128 ||
       runs<2 || runs>(pair ? 18000/pair : 600))return 2;
    try {
        std::string root=cwd;
        Child sr,fg;
        const bool direct = !strncmp(argv[3],"sr",2);
        const unsigned slots = runs*pair;
        if(!strncmp(argv[3],"npu",3) || !strncmp(argv[3],"srnpu",5))
            htp=sr.start(root+"/npu_sr","zsr_npud",true,output_height,slots);
        if(!direct)hvx=fg.start(root+"/neuron_fg","owner"+std::to_string(output_height),false,output_height,slots);
        int rc=compositor_replay((root+"/driver/").c_str(),frames,runs,argv[3],width,height,sequence,output_height,pair);
        if(htp>=0)close(htp);
        if(hvx>=0)close(hvx);
        bool a=fg.finish(),b=sr.finish();
        if(rc || !a || !b)throw std::runtime_error("owner drain");
        printf("PASS %s=%d\n",direct?"frames":"pairs",runs);
    }catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what()); return 1;}
}
