// Exercise weak-motion evidence independently of the renderer.
#ifdef NDEBUG
#error Run this check with assertions enabled
#endif
#include "change.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <initializer_list>

using namespace zr;
using namespace zr::adaptive;

namespace {
int texture(int x,int y,uint32_t salt=0){
    // Input luma to this test already represents a reduction by eight.
    uint32_t f=(uint32_t(x)+13)*0x85ebca6bu+(uint32_t(y)+23)*0xc2b2ae35u+salt;
    f^=f>>16;f*=0x7feb352du;f^=f>>15;
    return int(f>>25)+48;
}

template<class Pixel>
void fill(Eighth& grid,Pixel pixel){
    for(int y=0;y<eh;y++)for(int x=0;x<512;x++)
        grid.y[y][x]=uint8_t(pixel(bound(x-128,ew-1),y));
}

void weak(State& s,int cost){
    for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
        int dx=((13*x+17*y)%41-20)*8,dy=((7*x+11*y)%17-8)*8;
        s.coarse[y][x]={dx,dy,18*64};
        s.fine[y][x]={dx,dy,cost*384};
    }
}

struct Sequence {
    int fail;
    bool reverse;
    int steps=0;
    int counts[8]{};
    template<class Fn>
    int operator()(Fn fn,void* ctx,int count){
        assert(steps<8 && count>0);
        counts[steps++]=count;
        if(fail==steps)return -100-steps;
        for(int i=0;i<count;i++)fn(ctx,reverse?count-1-i:i,i%4);
        return 0;
    }
};
void expect(const State& state,const Eighth& a,const Eighth& b,bool reset,bool complete=false){
    auto copy=std::make_unique<State>();
    auto pair=std::make_unique<Eighth[]>(2);
    std::memcpy(copy.get(),&state,sizeof state);
    std::memcpy(pair.get(),&a,sizeof a);
    std::memcpy(pair.get()+1,&b,sizeof b);
    for(bool swap:{false,true})for(bool backwards:{false,true}){
        int calls=0;
        for(int fail=0;fail<=calls;fail++){
            Scene scene{state,swap?b:a,swap?a:b};
            Sequence seq{fail,backwards};
            bool cut=!reset;
            int rc=scene.evaluate(cut,[&](auto fn,void* ctx,int n){return seq(fn,ctx,n);});
            if(!fail){
                calls=seq.steps;
                if(rc||cut!=reset)std::fprintf(stderr,"unexpected result %d with %d steps\n",int(cut),calls);
                assert(!rc && cut==reset);
                if(complete){
                    int expected[]={1,11,10,2,16};
                    assert(calls==5 && std::memcmp(seq.counts,expected,sizeof expected)==0);
                }
            }else{
                assert(rc==-100-fail && seq.steps==fail && !cut);
            }
        }
    }
    assert(!std::memcmp(copy.get(),&state,sizeof state));
    assert(!std::memcmp(pair.get(),&a,sizeof a));
    assert(!std::memcmp(pair.get()+1,&b,sizeof b));
}
} // namespace

int main(){
    auto state=std::make_unique<State>();
    auto grids=std::make_unique<Eighth[]>(2);
    auto& a=grids[0];
    auto& b=grids[1];
    auto image=[](int x,int y){return texture(x,y);};
    auto unrelated=[](int x,int y){return texture(x,y,83749);};
    auto hud=[](int x,int y){return x>ew/4 && x<3*ew/4 && y>eh/2 && y<5*eh/6;};
    auto panel=[&](int x,int y,int color){
        int level=((x/2+y/3)&1)?215:85;
        return hud(x,y)?(color+level*2)/3:color;
    };
    weak(*state,16);
    fill(a,image);
    fill(b,unrelated);
    expect(*state,a,b,true,true);
    fill(a,[&](int x,int y){return panel(x,y,image(x,y));});
    fill(b,[&](int x,int y){return panel(x,y,unrelated(x,y));});
    expect(*state,a,b,true);
    weak(*state,38);
    fill(a,image);
    // Mismatched fine tiles and no single global shift. Sparse good
    // vectors in moving regions support a second look. The same number
    // of stationary matches, or large moves over unrelated images,
    // should not be enough.
    fill(a,image);
    fill(b,[&](int x,int y){
        return image(x+((x*4/ew)*6-9),y+(y*3/eh-1)*6);
    });
    for(int i=0;i<Scene::cells;i+=48)state->fine[i/nx][i%nx]={0,0,0};
    expect(*state,a,b,true);
    for(int i=0;i<Scene::cells;i+=48)state->fine[i/nx][i%nx]={24,0,0};
    expect(*state,a,b,false,true);
    fill(b,unrelated);
    expect(*state,a,b,true,true);
    weak(*state,38);
    fill(b,[](int,int){return 0;});
    expect(*state,a,b,true);
    fill(a,[&](int x,int y){return image(x,y)/12;});
    fill(b,[&](int x,int y){return image(x,y)/12+67;});
    expect(*state,a,b,false);
    fill(a,image);
    fill(b,[&](int x,int y){return image(x-9,y+6);});
    expect(*state,a,b,false);
    fill(b,[&](int x,int y){return image(x,y)+56;});
    expect(*state,a,b,false);
    std::printf("%dp scene checks passed\n",H);
}
