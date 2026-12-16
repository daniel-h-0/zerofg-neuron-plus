#ifdef NDEBUG
#error Enable assertions
#endif
#include "interval.hpp"
#include "wire.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>
#include <sys/socket.h>

using namespace zr;
using namespace zr::link;

static void expect(float a,float b,float c,int count,int den){
    float phases[]={a,b,c};
    uint32_t w=encode(phases,count);
    assert(w && Schedule::valid(w,count) && int(w&255)==den);
    Schedule grid;
    assert(grid.set(w,count));
    for(int i=0;i<count;i++)assert(std::abs(grid.time(count,i)-phases[i])<=.5/255);
}
// The vector renderer uses these taps and weights for every legal
// noncanonical phase. Cover both signs, half ties on the integer path,
// subpixel floors, and mixed batches containing thirds or quarters.
static void division(){
    for(int d=2;d<=255;d++){
        for(unsigned i=0;i<=65536;i++)
            assert(phase_math::divide(i,d)==int(i/unsigned(d)));
        for(unsigned i=(1u<<24)-1024;i<(1u<<24);i++)
            assert(phase_math::divide(i,d)==int(i/unsigned(d)));
        for(int i=-65536;i<=65536;i++){
            assert(phase_math::floor(i,d)==(i<0?-((-i+d-1)/d):i/d));
            assert(phase_math::nearest(i,d)==(i<0?-((-i+d/2)/d):(i+d/2)/d));
        }
        for(int n=1;n<d;n++){
            int code=Schedule::code(n,d);
            if(code<=5){
                assert(code==1 ? n*4==d : code==2 ? n*2==d : code==3 ? n*4==3*d :
                       code==4 ? n*3==d : code==5 && n*3==2*d);
            }else{
                assert(Schedule::weight(code)==(n*256+d/2)/d);
                assert(Schedule::numerator(code)==n && Schedule::denominator(code)==d);
            }
        }
    }
}
static void fractions(){
    expect(.25f,.5f,.75f,3,4);
    expect(1.f/3,2.f/3,0,2,3);
    expect(2.f/3,0,0,1,3);
    expect(.25f,.75f,0,2,4);
    expect(.2f,.6f,.8f,3,5);
    expect(1.f/255,127.f/255,254.f/255,3,255);
    for(int d=2;d<=255;d++){
        for(int i=1;i<d;i++){
            float t=float(i)/d;
            uint32_t word=encode(&t,1);
            assert(word && (word&255)*uint32_t(i)==(word>>8)*uint32_t(d));
        }
    }
    for(int d=2;d<=32;d++)for(int i=1;i<d;i++)for(int j=i+1;j<d;j++)for(int k=j+1;k<d;k++){
        float a[]={float(i)/d,float(j)/d,float(k)/d};
        uint32_t word=encode(a,3);
        assert(word && Schedule::valid(word,3));
        int indices[]={i,j,k};
        for(int slot=0;slot<3;slot++)
            assert(int((word>>(8+8*slot))&255)*d==int(word&255)*indices[slot]);
    }
    float p[]={0,.5f,.9f};
    for(float v:{0.f,-.5f,1.f,1.3f,.5f,.8f,1.e-9f,.4999999f,
                 std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}){
        p[0]=v;
        assert(!encode(p,3));
    }
    p[0]=.01f;
    assert(!encode(nullptr,3) && !encode(p,0) && !encode(p,4) && !encode(p,unsigned(-1)));
    assert(encode(p,3));
}
static void records(){
    int pair[2];
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,pair));
    Channel c(pair[0]),d(pair[1]);
    c.limit(2);d.limit(2);
    constexpr int serial=3;
    TimedRequest a{};
    a.batch.serial=serial;
    assert(valid(a,serial) && !valid(a,serial+1));
    a.schedule=0x04030105;
    assert(!valid(a,serial));
    a.batch.n=5;a.batch.mode=latest_mode;
    for(int k=0;k<5;k++)a.batch.order[k]=k+(k>1);
    assert(valid(a,serial));
    TimedRequest b{};
    Request small{};
    assert(c.send(a) && !d.receive(small));
    assert(c.send(a.batch) && !d.receive(b));
    assert(c.send(a) && d.receive(b) && valid(b,serial) && b.schedule==a.schedule);
    assert(c.send(a.batch) && d.receive(small) && valid(small,serial));
    for(uint32_t w:{0u,0x04030005u,0x05030105u,0x03030105u,0x01030405u}){
        b.schedule=w;
        assert(!valid(b,serial));
    }
    b=a;b.batch.mode=51;assert(!valid(b,serial));
    b=a;b.batch.n=4;assert(!valid(b,serial));
    b=a;b.batch.order[3]=4;b.batch.order[4]=4;assert(!valid(b,serial));
    ClockedRequest real{a,16666667},copy{};
    assert(valid(real,serial) && !valid(real,serial+1));
    assert(c.send(real) && d.receive(copy) && valid(copy,serial) && copy.elapsed_ns==16666667);
    assert(c.send(real) && !d.receive(b));
    assert(c.send(real) && !d.receive(small));
    assert(c.send(a) && !d.receive(copy));
    copy=real;copy.timed.batch.mode=Schedule::clock_mode-1;assert(!valid(copy,serial));
    copy=real;copy.elapsed_ns=0;assert(!valid(copy,serial));
    copy=real;copy.elapsed_ns=UINT32_MAX;assert(valid(copy,serial));
    copy=real;copy.timed.schedule=0;assert(!valid(copy,serial));
    copy=real;copy.timed.batch.magic=0;assert(c.send(copy) && !d.receive(real));
    copy={};copy.timed.batch.serial=serial;assert(valid(copy,serial));
    copy.elapsed_ns=1;assert(!valid(copy,serial));
    b=a;b.batch.magic=0;assert(c.send(b) && !d.receive(a));
}

int main(){
    division();
    fractions();
    records();
    std::puts("Inline fraction encoding and mixed packet checks passed");
}
