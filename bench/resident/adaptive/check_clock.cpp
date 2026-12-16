// Source time is independent of the output schedule. Exercise history,
// reset boundaries and a known accelerated trajectory through both releases.
#ifdef NDEBUG
#error Enable assertions
#endif
#include "remaining.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>

using namespace zr;
using namespace zr::adaptive;

namespace {
View turn(float displacement){
    View v{};
    v.valid=v.guide=v.continuity=true;
    v.ratio=.1f;
    v.relative=.2f;
    v.model.p[0]=displacement;
    return v;
}
constexpr unsigned period=16000000;
CameraSequence warm(){
    CameraSequence seq;
    Acceleration a;
    seq.advance(0,true,turn(64),a,period);
    assert(!a.active);
    seq.advance(1,true,turn(72),a,period);
    assert(!a.active && seq.count==2);
    return seq;
}
void boundaries(){
    for(int i=0;i<18;i++){
        auto seq=warm();
        Acceleration a{};
        View v=turn(80);
        int slot=2;
        unsigned elapsed=period;
        bool whole=true;
        switch(i){
            case 0: break;
            case 1: slot=0;break;
            case 2: slot=4;break;
            case 3: elapsed=0;break;
            case 4: elapsed=period*3;break;
            case 5: v.valid=false;break;
            case 6: v.partial=true;break;
            case 7: v.translation=true;break;
            case 8: v.guide=false;break;
            case 9: v.continuity=false;break;
            case 10: v.ratio=.45f;break;
            case 11: v.model.shape=View::Model::Depth;break;
            case 12: v=turn(-80);break;
            case 13: v=turn(0);break;
            case 14: v=turn(64);break;
            case 15: whole=false;break;
            case 16: v.model.p[6]=48;break;
            case 17: v.model.p[7]=-72;break;
        }
        a.active=true;
        seq.advance(slot,whole,v,a,elapsed);
        assert(a.active==(i==0));
        if(!i)assert(a.change.p[0]==8);
    }
    // Piecewise gaps of 1, 2 and 1 ticks at constant acceleration.
    // Integrate v(t) = 60 + 8*t over each actual interval.
    CameraSequence clock;
    Acceleration a;
    clock.advance(0,true,turn(64),a,period);
    clock.advance(1,true,turn(152),a,2*period);
    clock.advance(2,true,turn(88),a,period);
    assert(a.active && View::absf(a.change.p[0]-8)<.001f);
    clock.advance(3,true,turn(96),a,period);
    assert(a.active && a.change.p[0]==8);
    // After an earlier strong reversal, two same-direction slopes
    // alone do not make the underlying turn smooth. Let it recover.
    for(int first:{80,75,64}){
        CameraSequence alt;
        alt.advance(0,true,turn(first),a,period);
        alt.advance(1,true,turn(72),a,period);
        alt.advance(2,true,turn(80),a,period);
        alt.advance(3,true,turn(88),a,period);
        assert(a.active==(first!=80));
        if(a.active)assert(a.change.p[0]==(first==75?4:8));
        alt.advance(4,true,turn(96),a,period);
        assert(a.active && a.change.p[0]==8);
    }
    // Different gaps at constant speed cannot produce acceleration.
    for(int i=0;i<8;i++){
        unsigned gap=2+(i*5)%3;
        clock.advance(i,true,turn(32*gap),a,period*gap);
        assert(!a.active);
    }
}

using Bytes=std::vector<uint8_t>;
void draw(Work& w,Bytes& scratch,bool prepared){
    if(H==1080){
        Bands b{w,scratch.data(),w.job,true};
        int rc=b.execute([](Bands::Stage,auto fn,void* ctx,int n){
            for(int i=n;i-->0;)fn(ctx,i,i%4);
            return 0;
        },prepared);
        assert(!rc);
    }else for(int i=draw_tasks;i-->0;)w.render(i);
}

void check(uint32_t schedule,int count){
    auto state=std::make_unique<State>();
    auto plans=std::make_unique<Plans>();
    Bytes a(bytes),b(bytes),out(count*bytes),ref(count*bytes),scratch(Bands::storage);
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        int p=y*pitch+x*4;
        for(int c=0;c<3;c++){
            a[p+c]=uint8_t(17*x+5*y+c);
            b[p+c]=uint8_t(17*(x-80)+5*y+c);
        }
        a[p+3]=b[p+3]=255;
    }
    Job j{state.get(),a.data(),b.data(),out.data(),2,Schedule::clock_mode,2,false};
    assert(j.schedule.set(schedule,count));
    Work w{j,nullptr,count,false,plans.get()};
    w.projected=true;
    w.camera=turn(80);
    auto seq=warm();
    w.follow(seq,period);
    assert(w.acceleration.active && seq.next==3);
    for(int i=0;i<draw_tasks;i++)w.render(i);
    if(!schedule && count==3){
        // The true center moved 39 pixels over the first half interval.
        // Both endpoint taps must shift by +1 pixel from a linear path.
        int p=H/2*pitch+W/2*4;
        assert(!memcmp(j.output(1)+p,a.data()+p-39*4,4));
    }
    ref=out;
    std::fill(out.begin(),out.end(),0x37);
    Remaining save;
    save.take(w,a.data(),b.data());
    draw(w,scratch,false);
    assert(!memcmp(out.data(),ref.data(),bytes));
    assert(std::all_of(out.begin()+bytes,out.end(),[](uint8_t b){return b==0x37;}));
    std::fill(out.begin(),out.begin()+bytes,0x73);
    std::fill(scratch.begin(),scratch.end(),0x29);
    seq={};
    w.acceleration={};
    auto tail=save.restore(*plans);
    assert(tail.acceleration.active);
    draw(tail,scratch,true);
    assert(std::all_of(out.begin(),out.begin()+bytes,[](uint8_t b){return b==0x73;}));
    assert(!memcmp(out.data()+bytes,ref.data()+bytes,(count-1)*bytes));
    for(int i=0;i<4;i++){
        w.job.cut=i==0;
        w.job.mode=Schedule::clock_mode-(i==1);
        w.projected=i!=2;
        seq=warm();
        w.follow(seq,i==3?0:period);
        assert(!w.acceleration.active && !seq.count);
    }
}
}
int main(){
    boundaries();
    check(0,3);
    check(0xfe7f01ffu,3);
    check(0x00040105u,2);
    std::printf("%dx%d real-frame clock, nonlinear phase and split release passed\n",W,H);
}
