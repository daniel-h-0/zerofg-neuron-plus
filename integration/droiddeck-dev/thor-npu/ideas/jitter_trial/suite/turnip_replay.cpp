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
extern "C" int compositor_replay(const char*,int,int,const char*,int,int);
namespace {
void check(bool ok, const char* reason) { if(!ok) throw std::runtime_error(reason); }
#include "private_child.hpp"
int htp=-1, hvx=-1;
}
extern "C" int private_htp(void){int fd=htp;htp=-1;return fd;}
extern "C" int private_hvx(void){int fd=hvx;hvx=-1;return fd;}
int main(int argc,char**argv){
    char cwd[4096];
    if(argc<4 || argc>6 || !getcwd(cwd,sizeof(cwd)))return 2;
    const bool sequence=argc==6;
    if(sequence && strcmp(argv[5],"sequence"))return 2;
    const int height=argc==4 || !strcmp(argv[4],"720") ? 720 :
                       !strcmp(argv[4],"540") ? 540 : 0;
    if(!height)return 2;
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
        int rc=compositor_replay((root+"/driver/").c_str(),frames,runs,argv[3],height,sequence);
        if(htp>=0)close(htp);
        if(hvx>=0)close(hvx);
        bool a=fg.finish(),b=sr.finish();
        if(rc || !a || !b)throw std::runtime_error("owner drain");
        printf("PASS %s=%d\n",direct?"frames":"pairs",runs);
    }catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what()); return 1;}
}
