// No Android or Qualcomm dependencies. Also exercise message boundaries
// and child reaping, which are independent of the pixel arithmetic.
#ifdef NDEBUG
#error Keep assertions enabled
#endif
#include "launch.hpp"
#include "timing.hpp"
#include <cassert>
#include <cstdlib>
#include <sys/socket.h>
#include <sys/wait.h>
#include <cstdio>
using namespace zr::link;
static void timing(){
    Timing t;
    zfn_pair_timing result{};
    result.b_id=9;
    auto unavailable=[&](){
        assert(t.read(17,12,result)==ZFN_INVALID);
        assert(!result.a_id && !result.b_id && !result.round_trip_ns && !result.draw_ticks && !result.cut);
    };
    unavailable();
    t.complete(41,42,false);
    const int marks[]={1,3,6,6,11,20};
    for(int i=0;i<6;i++)t.marks[i]=marks[i];
    t.marks[10]=1;
    assert(t.read(17,12,result)==ZFN_OK);
    assert(result.a_id==41 && result.b_id==42 && result.round_trip_ns==17 && result.owner_ns==12);
    assert(result.input_ticks==1 && result.prepare_ticks==2 && result.search_ticks==3 &&
           result.plan_ticks==0 && result.draw_ticks==5 && result.flush_ticks==9 && result.cut==1);
    t.complete(42,43,true);
    unavailable();
    t.complete(43,44,false);
    assert(t.read(12,17,result)==ZFN_INVALID && !result.b_id);
    t.marks[10]=-1;
    unavailable();
    t.marks[10]=0;
    for(int i=0;i<6;i++){
        t.marks[i]=i?marks[i-1]-1:-1;
        unavailable();
        t.marks[i]=marks[i];
    }
    assert(t.read(17,17,result)==ZFN_OK && !result.cut && result.b_id==44);
    t={};
    unavailable();
}
static Request frame(){
    Request r{};
    r.serial=17;r.sequence=11;r.mode=35;r.n=5;
    r.order[0]=2;r.order[1]=0;r.order[2]=6;r.order[3]=4;r.order[4]=3;
    return r;
}
static void lifecycle(const char* exe){
    Child child;
    Channel channel(child.start(exe));
    channel.limit(3);
    auto q=frame();
    assert(channel.send(q));
    Reply r{};
    assert(channel.receive(r) && r.serial==q.serial && r.rc==1 && r.marks[10]==3);
    assert(child.reap());
    assert(!child.reap());
    assert(!channel.send(q));
    assert(!channel.receive(r));
    Child missing;
    bool rejected=false;
    try{Channel unused(missing.start("/missing-zerofg-test-only/owner"));}
    catch(...){rejected=true;}
    assert(rejected);
}
static void validation(){
    auto q=frame();
    assert(valid(q,17) && !valid(q,0) && !valid(q,16));
    q.n=3;assert(valid(q,17));
    q.n=4;assert(valid(q,17));
    for(int i=0;i<5;i++)for(int id:{-1,9,1<<24}){
        auto bad=frame();
        bad.order[i]=id;
        assert(!valid(bad,17));
    }
    for(int n:{-1,0,1,2,6,1000}){
        auto bad=frame();bad.n=n;assert(!valid(bad,17));
    }
    q=frame();q.order[1]=2;assert(!valid(q,17));
    q=frame();q.order[4]=6;assert(!valid(q,17));
    q=frame();q.order[3]=1;assert(!valid(q,17));
    q=frame();q.sequence=-1;assert(!valid(q,17));
    q=frame();q.magic=0;assert(!valid(q,17));
    q=frame();q.mode=9;assert(!valid(q,17));
    for(int mode:{10,18,20,22}){q=frame();q.mode=mode;assert(!valid(q,17));}
    for(int mode:{19,23}){q=frame();q.mode=mode;assert(valid(q,17));}
    q=frame();q.mode=zr::latest_mode;assert(valid(q,17));
    ++q.mode;assert(!valid(q,17));
    Request quit{};quit.serial=1;assert(valid(quit,1));
}
static void lengths(){
    int descriptors[2];
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,descriptors));
    Channel a(descriptors[0]),b(descriptors[1]);
    a.limit(1);b.limit(1);
    Request q=frame();
    Request wrong=q;wrong.magic++;
    Reply r{};
    Hello small{};
    assert(a.send(r) && a.send(small) && a.send(wrong) && a.send(q));
    Request next{};
    assert(!b.receive(next) && !b.receive(next) && !b.receive(next));
    assert(b.receive(next) && valid(next,17));
    a.close();
    assert(!b.receive(next));
}
static void completions(){
    // Queue replies before reading to cover a client scheduled too late
    // to overlap the worker. Closing the writer tests incomplete batches.
    constexpr uint32_t id=17;
    for(int k=0;k<15;k++){
        int pair[2];
        assert(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,pair));
        Channel host(pair[0]),owner(pair[1]);
        host.limit(2);
        Reply a{},b{},r{};
        a.serial=~id;a.work_ns=1;
        b.serial=id;b.work_ns=3;b.marks[2]=9;
        bool split=k!=8 && k!=9;
        uint64_t start=mono();
        if(k==1)a.serial=id;
        if(k==2)a.magic=0;
        if(k==3)a.rc=4;
        if(k==4)b.rc=7;
        if(k==5)b.serial=id+1;
        if(k==6)b.serial=~id;
        if(k==7)b.magic=0;
        if(k==10)a.work_ns=UINT64_MAX;
        if(k==11)b.work_ns=0;
        if(k==13)assert(owner.send(Hello{}));
        if(k!=8)assert(owner.send(a));
        if(k!=12)assert(owner.send(b));
        owner.close();
        int calls=0;
        auto signal=[](void* p)noexcept{++*static_cast<int*>(p);};
        void (*notify)(void*)=signal;
        if(k==14)notify=nullptr; // ordinary blocking API on a negotiated link
        bool ok=host.completion(id,split,start,r,notify,&calls);
        assert(ok==(k==0 || k==8 || k==14));
        assert(calls==int(k==0 || (k>=4 && k<=7) || k==11 || k==12));
        if(ok)assert(r.marks[2]==9 && r.serial==id);
    }
}
static void pause_contract(){
    int pair[2];
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,pair));
    Channel host(pair[0]),owner(pair[1]);
    host.limit(3);
    owner.limit(20);
    auto seconds=[](Channel& c,int key){
        timeval t{};
        socklen_t n=sizeof(t);
        assert(!getsockopt(c.fd,SOL_SOCKET,key,&t,&n) && n==sizeof(t) && !t.tv_usec);
        return t.tv_sec;
    };
    assert(seconds(owner,SO_RCVTIMEO)==20);
    owner.allow_idle();
    assert(seconds(owner,SO_RCVTIMEO)==0 && seconds(owner,SO_SNDTIMEO)==20);
    assert(seconds(host,SO_RCVTIMEO)==3 && seconds(host,SO_SNDTIMEO)==3);
    Request q{};
    assert(host.send(frame()) && owner.receive(q) && valid(q,17));
    host.close();
    assert(!owner.receive(q));
}
int main(int argc,char** argv){
    if(argc==2){
        Channel c(atoi(argv[1]));
        c.limit(3);
        Request q{};
        if(!c.receive(q) || !valid(q,17))return 2;
        Reply r{};r.serial=q.serial;r.rc=1;r.marks[10]=q.order[4];
        return c.send(r)?0:3;
    }
    timing();
    validation();
    lengths();
    completions();
    pause_contract();
    lifecycle(argv[0]);
    puts("Link packet validation, boundaries, child exit and closed sockets passed");
}
