// Verify all lane kinds against the previous one-strip-at-a-time path.
#include <cstdio>
#include "pipeline.h"
#include "qurt.h"
using namespace zr;
using namespace zr::adaptive;
using P=Project;
constexpr int rows=64;
alignas(128) static uint8_t first[rows*pitch],second[rows*pitch],result[rows*pitch],stock[rows*pitch];
static int compare(){
    constexpr int x=96,y=24;
    for(int row=0;row<rows;row++)for(int col=0;col<224;col++)for(int ch=0;ch<4;ch++){
        int i=row*pitch+4*col+ch;
        first[i]=uint8_t(31*col+47*ch+row*row+col*row);
        int shift=((row/2+col/5)%6);
        second[i]=uint8_t(first[i]+(shift==5?col*row+ch:shift));
    }
    Job test{nullptr,first,second,result,0,70,2,false},ref=test;
    ref.dest=stock;
    // Exercise both uniform and mixed masks, including every ordered
    // pair of adjacent mask values and both monotone tap directions.
    constexpr int count=9+81*2;
    for(int n=0;n<count;n++){
        int end=y+(4<<(n%3)),phase=1+n%5;
        P::Offset a{x,-181+(n*13)%64,33+(n*5)%48},b{x,220-(n*11)%48,-112+(n*7)%48};
        auto l=P::Quarters::from(a,P::Offset(x,-168+n%19,74+n%17),n%2);
        auto r=P::Quarters::from(b,P::Offset(x,188+n%15,-128+n%19),n%2);
        if(n>=90){
            for(int k=0;k<2;k++){
                auto temp=l.tap[k];
                l.tap[k]=l.tap[3-k];
                l.tap[3-k]=temp;
            }
        }
        int flags=0,masks[4];
        constexpr int options[]={0,P::CheckA,P::CheckB,P::CheckA|P::CheckB,P::CheckA|P::Extended,
                                 P::CheckB|P::Extended,P::CheckA|P::CheckB|P::Extended,P::UseA,P::UseB};
        for(int k=0;k<4;k++){
            int code=options[n<9?n:k%2?n%9:((n-9)/9)%9];
            masks[k]=code;
            auto p=l.tap[k],q=r.tap[k];
            if(code==P::UseA)q=P::Offset(-32,0,0);
            if(code==P::UseB)p=P::Offset(-32,0,0);
            int risk=code>=P::UseA?int(P::Replaced):code;
            flags|=risk;
            P::write(ref,x,y,end,0,phase,p,q,8*k,8,false,risk);
        }
        P::recover_four(test,x,y,end,0,phase,l,r,masks,flags);
        for(int z=y;z<end;z++)for(int c=0;c<128;c++){
            int i=z*pitch+x*4+c;
            if(stock[i]!=result[i]){
                std::printf("different n=%d y=%d col=%d mask=%d %d %d\n",n,z,c,masks[c/32],stock[i],result[i]);
                return 1;
            }
        }
    }
    std::printf("packed %d mixed quarter-strip combinations passed at %d\n",count,H);
    return 0;
}
int main(){
    if(qurt_hvx_lock(QURT_HVX_MODE_128B)!=QURT_EOK)return 2;
    int rc=compare();
    qurt_hvx_unlock();
    return rc;
}
