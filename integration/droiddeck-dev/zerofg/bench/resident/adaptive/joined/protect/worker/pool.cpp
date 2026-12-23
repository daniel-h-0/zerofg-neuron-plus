// Pool-level harness. Reuse the parent stress input and full-buffer signatures.
#define main single_band_unused
#include "../bench.cpp"
#undef main
#ifdef __hexagon__
#include "tf_common.h"
#include "tf_pool.h"
#include "AEEStdErr.h"
#else
constexpr int AEE_EBADPARM=1,AEE_ENOMEMORY=2;
struct tf_pool {};
static void* tf_alloc(size_t n){return reserve(int(n));}
template<class F> int tf_pool_run(tf_pool*,F f,void* run,int n){
    for(int k=n-1;k>=0;k--)f(run,k,0);
    return 0;
}
#endif
#include "transaction.h"
namespace protect {const unsigned enabled=1;}

extern "C" int main(int argc,char** argv){
    if(argc!=2)return 1;
    tf_pool pool{};
#ifdef __hexagon__
    if(tf_pool_init(&pool,4,0,0))return 2;
#endif
    auto* a=(uint8_t*)reserve(bytes);
    auto* b=(uint8_t*)reserve(bytes);
    auto* m=(uint8_t*)reserve(bytes);
    auto* mem=reserve(sizeof(State));
    if(!a||!b||!m||!mem)return 3;
    auto* dummy=new(mem) State;
    fill(a,b,m,*dummy);
    free(mem);
    FILE* f=fopen(argv[1],"wb");
    if(!f)return 4;
    protect::Context* state=nullptr;
    for(int i=0;i<5;i++){
        int ids[3]={i&1,1-(i&1),3};
        protect::Ticket request(state,i);
        auto start=ticks();
        int rc=request.draw(state,pool,70,0x102,ids,1,false,a,b,m);
        auto elapsed=ticks()-start;
        if(request.finish(rc) || !state || !state->history.valid || state->history.last!=uint64_t(i+1))
            return 5;
        printf("pool pass=%d ticks=%llu\n",i,elapsed);
        if(i==0 || i==3 || i==4){
#ifdef __hexagon__
            if(qurt_hvx_lock(QURT_HVX_MODE_128B)!=QURT_EOK)return 6;
#endif
            // Use the same logical image region as band(), excluding untouched border rows.
            if(!signature(f,m,bytes) || !signature(f,state->history.cells[4],(height-8)*width))return 7;
#ifdef __hexagon__
            qurt_hvx_unlock();
#endif
        }
        uint8_t* temp=a;a=b;b=temp;
    }
    if(fclose(f))return 8;
#ifdef __hexagon__
    tf_pool_destroy(&pool);
#endif
    protect::destroy(state);
    free(m);free(b);free(a);
    return 0;
}
