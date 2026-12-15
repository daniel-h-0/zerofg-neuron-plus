// Secondary-layer rounding, border weights and single-owner stores.
#ifdef NDEBUG
#error Run this check with assertions enabled
#endif
#include "stagger.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <vector>
#include <utility>

using namespace zr;
using namespace zr::adaptive;

namespace {
void check_taps(){
    Job j{};
    auto expected=[](int v,int n,int d,int delta,int frac){
        // Work in doubled pixel coordinates. Only an exact half-step
        // may have a non-integer location on this nearest path.
        const int r=(diff(v,0)*n)%d;
        assert(frac==(2*r==d?2:0));
        int error=diff((delta*2+frac/2)*d,-2*n*v);
        assert(error<d);
    };
    for(int d=2;d<=255;d++)for(int n=1;n<d;n++){
        int t=Schedule::code(n,d),rev=Schedule::code(d-n,d);
        for(int i=-48;i<=48;i++){
            Move m{i,(31*i)%95,0};
            j.mode=62;
            Sample a=alternate_tap(j,35,t,m);
            Sample b=alternate_tap(j,35,rev,{-m.x,-m.y,0});
            assert(a.bx-a.ax==m.x && a.by-a.ay==m.y);
            assert(a.ax==b.bx && a.bx==b.ax && a.ay==b.by && a.by==b.ay);
            assert(a.fx==b.fx && a.fy==b.fy);
            expected(m.x,n,d,a.ax-35,a.fx);
            expected(m.y,n,d,a.ay,a.fy);
            j.mode=61;
            Sample old=alternate_tap(j,35,t,m),prior=location<false>(35,t,m);
            assert(old.ax==prior.ax && old.bx==prior.bx && old.ay==prior.ay &&
                   old.by==prior.by && !old.fx && !old.fy);
        }
    }
    Plan p{{13,0,0},{-19,0,0},true,true,false};
    j.mode=62;
    auto alt=alternate_tap(j,35,2,p.second);
    assert(prefer_layer(p,location<true>(35,2,p.main),alt));
    p.main={};
    assert(!prefer_layer(p,location<true>(35,2,p.main),alt));
    p.prefer_main=true;
    assert(prefer_layer(p,location<true>(35,2,p.main),alt));
}

void check_border(){
    constexpr int x0=64,y0=64;
    constexpr int weights[]={31,29,25,19,13,7,3,1};
    std::vector<uint8_t> a(bytes,255),b(bytes,255),output(bytes,255);
    Job j{nullptr,a.data(),b.data(),output.data(),0,62,2,false};
    Plan side{{4,0,0},{},false,false,false};
    for(int test=0;test<5;test++){
        // 0 matches exactly. 1 is stationary. 2 disagrees more than
        // the real pair. 3 exceeds the cap. 4 matches the second layer.
        int offset=test==1?0:test==2?1:test==3?32:4;
        int step=test==3?1:3;
        side.dual=test==4;
        side.main.x=test==4?12:4;
        side.second.x=4;
        for(int y=y0-1;y<=y0+32;y++)for(int x=x0-16;x<=x0+48;x++){
            int i=y*pitch+4*x;
            a[i]=uint8_t((x-32)*step);
            b[i]=uint8_t((x-32-offset)*step);
        }
        for(int dir=0;dir<4;dir++){
            for(int i=0;i<bytes;i+=4)output[i]=17;
            Junction::run(j,x0,y0,y0+32,side,dir,1);
            for(int y=0;y<H;y++)for(int x=0;x<W;x++){
                int i=y*pitch+4*x;
                int want=17;
                if(x>=x0 && x<x0+32 && y>=y0 && y<y0+32 && (test==0 || test==4)){
                    int edge=dir==0?x-x0:dir==1?31-x+x0:dir==2?y-y0:31-y+y0;
                    if(edge<8){
                        int w=weights[edge];
                        want=((64-w)*17+w*a[i-8]+32)/64;
                    }
                }
                assert(output[i]==want && output[i+1]==255 && output[i+2]==255 && output[i+3]==255);
            }
        }
    }
}
void check_support(){
    std::vector<uint8_t> a(bytes),b(bytes);
    Job j{};
    j.a=a.data();j.b=b.data();j.mode=62;
    Plan p{{8,0,0},{0,0,0},true,true,false};
    for(int n:{0,4,5,18}){
        for(int y=0;y<64;y++)for(int x=8;x<128;x++){
            a[y*pitch+4*(x-8)]=b[y*pitch+4*x]=(x&8)?n:0;
        }
        assert(supported_layer(j,1,1,p)==(n>4));
        std::swap(p.main,p.second);
        assert(!supported_layer(j,1,1,p));
        std::swap(p.main,p.second);
    }
}
} // namespace

int main(){
    check_taps();
    check_border();
    check_support();
    std::printf("%dp alternate tap and junction checks passed\n",H);
}
