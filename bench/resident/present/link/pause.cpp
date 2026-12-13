// Private test. Establish a full buffer session and observe the control
// connection through a pause longer than its initial handshake timeout.
#include "../../engine.h"
#include "client.hpp"
#include "launch.hpp"
#include <poll.h>
#include <cstdio>
#include <cstring>

int main(int argc,char** argv){
    using namespace zr;
    try{
        if(argc!=3)return 1;
        bool legacy=!std::strcmp(argv[2],"legacy");
        if(!legacy && std::strcmp(argv[2],"active"))return 2;
        link::Child child;
        int fd=child.start(argv[1]);
        link::Client client(fd,{W,H});
        client.connect(4,1,H==720?3:18);
        pollfd state{fd,POLLIN,0};
        auto start=link::mono();
        int rc=0;
        do{
            const auto elapsed=link::mono()-start;
            if(elapsed>=23000000000ull){rc=0;break;}
            rc=poll(&state,1,int((23000000000ull-elapsed+999999)/1000000));
        }while(rc<0 && errno==EINTR);
        auto elapsed=(link::mono()-start)/1000000;
        fprintf(stderr,"pause ms=%llu poll=%d flags=%d\n",
                (unsigned long long)elapsed,rc,int(state.revents));
        if(legacy){
            if(rc!=1 || !(state.revents&POLLHUP) || elapsed<19000 || child.reap())return 3;
        }else{
            if(rc || elapsed<23000)return 4;
            client.finish();
            if(!child.reap())return 5;
        }
        fprintf(stderr,"pause verified\n");
    }catch(const std::exception& e){
        fprintf(stderr,"idle test: %s\n",e.what());
        return 6;
    }
    return 0;
}
