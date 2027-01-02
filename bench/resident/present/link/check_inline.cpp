// Exercise the SDK-free C entry points through real shared AHBs. Tests
// deliberately use blocking CPU locks. No timing claims from this probe.
#include "timing.h"
#include "launch.hpp"
#include "../../adaptive/pipeline.h"
#include <android/hardware_buffer.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>
using namespace zr;

namespace {
void check(bool ok,const char* msg){if(!ok)throw std::runtime_error(msg);}
using Session=std::unique_ptr<zfn_session,decltype(&zfn_close)>;
constexpr zfn_options options{W,H,zr::latest_mode,4,1};
void access(zfn_session* session,int slot,uint8_t* data,bool write){
    void* dst=nullptr;
    auto handle=zfn_image(session,slot);
    uint64_t use=write?AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY:AHARDWAREBUFFER_USAGE_CPU_READ_RARELY;
    check(handle && !AHardwareBuffer_lock(handle,use,-1,nullptr,&dst),"lock");
    if(dst){
        if(write)std::memcpy(dst,data,bytes);
        else std::memcpy(data,dst,bytes);
    }
    check(!AHardwareBuffer_unlock(handle,nullptr) && dst,"unlock");
}
void invalid(zfn_session* s,bool clocked){
    zfn_pair p={1,2,0,1,2,{3,4,0},{.25f,.75f,0}};
    auto bad=[&](zfn_pair t){
        int rc=clocked?zfn_generate_clocked(s,&t,0,1,nullptr,nullptr):zfn_generate(s,&t);
        check(rc==ZFN_INVALID,"invalid request");
    };
    if(clocked){
        check(zfn_generate(s,&p)==ZFN_INVALID,"missing time");
        check(zfn_generate_clocked(s,&p,1,1,nullptr,nullptr)==ZFN_INVALID,"same time");
        check(zfn_generate_clocked(s,&p,2,1,nullptr,nullptr)==ZFN_INVALID,"past time");
        check(zfn_generate_clocked(s,&p,0,1ull<<32,nullptr,nullptr)==ZFN_INVALID,"long time");
    }else check(zfn_generate_clocked(s,&p,0,1,nullptr,nullptr)==ZFN_INVALID,"unnegotiated time");
    auto t=p;t.a=t.b;bad(t);
    t=p;t.b=4;bad(t);
    t=p;t.a_id=t.b_id;bad(t);
    t=p;t.count=4;bad(t);
    t=p;t.output[0]=1;bad(t);
    t=p;t.output[0]=4;bad(t);
    t=p;t.output[0]=9;bad(t);
    t=p;t.phase[0]=t.phase[1];bad(t);
    t=p;t.phase[0]=0;bad(t);
    t=p;t.phase[1]=1;bad(t);
    check(!zfn_image(s,-1) && !zfn_image(s,9),"buffer index");
}
void run(const char* path,const char* source,bool reject,bool split,bool clocked,bool lease){
    link::Child child;
    zfn_session* s=nullptr;
    auto open=split?zfn_open_progressive:zfn_open;
    int fd=child.start(path);
    int rc=lease?zfn_open_cached(&s,fd,&options,ZFN_CACHE_PAIR):
           clocked?zfn_open_clocked(&s,fd,&options,split):open(&s,fd,&options);
    Session session(s,zfn_close);
    if(reject){
        check(rc==ZFN_FAILED && !s && !child.reap(),"incompatible peer");
        puts("unsupported timing rejected");
        return;
    }
    check(!rc && s,"open");
    zfn_pair_timing timing{};
    check(zfn_last_timing(s,&timing)==ZFN_INVALID && !timing.b_id,"no initial timing");
    invalid(s,clocked);
    adaptive::CameraSequence sequence;
    int slot=0;
    uint64_t ns=0;
    auto state=std::make_unique<State>();
    auto levels=std::make_unique<adaptive::Eighth[]>(2);
    std::vector<uint8_t> a(bytes),b(bytes),expected(bytes*outputs),read(bytes),empty(bytes),guard(bytes,0x57);
    std::unique_ptr<FILE,decltype(&std::fclose)> f(std::fopen(source,"rb"),std::fclose);
    check(f && std::fread(a.data(),1,bytes,f.get())==bytes,"source A");
    // Some batches have fewer outputs than display ticks. Some request
    // the ordinary phases through a non-canonical denominator.
    struct Step {int span,count,num[3];};
    constexpr Step cases[]={{3,1,{2}},{4,2,{1,3}},{5,3,{1,3,4}},{8,3,{2,4,6}},
                            {7,3,{3,5,6}},{3,2,{1,2}},{2,1,{1}},{6,1,{1}},
                            {11,2,{8,10}},{255,3,{1,127,254}}};
    int ia=2;
    access(s,ia,a.data(),true);
    access(s,8,guard.data(),true);
    uint64_t id=42;
    int compared=0,changed=0,peak=0,released=0;
    std::vector<uint8_t> head(bytes);
    for(unsigned i=0;i<std::size(cases);i++){
        auto& t=cases[i];
        int ib=(ia+1)%3;
        if(i==3){
            zfn_reset(s);
            check(zfn_last_timing(s,&timing)==ZFN_INVALID && !timing.b_id,"reset timing");
        }
        if(i==6){ // overwrite A at its old slot under a different content ID
            check(std::fread(a.data(),1,bytes,f.get())==bytes,"discontinuity");
            access(s,ia,a.data(),true);
            id+=13;
        }
        if(i==8){ // same content moved to another real slot
            ia=(ia+2)%3;
            access(s,ia,a.data(),true);
        }
        check(std::fread(b.data(),1,bytes,f.get())==bytes,"source B");
        access(s,ib,b.data(),true);
        zfn_pair pair{id,id+1,ia,ib,unsigned(t.count),{},{}};
        uint32_t word=t.span;
        for(int k=0;k<t.count;k++){
            pair.output[k]=3+int((2*i+3*k)%5);
            access(s,pair.output[k],empty.data(),true);
            pair.phase[k]=float(t.num[k])/t.span;
            word|=uint32_t(t.num[k])<<(8+8*k);
        }
        // Read every byte on notification and compare it again on return.
        // This deliberately slow consumer tests the fence, never timing.
        struct Audit {
            AHardwareBuffer* p;
            uint8_t* bytes_out;
            int calls;
            bool ok;
        } audit{zfn_image(s,pair.output[0]),head.data(),0,false};
        auto early=[](void* opaque)noexcept{
            auto& a=*static_cast<Audit*>(opaque);
            void* src=nullptr;
            ++a.calls;
            if(AHardwareBuffer_lock(a.p,AHARDWAREBUFFER_USAGE_CPU_READ_RARELY,-1,nullptr,&src))return;
            if(src)std::memcpy(a.bytes_out,src,bytes);
            a.ok=!AHardwareBuffer_unlock(a.p,nullptr) && src;
        };
        unsigned elapsed=i%2?25000000:16666667;
        if(clocked){
            if(i==5)++ns; // same slot and identity, different sample time
            if(i==3 || i==5 || i==6 || i==8)slot=0;
            zfn_ready callback=split?+early:nullptr;
            check(zfn_generate_clocked(s,&pair,ns,ns+elapsed,callback,&audit)==ZFN_OK,"clocked");
            ns+=elapsed;
        }else if(split){
            check(zfn_generate_progressive(s,&pair,early,&audit)==ZFN_OK,"progressive generation");
        }
        if(split){
            check(audit.calls==(t.count>1) && (!audit.calls || audit.ok),"notification");
            released+=audit.calls;
        }else{
            check(zfn_generate_progressive(s,&pair,early,&audit)==ZFN_INVALID && !audit.calls,"no negotiation");
            if(!clocked)check(zfn_generate(s,&pair)==ZFN_OK,"generate");
        }
        int status=zfn_last_timing(s,&timing);
        if(split && t.count>1)check(status==ZFN_INVALID && !timing.b_id,"split timing");
        else check(status==ZFN_OK && timing.a_id==pair.a_id && timing.b_id==pair.b_id &&
                   timing.round_trip_ns>=timing.owner_ns && timing.owner_ns>0,"pair timing");
        if(lease)std::printf("pair=%u round_trip_ns=%llu owner_ns=%llu cut=%u "
                             "input_prepare_search_plan_draw_flush_ticks=%u,%u,%u,%u,%u,%u\n",
                             i,(unsigned long long)timing.round_trip_ns,(unsigned long long)timing.owner_ns,
                             timing.cut,timing.input_ticks,timing.prepare_ticks,timing.search_ticks,
                             timing.plan_ticks,timing.draw_ticks,timing.flush_ticks);
        Job job{state.get(),a.data(),b.data(),expected.data(),slot,zr::latest_mode,2,false};
        check(job.schedule.set(word,t.count),"reference schedule");
        adaptive::Work reference{job,levels.get(),t.count};
        if(clocked){reference.run(&sequence,elapsed);++slot;}
        else reference.run();
        for(int k=0;k<t.count;k++){
            access(s,pair.output[k],read.data(),false);
            check(read!=empty,"unwritten slot");
            if(!k && audit.calls)check(read==head,"first output overwritten");
            int different=0,largest=0;
            for(int j=0;j<bytes;j++){
                int d=std::abs(int(read[j])-int(expected[k*bytes+j]));
                different+=d!=0;
                largest=std::max(largest,d);
            }
            changed+=!!different;++compared;
            peak=std::max(peak,largest);
            std::printf("item=%u step=%d span=%d slot=%d diff=%d peak=%d\n",
                        i,t.num[k],t.span,pair.output[k],different,largest);
        }
        access(s,ia,read.data(),false);check(a==read,"input A changed");
        access(s,ib,read.data(),false);check(b==read,"input B changed");
        access(s,8,read.data(),false);check(guard==read,"idle buffer changed");
        a.swap(b);ia=ib;id++;
    }
    check(zfn_close(session.release())==ZFN_OK && child.reap(),"close");
    if(split)std::printf("released=%d\n",released);
    std::printf("inline verified height=%d batches=%zu images=%d changed=%d peak=%d\n",
                H,std::size(cases),compared,changed,peak);
}
}
int main(int argc,char** argv){
    try{
        if(argc<3 || argc>4)return 2;
        bool first=argc==4 && !std::strcmp(argv[3],"first");
        bool clocked=argc==4 && !std::strcmp(argv[3],"clocked");
        bool both=argc==4 && !std::strcmp(argv[3],"clocked-first");
        bool lease=argc==4 && !std::strcmp(argv[3],"pair");
        if(argc==4 && !first && !clocked && !both && !lease)return 2;
        run(argv[1],argv[2],!std::strcmp(argv[2],"reject"),first||both,clocked||both,lease);
        return 0;
    }catch(const std::exception& e){
        std::fprintf(stderr,"probe error: %s\n",e.what());
        return 3;
    }
}
