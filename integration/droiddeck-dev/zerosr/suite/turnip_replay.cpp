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
extern "C" int compositor_replay(const char*,int,int,const char*,int,int,int);
namespace {
void check(bool ok, const char* reason) { if(!ok) throw std::runtime_error(reason); }
#include "private_child.hpp"
int htp=-1, hvx=-1;
// Retain the legacy height argument. Explicit WxH also covers odd and
// asymmetric sources. Reject invalid requests before starting a service.
bool replay_size(const char *arg,int &width,int &height) {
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
    return zsr_side(width,height,1920,1080)!=0;
}
}
extern "C" int private_htp(void){int fd=htp;htp=-1;return fd;}
extern "C" int private_hvx(void){int fd=hvx;hvx=-1;return fd;}
int main(int argc,char**argv){
    char cwd[4096];
    if(argc<4 || argc>6 || !getcwd(cwd,sizeof(cwd)))return 2;
    const bool sequence=argc==6;
    if(sequence && strcmp(argv[5],"sequence"))return 2;
    int width,height;
    if(!replay_size(argc==4?"720":argv[4],width,height))return 2;
    setvbuf(stdout,nullptr,_IOLBF,0);
    signal(SIGPIPE,SIG_IGN);
    const int frames=atoi(argv[1]),runs=atoi(argv[2]);
    if((sequence && (frames<24 || strstr(argv[3],"60j"))) || frames<4 || frames>128 || runs<2 || runs>600)return 2;
    try {
        std::string root=cwd;
        Child sr,fg;
        const bool direct = !strncmp(argv[3],"sr",2);
        if(!strncmp(argv[3],"npu",3) || !strncmp(argv[3],"srnpu",5))
            htp=sr.start(root+"/npu_sr","zsr_npud",true);
        if(!direct)hvx=fg.start(root+"/neuron_fg","owner1080",false);
        int rc=compositor_replay((root+"/driver/").c_str(),frames,runs,argv[3],width,height,sequence);
        if(htp>=0)close(htp);
        if(hvx>=0)close(hvx);
        bool a=fg.finish(),b=sr.finish();
        if(rc || !a || !b)throw std::runtime_error("owner drain");
        printf("PASS %s=%d\n",direct?"frames":"pairs",runs);
    }catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what()); return 1;}
}
