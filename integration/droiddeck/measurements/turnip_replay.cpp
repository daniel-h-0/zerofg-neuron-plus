// Private lab only. Spawn both isolated services before the Vulkan driver creates threads.
#include <sys/socket.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <stdexcept>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <cstring>
extern "C" int compositor_replay(const char*,int,int,const char*);
namespace {
void check(bool ok, const char* reason) { if(!ok) throw std::runtime_error(reason); }
#include "private_child.hpp"
int htp=-1, hvx=-1;
}
extern "C" int private_htp(void){int fd=htp;htp=-1;return fd;}
extern "C" int private_hvx(void){int fd=hvx;hvx=-1;return fd;}
int main(int argc,char**argv){
    char cwd[4096];
    if(argc!=4 || !getcwd(cwd,sizeof(cwd)))return 2;
    setvbuf(stdout,nullptr,_IOLBF,0);
    signal(SIGPIPE,SIG_IGN);
    const int frames=atoi(argv[1]),runs=atoi(argv[2]);
    if(frames<4 || frames>128 || runs<2 || runs>600)return 2;
    try {
        std::string root=cwd;
        Child sr,fg;
        if(strncmp(argv[3],"npu",3)==0)htp=sr.start(root+"/npu_sr","zsr_npud",true);
        hvx=fg.start(root+"/neuron_fg","owner1080",false);
        int rc=compositor_replay((root+"/driver/").c_str(),frames,runs,argv[3]);
        if(htp>=0)close(htp);
        if(hvx>=0)close(hvx);
        bool a=fg.finish(),b=sr.finish();
        if(rc || !a || !b)throw std::runtime_error("owner drain");
        printf("PASS pairs=%d\n",runs);
    }catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what()); return 1;}
}
