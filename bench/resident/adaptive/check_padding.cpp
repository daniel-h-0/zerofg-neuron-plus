// The high words of each fixed overlay group are empty until spread().
// This is also a small standalone Hexagon simulator check.
#include <cstdio>
#include <cstring>
#include "pipeline.h"
#ifdef __hexagon__
#include "qurt.h"
#endif
using namespace zr;
using namespace zr::adaptive;

static int check(){
    using O=fixed::Overlay;
    static State state{};
    static O overlay{};
    // A quiet patch before a checkerboard continuing into the next
    // group. A 128-byte vector includes more than the current group's
    // valid cells. No bit from that tail may become a neighbor flag.
    for(auto& g:state.g)for(int y=0;y<qh;y++)for(int x=0;x<qw;x++)
        g.y[y][x+edge]=(x>=4*O::width && ((x^y)&1))?230:20;
    int cases=0;
    for(int marked=0;marked<2;marked++){
        for(int row=0;row<ny;row++){
            int index=row*O::groups;
            auto& map=overlay.part[row][0];
            std::memset(map.value,0xff,sizeof(map.value));
            if(marked)overlay.build<true>(state,index,6);
            else overlay.build<false>(state,index,6);
            if(!overlay.used[row][0] || map.value[0])return 1;
            if(overlay.region(0,32*row,true)!=O::Empty)return 2;
            for(int i=2*O::width;i<32;i++)if(map.value[i])return 3;
            cases++;
        }
        overlay.spread();
        int first=0;
        while(first<2*O::width && !overlay.part[1][0].value[first])first++;
        if(!first || first>=2*O::width)return 4;
        int x=16*(first-1);
        if(overlay.region(x,32)!=O::Empty || overlay.region(x,32,true)!=O::Nearby)return 5;
    }
    std::printf("fixed overlay %d rows passed at %d\n",cases,H);
    return 0;
}
int main(){
#ifdef __hexagon__
    if(qurt_hvx_lock(QURT_HVX_MODE_128B)!=QURT_EOK)return 6;
#endif
    int result=check();
#ifdef __hexagon__
    qurt_hvx_unlock();
#endif
    return result;
}
