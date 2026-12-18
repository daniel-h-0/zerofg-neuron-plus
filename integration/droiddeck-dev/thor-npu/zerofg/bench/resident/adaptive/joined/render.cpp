// Offline scalar midpoint oracle for the renderer. Only resolved real
// images arrive on stdin. No phase labels, masks or reference images.
#include "../pipeline.h"
#include "edge.h"
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

using namespace zr;
using namespace zr::adaptive;
static_assert(H==1080);

int main(int argc,char** argv){
    bool edge=argc==2 && !std::strcmp(argv[1],"70-edge");
    if(argc!=2 || (!edge && std::strcmp(argv[1],"69") && std::strcmp(argv[1],"70")))return 2;
    const int mode=argv[1][0]=='7'?70:69;
#ifdef _WIN32
    if(_setmode(_fileno(stdin),_O_BINARY)<0 || _setmode(_fileno(stdout),_O_BINARY)<0)return 3;
#endif
    auto state=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    auto plans=std::make_unique<Plans>();
    std::vector<uint8_t> a(bytes),b(bytes),out(bytes);
    if(std::fread(a.data(),1,bytes,stdin)!=bytes)return 4;
    for(int i=0;;i++){
        size_t n=std::fread(b.data(),1,bytes,stdin);
        if(!n && i && std::feof(stdin) && !std::ferror(stdin))return std::fflush(stdout)?5:0;
        if(n!=bytes || i>=512)return 4;
        Job j{state.get(),a.data(),b.data(),out.data(),i,mode,2,false};
        if(!j.schedule.set(0x102,1))return 6; // the inline 1/2 schedule
        Work w{j,levels.get(),1,true,plans.get()};
        w.run();
        if(edge && !j.cut)joined::anchor(a.data(),b.data(),out.data(),W,H);
        if(std::fwrite(out.data(),1,bytes,stdout)!=bytes)return 5;
        a.swap(b);
    }
}
