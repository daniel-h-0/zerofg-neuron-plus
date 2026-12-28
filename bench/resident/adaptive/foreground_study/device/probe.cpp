#include "motion.hpp"
#include "../../check_lattice.h"
#ifdef __ANDROID__
#include "client.hpp"
#include "launch.hpp"
#else
#include "fake.hpp"
#endif
namespace witness {
using zr::link::Client;
using zr::link::Child;
using zr::link::mono;
static bool transfer(Client& c,int id,Frame& data,bool write)noexcept{
#ifdef __ANDROID__
    auto* plane=c.images.buffers[id].buffer;
    void* ptr=nullptr;
    auto usage=write?AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY:AHARDWAREBUFFER_USAGE_CPU_READ_RARELY;
    if(AHardwareBuffer_lock(plane,usage,-1,nullptr,&ptr))return false;
    if(ptr){
        if(write)std::memcpy(ptr,data.data(),data.size());
        else std::memcpy(data.data(),ptr,data.size());
    }
    return !AHardwareBuffer_unlock(plane,nullptr) && ptr;
#else
    auto& mem=c.buffers[id];if(data.size()!=mem.size())return false;
    std::memcpy(write?mem.data():data.data(),write?data.data():mem.data(),data.size());
    return true;
#endif
}
constexpr int order[]={2,0,7,3,8};
constexpr uint32_t packed[]={0x00020104u,0x00030204u,0x05030206u};
using Batch=std::array<Frame,3>;
struct Release{
    Client& c;
    Frame* first;
    Frame* fill;
    uint64_t start=0,ready=0;
    int seen=0;
    bool ok=true;
    static void release(void* opaque)noexcept{
        auto& r=*static_cast<Release*>(opaque);
        r.ready=mono()-r.start;
        r.seen++;
        if(r.first){
            r.ok=transfer(r.c,order[2],*r.first,false) && transfer(r.c,order[2],*r.fill,true);
        }
    }
};
struct Suite{
    Frames t;
    const char* arm;
    bool prior;
    int rounds,corner;
    Batch saved[3];
    Frame fill,inspect;
    int failures=0,broken_splits=0;
    long long aliased=0;
    Suite(int height,const char* name,int n,int perf):t(height),arm(name),prior(!std::strcmp(name,"prior")),
        rounds(n),corner(perf),fill(t.bytes,0x7e),inspect(t.bytes){}
    void check(bool ok,const char* label){
        if(!ok){failures++;std::fprintf(stderr,"mismatch %s %d %s\n",arm,t.h,label);}
    }
    Batch run(Client& c,const char* name,uint32_t schedule,int count,bool split=false,int* cut=nullptr,
              uint32_t elapsed=16666667,bool trace=false){
        Batch out;
        for(int k=0;k<count;k++)out[k].resize(t.bytes);
        must(transfer(c,order[0],t.a,true)&&transfer(c,order[1],t.b,true),"write inputs");
        for(int k=0;k<count;k++)must(transfer(c,order[2+k],fill,true),"poison output");
        // First request is for byte comparisons only. All later timed
        // requests use the same inputs and skip readback in the callback.
        for(int rep=0;rep<=rounds;rep++){
            int marks[11]{};
            Release lead{c,split&&!rep?&out[0]:nullptr,&fill};
            lead.start=mono();
            int rc=c.process_at(0,70,order,count+2,marks,schedule,
                                split?Release::release:nullptr,&lead,elapsed);
            must(!rc && lead.seen==int(split) && lead.ok,"order, response or plane access");
            if(cut){
                if(!rep)*cut=marks[10];
                else check(*cut==marks[10],"unstable edit decision");
            }else check(!marks[10],"cut on controlled motion");
            if(rep){
                if(split && trace){
                    std::printf("leading %s %d %s %d %llu %llu %llu\n",arm,t.h,name,rep,
                          (unsigned long long)c.last.round_trip_ns,(unsigned long long)c.last.owner_ns,
                          (unsigned long long)lead.ready);
                    continue;
                }
                if(trace){
                    std::printf("stages %s %d %s %d",arm,t.h,name,rep);
                    for(int i=0;i<6;i++)std::printf(" %d",marks[i]);
                    std::printf("\n");
                }
                std::printf("time %s %d %s %d %d %llu %llu %llu %d %d\n",arm,t.h,name,int(split),rep,
                         (unsigned long long)c.last.round_trip_ns,(unsigned long long)c.last.owner_ns,
                         (unsigned long long)lead.ready,marks[5],marks[10]);
                continue;
            }
            if(split){
                must(transfer(c,order[2],inspect,false),"read release");
                check(fill==inspect,"tail modified released image");
            }
            for(int k=split;k<count;k++)must(transfer(c,order[k+2],out[k],false),"capture image");
            for(int k=0;k<count;k++){
                check(out[k]!=fill,"empty output");
                std::printf("%s %s %d %s %d %d %08lx\n",split&&trace?"early":"frame",
                         arm,t.h,name,int(split),k+1,
                         (unsigned long)crc32(0,out[k].data(),out[k].size()));
            }
        }
        return out;
    }
    void schedules(Client& c,bool split){
        t.quadrants();
        for(int k=0;k<3;k++){
            int n=k==2?3:2;auto tag=std::string("schedule_")+std::to_string(k+1);
            Batch out=run(c,tag.c_str(),packed[k],n,split);
            if(!split){saved[k]=std::move(out);continue;}
            bool changed=false;
            for(int i=0;i<n;i++){
                Score z;z.bytes(out[i].data(),saved[k][i].data(),t.bytes);
                changed|=out[i]!=saved[k][i];
                std::printf("split %s %d %08x %d %lld %lld %d\n",arm,t.h,packed[k],i+1,
                         z.changed,z.alpha,z.peak);
            }
            broken_splits+=changed;
            if(!prior || k==2)check(!changed,"ordered split identity");
        }
    }
    void scroll(Client& c){
        for(int gap:{2,4})for(bool fixed:{false,true}){
            t.scroll(t.a,0,fixed);t.scroll(t.b,gap,fixed);
            auto tag=std::string(fixed?"fixed_":"moving_")+std::to_string(gap);
            auto out=run(c,tag.c_str(),gap==2?0x102u:0x03020104u,gap-1);
            for(int i=1;i<gap;i++){
                t.scroll(t.truth,i,fixed);
                Score all,inside;
                all.bytes(out[i-1].data(),t.truth.data(),t.bytes);
                inside.box(out[i-1],t.truth,t.w,940,1148,94,222);
                std::printf("panel %s %d %s %d %lld %lld %lld %lld\n",arm,t.h,tag.c_str(),i,
                             all.changed,inside.changed,all.severe,all.alpha);
                if(!fixed || !prior)check(out[i-1]==t.truth,"stationary or moving checkerboard");
                if(fixed)aliased+=inside.changed;
            }
        }
    }
    void slats(Client& c){
        for(bool edit:{false,true})for(int gap:{2,3,4}){
            lattice(t.a.data(),t.w,t.h,0);
            lattice(t.b.data(),t.w,t.h,gap,0,edit);
            auto tag=std::string(edit?"edit_":"lattice_")+std::to_string(gap);
            uint32_t schedule=gap==2?0x102u:gap==3?0x020103u:0x03020104u;
            int cut=0;
            auto out=run(c,tag.c_str(),schedule,gap-1,false,edit?&cut:nullptr);
            for(int i=1;i<gap;i++){
                lattice(t.truth.data(),t.w,t.h,i,0,edit && 2*i>=gap);
                Score frame,edge;
                frame.bytes(out[i-1].data(),t.truth.data(),t.bytes);
                for(int x:{t.w/4+5,t.w*3/4-4})
                    edge.box(out[i-1],t.truth,t.w,x-32,x+32,0,t.h);
                std::printf("lattice %s %d %s %d %d %.7f %.7f %lld %lld %lld\n",arm,t.h,
                            tag.c_str(),i,cut,frame.mae(),edge.mae(),frame.severe,edge.severe,frame.alpha);
                check(!frame.alpha,"lattice alpha changed");
            }
        }
    }
    void rails(Client& c){
        constexpr const char* names[]={"rows","columns","alias","gap","edit"};
        for(int variant=0;variant<5;variant++)for(int gap:{2,3,4}){
            if(variant>=2 && gap!=3)continue;
            bool edit=variant==4;
            int shape=edit?0:variant;
            rail(t.a.data(),t.w,t.h,0,shape);
            rail(t.b.data(),t.w,t.h,gap,shape,edit);
            auto tag=std::string("rail_")+names[variant]+"_"+std::to_string(gap);
            uint32_t schedule=gap==2?0x102u:gap==3?0x020103u:0x03020104u;
            int cut=0;
            auto out=run(c,tag.c_str(),schedule,gap-1,false,edit?&cut:nullptr);
            for(int i=1;i<gap;i++){
                rail(t.truth.data(),t.w,t.h,i,shape,edit && 2*i>=gap);
                Score frame,edge;
                frame.bytes(out[i-1].data(),t.truth.data(),t.bytes);
                if(shape==1){
                    for(int x:{0,t.w-32})edge.box(out[i-1],t.truth,t.w,x,x+32,0,t.h);
                }else{
                    for(int y:{0,t.h-32})edge.box(out[i-1],t.truth,t.w,0,t.w,y,y+32);
                }
                std::printf("rail %s %d %s %d %d %.7f %.7f %lld %lld %lld\n",arm,t.h,
                            tag.c_str(),i,cut,frame.mae(),edge.mae(),frame.severe,edge.severe,frame.alpha);
                check(!frame.alpha,"rail alpha changed");
            }
        }
    }
    void yaw(Client& c,const char* path){
        Yaw ref(path,t);
        for(int dx:{0,-2,4,6,8,14}){
            ref.draw(t,dx);
            auto tag=std::string("sway_")+std::to_string(dx);
            auto out=run(c,tag.c_str(),0x102u,1);
            Score whole,inside,left,right;
            whole.bytes(out[0].data(),t.truth.data(),t.bytes);
            int a=t.x0+dx/2,b=t.x1+dx/2;
            inside.box(out[0],t.truth,t.w,a+4,b-4,t.y0+8,t.y1-8);
            left.box(out[0],t.truth,t.w,a-32,a-4,t.y0+8,t.y1-8);
            right.box(out[0],t.truth,t.w,b+4,b+32,t.y0+8,t.y1-8);
            std::printf("sway %s %d %d %.7f %.7f %.7f %.7f %lld %lld %lld\n",arm,t.h,dx,
                        whole.mae(),inside.mae(),left.mae(),right.mae(),whole.severe,inside.severe,whole.alpha);
            if(dx<=4)check(inside.mae()<3,"lost supported foreground");
            check(!whole.alpha,"alpha changed");
        }
    }
    void strip(Client& c,const char* path){
        Input in(path);
        in.read(t.a);in.read(t.b);in.read(t.truth);
        int n=8*4*t.w;
        Frame clipped(n),bad(n);in.read(clipped);in.read(bad);in.finish();
        auto images=run(c,"strip",0x102u,1);
        auto* bottom=images[0].data()+t.bytes-n;
        Score good,wrong,distinct,whole;
        good.bytes(bottom,clipped.data(),n);wrong.bytes(bottom,bad.data(),n);
        distinct.bytes(clipped.data(),bad.data(),n);
        whole.bytes(images[0].data(),t.truth.data(),t.bytes);
        std::printf("strip %s %d %lld %lld %lld %lld %lld %lld %.8f %lld\n",arm,t.h,
                    distinct.changed,distinct.sum,good.changed,good.sum,wrong.changed,wrong.sum,
                    whole.mae(),whole.severe);
        check(distinct.changed>0 && 2*good.sum<wrong.sum,"1080p short strip center");
    }
    // Optional matched-endpoint probe. The compressed file contains only
    // RGBA, cadence and phase counts, with no oracle or guide data.
    uint32_t checksums[12][3]{};
    int decisions[12]{};
    void sequence(const char* path,const char* fixture,bool split,bool trace){
        Input in(fixture);
        Frame header(5),request(2);
        in.read(header);
        must(!std::memcmp(header.data(),"JFG2",4) && header[4] && header[4]<=12,"sequence version or length");
        Child owner;
        Client c(owner.start(path),{t.w,t.h});
        c.connect(4,corner,t.h==720?3:18,true,split,true);
        for(int i=0;i<header[4];i++){
            in.read(request);
            int gap=request[0];
            must(gap>=2 && gap<=4,"sequence phase count");
            in.read(t.a);in.read(t.b);
            auto name=std::string("pair_")+std::to_string(i)+"_"+std::to_string(gap);
            int cut=0;
            uint32_t schedule=gap==2?0x102u:gap==3?0x020103u:0x03020104u;
            unsigned fps=request[1];
            must(fps && fps<=240,"sequence cadence");
            if(split && gap<3)continue;
            auto images=run(c,name.c_str(),schedule,gap-1,split,&cut,(1000000000u+fps/2)/fps,trace);
            if(trace)for(int k=0;k<gap-1;k++){
                auto crc=crc32(0,images[k].data(),images[k].size());
                if(split)check(crc==checksums[i][k],"progressive phase differs");
                else checksums[i][k]=crc;
            }
            if(split)check(decisions[i]==cut,"progressive cut changed");
            else{
                decisions[i]=cut;
                std::printf("decision %s %d %s %d\n",arm,t.h,name.c_str(),cut);
            }
        }
        c.finish();
        must(owner.reap(),"owner exit");
        in.finish();
        std::fflush(stdout);
    }
    void session(const char* path,bool split,const char* yaw_path,const char* strip_path){
        Child owner;
        Client c(owner.start(path),{t.w,t.h});
        c.connect(4,corner,t.h==720?3:18,true,split,true);
        schedules(c,split);
        if(!split){
            scroll(c);
            yaw(c,yaw_path);
            if(t.h==1080)strip(c,strip_path);
            slats(c);
            rails(c);
        }
        c.finish();
        must(owner.reap(),"owner exit");
        std::fflush(stdout);
    }
};
}
int main(int argc,char** argv){
    try{
        using namespace witness;
        must(argc==8,"usage: probe HEIGHT prior|candidate OWNER REPS CORNER YAW STRIP");
        int h=std::atoi(argv[1]),reps=std::atoi(argv[4]),corner=std::atoi(argv[5]);
        must((h==720 || h==1080) && reps>=0 && reps<=50 && corner>=1 && corner<=3,"arguments");
        must(!std::strcmp(argv[2],"prior") || !std::strcmp(argv[2],"candidate"),"worker arm");
        Suite suite(h,argv[2],reps,corner);
        bool trace=!std::strcmp(argv[6],"--sequence-progressive");
        if(trace || !std::strcmp(argv[6],"--sequence")){
            suite.sequence(argv[3],argv[7],false,trace);
            if(trace)suite.sequence(argv[3],argv[7],true,true);
            std::printf("complete %s %d %d\n",suite.arm,h,suite.failures);
            return suite.failures?2:0;
        }
        suite.session(argv[3],false,argv[6],argv[7]);suite.session(argv[3],true,argv[6],argv[7]);
        if(suite.prior){
            suite.check(suite.broken_splits==2,"prior split sensitivity");
            suite.check(suite.aliased!=0,"prior panel sensitivity");
        }
        std::printf("result %s %d %d %d %lld\n",suite.arm,h,suite.failures,suite.broken_splits,suite.aliased);
        return suite.failures?2:0;
    }catch(const std::exception& e){std::fprintf(stderr,"failed: %s\n",e.what());return 1;}
}
