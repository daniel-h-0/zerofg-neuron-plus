// Single 720p A/B pair, 4 workers, whole-frame source copies. Test a
// checked ZeroSR record after the cut decision, before voting or drawing.
// QuRT runs on simulated memory. No RPC wake-up or external consumer.
#include <stdio.h>
#include <stdlib.h>
#include <new>
#ifdef __hexagon__
#include "qurt.h"
#include "tf_pool.h"
#endif
#include "neuron_pair.h"

#ifndef PAIR_POOL
#define PAIR_POOL 0
#endif

namespace {
using namespace neuron_pair;
static void* allocate(int size){
#ifdef __hexagon__
    return memalign(128,size);
#else
    return aligned_alloc(128,(size+127)&~127);
#endif
}

static unsigned long long stamp(){
#ifdef __hexagon__
    return qurt_get_core_pcycles();
#else
    return 0;
#endif
}

template<void (Work::*Op)(int)> static void task(void* p,int i,int){
    (static_cast<Work*>(p)->*Op)(i);
}
using Clock=unsigned long long;
using Task=void (*)(void*,int,int);
struct Pool{
#ifdef __hexagon__
    tf_pool pool{};
    int open(int n){return tf_pool_init(&pool,n,0,0);}
    int call(Task fn,void* arg,int n){
        int rc=tf_pool_run(&pool,fn,arg,n);
        if(rc)return rc;
        int ran=0;
        for(int k=0;k<pool.n;k++)ran+=pool.tasks_done[k];
        return ran==n?0:99;
    }
    ~Pool(){if(pool.n)tf_pool_destroy(&pool);}
#else
    int open(int){return 0;}
    int call(Task fn,void* arg,int n){
        for(int i=0;i<n;i++)fn(arg,i,0);
        return 0;
    }
#endif
};

struct Identity {uint32_t first,second;};
struct alignas(128) Publication {
    mp::Record data;
    unsigned char guard[32];
};
static_assert(sizeof(Publication)==58*128 && sizeof(Identity)==8);
static_assert(sizeof(mp::Record)==7392 && offsetof(Publication,guard)==7392);
int flush(Publication& out){
#ifdef __hexagon__
    return qurt_mem_cache_clean((qurt_addr_t)&out,sizeof(out),QURT_MEM_CACHE_FLUSH,QURT_MEM_DCACHE);
#else
    (void)out;
    return 0;
#endif
}

#if PAIR_POOL
// Produce the same record as neuron_pair::describe. Write separate
// rows on the worker pool. The producer owns the entire slot until
// the barrier and the data cache clean both succeed.
struct Pack {
    const Work& w;
    mp::Record& out;
    bool overflow[mp::rows]{};
    static void row(void* ptr,int y,int){
        auto& p=*static_cast<Pack*>(ptr);
        auto& w=p.w;
        auto& out=p.out;
        for(int x=0;x<mp::columns;x++){
            mp::Sample s{};
            if(out.flags & mp::local){
                auto m=w.job.s->fine[y][x];
                s.dx=int16_t(-16*m.x);
                s.dy=int16_t(-16*m.y);
            }
            if(out.flags & mp::camera){
                Project::Step step(View::coord(x*32+16-W/2),View::coord(y*32+16-H/2),w.camera.model);
                auto a=step.tap(0,-1.f);
                int dx=16*a.x+a.fx,dy=16*a.y+a.fy;
                if(dx < -32768 || dy < -32768 || dx > 32767 || dy > 32767)
                    p.overflow[y]=true;
                else{
                    s.camera_x=int16_t(dx);
                    s.camera_y=int16_t(dy);
                }
            }
            out.grid[y][x]=s;
        }
    }
    int publish(Pool& pool,Identity ids){
        // The constructor supplies the fixed header. The slot is
        // private to this producer, including the tail of its last line.
        out.first=ids.first;
        out.second=ids.second;
        out.index=1;
        out.flags=0;
        if(!w.job.cut){
            if(w.camera.valid && w.camera.guide)out.flags|=mp::camera;
            if(w.moving() || w.scroll.active)out.flags|=mp::local;
        }else out.flags=mp::reset;
        if(int rc=pool.call(row,this,mp::rows))return rc;
        // A very wide rotation may exceed the signed representation.
        // Keep the serial adapter's exact prefix and flag semantics.
        for(bool bad:overflow)if(bad){
            out=describe(w,1,ids.first,ids.second);
            break;
        }
        return 0;
    }
};

#endif
struct Run {
    Pool& pool;
    Identity ids;
    Publication& sidecar;
    // All input checksums are calculated on the host before the replay.
    // No O(frame) read just to publish a grid. A real stack would pass
    // two producer slot identities and a generation with the request.
    int measure(Work& w,bool share,int pass){
        auto run=[&](Task fn,void* arg,int count){return pool.call(fn,arg,count);};
        int rc;
        Clock start=stamp();
        if((rc=run(task<&Work::prepare_row>,&w,eh)))return rc;
        w.prepared();
        if(w.kind==Pair::Maybe && (rc=run(task<&Work::compare>,&w,eh)))return rc;
        w.checked();
        if(w.moving() && (rc=run(task<&Work::search_row>,&w,ny)))return rc;
        w.searched();
        if((rc=w.separate(run)))return rc;
        auto coarse=stamp();
        if(w.moving() && !w.job.cut && (rc=run(task<&Work::refine>,&w,ny)))return rc;
        if((rc=w.refined(run)))return rc;
        auto ready=stamp();
        Clock packed=ready,sent=ready;
        if(share){
#if PAIR_POOL
            Pack task{w,sidecar.data};
            if((rc=task.publish(pool,ids)))return rc;
#else
            sidecar.data=describe(w,1,ids.first,ids.second);
#endif
            packed=stamp();
            if((rc=flush(sidecar)))return rc;
            sent=stamp();
        }
        if(w.needs_plans()){
            VoteBatch votes{w,0,ny,0};
            if((rc=run(VoteBatch::task<true>,&votes,ny+ny*split)))return rc;
            if((rc=run(VoteBatch::task<false>,&votes,ny+(ny+1)*split)))return rc;
        }
        auto paint=stamp();
        if((rc=run(task<&Work::render>,&w,draw_tasks)))return rc;
        auto finish=stamp();
        printf("pair %d %d %d %d %d %llu %llu %llu %llu %llu %llu %llu %llu\n",
               w.job.mode,w.count+1,pass,int(share),int(w.job.cut),coarse-start,ready-start,
               packed-ready,sent-packed,sent-start,paint-sent,finish-paint,finish-start);
        return 0;
    }
};

bool read_file(const char* path,void* p,size_t n){
    FILE* f=fopen(path,"rb");
    if(!f)return false;
    bool ok=fread(p,1,n,f)==n && fgetc(f)==EOF && !ferror(f);
    return !fclose(f) && ok;
}
bool write_file(const char* path,const void* p,size_t n,bool create=false){
    FILE* f=fopen(path,create?"wbx":"wb");
    if(!f)return false;
    bool ok=fwrite(p,1,n,f)==n && !ferror(f);
    return !fclose(f) && ok;
}
unsigned number(const char* p,unsigned maximum){
    if(!*p)return 0;
    unsigned n=0;
    for(;*p;p++){
        if(*p<'0' || *p>'9')return 0;
        n=n*10+*p-'0';
        if(n>maximum)return 0;
    }
    return n;
}
} // namespace

extern "C" int main(int argc,char** argv){
    using namespace neuron_pair;
#ifdef __hexagon__
    if(argc!=7){
        printf("usage: pair input.bin checksums.bin record.bin FACTOR MODE PASSES\n");
#else
    if(argc!=7 && argc!=8){
        printf("usage: pair input.bin checksums.bin record.bin FACTOR MODE PASSES [generated.rgba]\n");
#endif
        return 1;
    }
    int factor=int(number(argv[4],4)),mode=int(number(argv[5],latest_mode));
    int passes=int(number(argv[6],4));
    if(factor<2 || mode<55 || (passes!=2 && passes!=4))return 1;
    auto* s=static_cast<State*>(allocate(sizeof(State)));
    auto* e=static_cast<Eighth*>(allocate(2*sizeof(Eighth)));
    auto* raw=static_cast<uint8_t*>(allocate(2*bytes));
    auto* history=static_cast<uint8_t*>(allocate(2*bytes));
    int size=(factor-1)*bytes;
    auto* all=static_cast<uint8_t*>(allocate(2*(size+256)));
    auto* slot=static_cast<Publication*>(allocate(sizeof(Publication)));
    auto* plans=new Plans;
    if(!s || !e || !raw || !history || !all || !slot || !plans)return 2;
    new(slot) Publication{};
    if(!read_file(argv[1],raw,2*bytes))return 3;
    Identity ids;
#ifdef __hexagon__
    if(!read_file(argv[2],&ids,sizeof(ids)))return 4;
#else
    ids={mp::checksum(raw),mp::checksum(raw+bytes)};
    if(!write_file(argv[2],&ids,sizeof(ids)))return 4;
#endif
    Pool pool;
    if(pool.open(4))return 5;
    Run run{pool,ids,*slot};
    memset(s,0,sizeof(*s));
    // The preceding real was A. Precompute its persistent quarter grid
    // in slot one. As in the worker, refill both full-resolution sources.
    Job prime{s,raw,raw,nullptr,0,mode,2,false};
    Work prev{prime,e,1,true};
    if(pool.call(task<&Work::prepare_row>,&prev,eh))return 6;
    mp::Record kept;
    for(int k=0;k<passes;k++){
        bool share=k==1 || k==2;
        uint8_t* block=all+(share?size+256:0);
        uint8_t poison=share?0x31:0xa5;
        memset(block,poison,size+256);
        memset(slot->guard,poison,sizeof slot->guard);
        Job job{s,raw,raw+bytes,block+128,1,mode,2,false};
        job.history=history;job.reload=true;
        Work w{job,e,factor-1,true,plans};
        if(int rc=run.measure(w,share,k)){
            printf("measure failed %d\n",rc);
            return 7;
        }
        for(auto v:slot->guard)if(v!=poison)return 8;
        for(int i=0;i<128;i++)if(block[i]!=poison || block[128+size+i]!=poison)return 8;
        if(share){
#if PAIR_POOL
            auto truth=describe(w,1,ids.first,ids.second);
            if(memcmp(&truth,&slot->data,sizeof truth))return 13;
#endif
            auto& data=slot->data;
            if(!data.matches(1,ids.first,ids.second))return 9;
            if(k==1)kept=data;
            else if(memcmp(&kept,&data,sizeof kept))return 10;
        }
        if(k%2 && memcmp(all+128,all+size+384,size))return 11;
    }
#ifndef __hexagon__
    // A different interpolation schedule must never give SR a different
    // history update. Compare the live path with a clean canonical
    // estimate on the exact same A and B. Old scroll and sheet searches
    // can select different motions for different phase denominators.
    memset(s,0,sizeof(*s));
    Job j{s,raw,raw+bytes,nullptr,0,mode,2,false};
    Work canonical{j,e,3};
    estimate(canonical);
    auto reference=describe(canonical,1,ids.first,ids.second);
    if(memcmp(&kept,&reference,sizeof kept)){
        fprintf(stderr,"pair differs from the canonical record at factor %d, cannot share\n",factor);
        return 14;
    }
    if(mode>=61){
        // Also vary both the denominator and the visible subset. The
        // same producer must not change the pair used for SR history.
        const uint32_t schedules[]={0x0000030bu,0x00060207u,0xfe7f01ffu};
        memset(s,0,sizeof(*s));
        Job varied{s,raw,raw+bytes,nullptr,0,mode,2,false};
        if(!varied.schedule.set(schedules[factor-2],factor-1))return 15;
        Work partial{varied,e,factor-1};
        estimate(partial);
        auto other=describe(partial,1,ids.first,ids.second);
        if(memcmp(&kept,&other,sizeof kept)){
            fprintf(stderr,"nonuniform schedule changed the record at factor %d\n",factor);
            return 16;
        }
    }
    // Host scorer only. At this point both paths rendered the same
    // pixels and every estimate returned the same real-pair record.
    if(argc==8 && !write_file(argv[7],all+128,size,true))return 17;
#endif
    if(!write_file(argv[3],&kept,sizeof kept))return 12;
    delete plans;
    free(slot);free(all);free(history);free(raw);free(e);free(s);
    return 0;
}
