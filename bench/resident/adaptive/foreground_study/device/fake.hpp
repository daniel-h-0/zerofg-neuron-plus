#include <memory>
#include <chrono>
#include "remaining.h"
namespace zr::link {
inline uint64_t mono(){return std::chrono::steady_clock::now().time_since_epoch().count();}
struct Child{int start(const char*){return 1;} bool reap(){return true;}};
struct Client{
 struct Geometry{int w,h;};
 struct Timing {uint64_t round_trip_ns=0,owner_ns=0;} last;
 std::array<witness::Frame,9> buffers;
 bool split=false;
 Client(int,Geometry d){
    witness::must(d.w==W && d.h==H,"host dimensions");
    for(auto& b:buffers)b.resize(bytes);
 }
 void connect(int,int,int,bool,bool s,bool){split=s;}
 void finish(){}
 int process_at(int seq,int mode,const int* ids,int n,int* marks,uint32_t schedule,
                void(*first)(void*),void* ctx,uint32_t elapsed){
    using namespace zr::adaptive;
    auto state=std::make_unique<State>();auto levels=std::make_unique<Eighth[]>(2);
    auto plans=std::make_unique<Plans>();int count=n-2;
    auto* a=buffers[ids[0]].data();auto* b=buffers[ids[1]].data();
    Job j{state.get(),a,b,buffers[ids[2]].data(),seq,mode,2,false};
    for(int i=1;i<count;i++)j.later[i-1]=buffers[ids[2+i]].data();
    if(!j.schedule.set(schedule,count))return 1;
    Work w{j,levels.get(),count,false,plans.get()};
    CameraSequence sequence{};w.follow(sequence,elapsed);
    auto run=[](Bands::Stage,void(*fn)(void*,int,int),void* data,int n){
        for(int i=0;i<n;i++)fn(data,i,i%4);
        return 0;
    };
    witness::Frame scratch(Bands::storage);
    for(int i=0;i<eh;i++)w.prepare_row(i);
    w.prepared();
    if(w.kind==Pair::Maybe)for(int i=0;i<eh;i++)w.compare(i);
    w.checked();
    if(w.moving())for(int i=0;i<ny;i++)w.search_row(i);
    w.searched(); w.separate_serial();
    Remaining rest;
    if(split)rest.take(w,a,b);
    if(H==1080 && (w.needs_plans() || (w.fitted() && !j.cut))){
        Bands bands{w,scratch.data(),j,true};
        if(bands.execute(run))return 2;
    }else{
        if(w.moving())for(int i=0;i<ny;i++)w.refine(i);
        w.refined();
        if(w.needs_plans())w.plan_all();
        for(int i=0;i<draw_tasks;i++)w.render(i);
    }
    marks[10]=int(j.cut);
    if(!split)return 0;
    rest.job.cut=j.cut;
    first(ctx);
    auto tail=rest.restore(*plans);
    if(H==1080 && (tail.needs_plans() || (tail.fitted() && !j.cut))){
        Bands bands{tail,scratch.data(),tail.job,true};
        return bands.execute(run,true);
    }
    for(int i=0;i<draw_tasks;i++)tail.render(i);
    return 0;
 }
};
}
