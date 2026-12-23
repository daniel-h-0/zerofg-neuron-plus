// Independent host probe. Recreate only the quarter image which the worker already has.
#include "select.h"
#include <new>
#include <cstddef>
#ifdef _WIN32
#define PUBLIC __declspec(dllexport)
#else
#define PUBLIC __attribute__((visibility("default")))
#endif
struct Context {sparse::Storage state; zr::Grid grids[2];};
extern "C" PUBLIC std::size_t state_size(){return sizeof(Context);}
extern "C" PUBLIC void begin_history(void* p){new(p) Context{};}
extern "C" PUBLIC int midpoint(void* p,const uint8_t* a,const uint8_t* b,uint8_t* m,
                                uint64_t first,int reset){
    auto& ctx=*static_cast<Context*>(p);
    auto& s=ctx.state;
    if(reset){s.valid=false;return -1;}
    for(int y=0;y<zr::qh;y++){
        zr::shrink(a,ctx.grids[0],y);
        zr::shrink(b,ctx.grids[1],y);
    }
    const bool chain=s.valid && first==s.last;
    for(int k=sparse::tasks-1;k>=0;k--)
        sparse::zone(s,ctx.grids,k,chain,a,b,m);
    s.valid=true;s.last=first+1;
    int count=0;
    for(auto& z:s.zones)for(int key:z.tag)count+=key>=0;
    return count;
}
