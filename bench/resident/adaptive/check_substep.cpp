// Independent checks for the single-midpoint reconstruction. Force a
// known field so the sampling test cannot pass by taking a camera exit.
#ifdef NDEBUG
#error Run this check with assertions enabled
#endif
#include "bands.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

using namespace zr;
using namespace zr::adaptive;
using Image=std::vector<uint8_t>;

static void arithmetic(){
    for(int i=0;i<8;i++){
        auto w=substep::phases[i];
        assert(w.a+w.b+w.c+w.d==64);
        assert(-w.a+w.c+2*w.d==8*i);
        if(i){
            auto v=substep::phases[8-i];
            assert(w.a==v.d && w.b==v.c && w.c==v.b && w.d==v.a);
        }
        for(int k=0;k<256;k++)assert(w(k,k,k,k)==k);
    }
    for(int a=0;a<256;a++)for(int b=0;b<256;b++){
        for(int t=0;t<256;t++){
            int actual=substep::mix(a,b,t);
            assert(actual>=low(a,b) && actual<=high(a,b));
            assert(actual==substep::mix(b,a,t));
            assert(8*diff(2*actual,a+b)<=diff(a,b)+16);
        }
    }
    for(int z=-8;z<=8;z++){
        int n=substep::Normal::quantize(z*100,800);
        assert(n==(z<0?-1:1)*((diff(z,0)+1)/2));
    }
    // Full rank, a singular window, and a fit outside the one-pixel bound.
    substep::Normal fit{384*56,0,384*56,384*16,-384*32,384*24,384};
    auto a=fit.solve();
    assert(a.x==1 && a.y==-2);
    fit.bx=384*80;
    assert(!fit.solve().x && !fit.solve().y);
    fit={1,1,1,1,1,1,1};
    assert(!fit.solve().x && !fit.solve().y);
    fit={384*127*127,0,384*127*127,-384*127*32,384*127*32,384*32*32,384};
    a=fit.solve();
    assert(a.x==-1 && a.y==1);
}

// A translation of three pixels leaves a half-texel phase on both
// inputs. A fractional translation also exercises the fitted offset.
static int sample(float x,int y,int c){
    return c==3?255:int(128.5f+60*std::sin(1.02f*x+.5f*c)+31*std::cos(.71f*x+.67f*y));
}

static void replay(float shift){
    auto state=std::make_unique<State>();
    auto plans=std::make_unique<Plans>();
    Image a(bytes),b(bytes),before(3*bytes),after(3*bytes);
    for(int y=0;y<H;y++)for(int x=0;x<W;x++)for(int c=0;c<4;c++){
        a[y*pitch+x*4+c]=sample(float(x),y,c);
        b[y*pitch+x*4+c]=sample(x-shift,y,c);
    }
    // One exact, thick screen-space stripe embedded within moving tiles.
    for(int y=0;y<H;y++)for(int x=141;x<149;x++){
        auto at=y*pitch+4*x;
        for(int c=0;c<3;c++)b[at+c]=a[at+c]=c==0?250:10;
    }
    Move v{3,0,0};
    auto& m=plans->middle;
    for(auto& row:m.corner)for(auto& e:row)e=v;
    for(auto& row:m.adjusted)for(auto& e:row)e=v;
    for(auto& row:plans->p)for(auto& p:row)p.main=v;
    Job job{state.get(),a.data(),b.data(),nullptr,0,69,2,false};
    Work work{job,nullptr,1,false,plans.get()};
    auto draw=[&](int count,uint32_t word,bool equal){
        assert(job.schedule.set(word,count));
        work.count=count;
        for(int mode:{69,70}){
            job.mode=mode;
            auto& out=mode==69?before:after;
            std::memset(out.data(),mode,3*bytes);
            job.dest=out.data();
            for(int n=0;n<draw_tasks;n++)work.render(n);
            for(int k=count*bytes;k<3*bytes;k++)assert(out[k]==mode);
        }
        assert(bool(!std::memcmp(before.data(),after.data(),count*bytes))==equal);
    };
    draw(1,0,false);
    long long old=0,now=0;
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        int at=y*pitch+4*x;
        assert(after[at+3]==255);
        if(!std::memcmp(a.data()+at,b.data()+at,4))
            assert(!std::memcmp(before.data()+at,after.data()+at,4));
        if(x<32 || x>=W-32 || y<32 || y>=H/32*32){
            assert(!std::memcmp(before.data()+at,after.data()+at,4));
            continue;
        }
        for(int c=0;c<3;c++){
            int truth=sample(x-shift*.5f,y,c);
            old+=diff(before[at+c],truth);
            now+=diff(after[at+c],truth);
        }
    }
    std::printf("halfway %dx%d shift %.2f absolute %lld -> %lld\n",W,H,shift,old,now);
    assert(now<old);
    Image once(after.begin(),after.begin()+bytes);
    draw(1,0x00000204,false);
    assert(!std::memcmp(once.data(),after.data(),bytes));
    if(shift!=3.f)return;
    draw(1,0x00000104,true);
    draw(1,0x0000050b,true);
    draw(2,0,true);
    draw(3,0,true);
    job.cut=true;
    draw(1,0,true);
    job.cut=false;
    work.camera.valid=work.camera.translation=true;
    draw(1,0,true);
    work.camera.valid=work.camera.translation=false;
    // No support from the crossing grid.
    for(auto& row:m.corner)for(auto& e:row)e={-10,0,0};
    draw(1,0,true);
}

// Exercise the same correction on the full sources and near both ends
// of a local copy. Include a layer, partial agreement and a veto.
static void window(){
    constexpr int first=128;
    Image a(bytes),b(bytes),cache(Bands::storage),expected(bytes),actual(bytes),old(bytes);
    auto state=std::make_unique<State>();
    auto plans=std::make_unique<Plans>();
    uint32_t seed=814;
    auto next=[&](){seed=1664525*seed+1013904223;return uint8_t(seed>>24);};
    for(int p=0;p<bytes;p++){
        a[p]=p%4==3?255:next();
        b[p]=p%4==3?255:next();
    }
    Job full{state.get(),a.data(),b.data(),expected.data(),0,70,2,false};
    Job local=full;
    Work ref{full,nullptr,1,false,plans.get()},part{local,nullptr,1,false,plans.get()};
    Bands bands{part,cache.data(),local,true};
    bands.first=first;
    local.first_row=first;
    local.a=cache.data();
    local.b=cache.data()+Bands::plane;
    local.dest=actual.data()+first*pitch;
    for(int i=0;i<2*Bands::rows/8;i++)bands.fill(i);
    for(int sign:{-1,1})for(int offset:{0,4,7}){
        Move v{sign*9,-sign*23,0},neighbor{v.x+offset,v.y,0};
        auto& m=plans->middle;
        for(auto& row:m.corner)for(auto& e:row)e=neighbor;
        for(auto& row:m.adjusted)for(auto& e:row)e=v;
        for(auto& row:plans->p)for(auto& p:row)p={v,{},false,false,false};
        std::memset(actual.data(),0,bytes);
        std::memset(expected.data(),0,bytes);
        std::memset(old.data(),0,bytes);
        for(int row:{first/32+4,(first+Bands::rows)/32-4}){
            const int i=2*group;
            plans->p[row][i].layers=true;
            bands.base=row*Bands::tasks_per_row+i/group;
            full.mode=69;full.dest=old.data();
            ref.render(bands.base);
            full.mode=70;full.dest=expected.data();
            ref.render(bands.base);
            Bands::dispatch<Bands::Draw>(&bands,0,0);
        }
        assert(actual==expected);
        assert((actual==old)==(offset==7));
    }
}

int main(){
    window();
    arithmetic();
    replay(3.f);
    replay(3.25f);
}
