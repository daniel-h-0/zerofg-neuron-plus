// No Android or Qualcomm dependencies. Also exercise message boundaries
// and child reaping, which are independent of the pixel arithmetic.
#ifdef NDEBUG
#error Keep assertions enabled
#endif
#include "launch.hpp"
#include <cassert>
#include <cstdlib>
#include <sys/socket.h>
#include <sys/wait.h>
#include <cstdio>
using namespace zr::link;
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
    validation();
    lengths();
    pause_contract();
    lifecycle(argv[0]);
    puts("Link packet validation, boundaries, child exit and closed sockets passed");
}
