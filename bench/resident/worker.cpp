// Standalone FastRPC module. Single caller per handle, mapped frame store
// for its lifetime. Never load a host pointer from the request.
#include "AEEStdErr.h"
#include "HAP_mem.h"
#include "tf_common.h"
#include "tf_pool.h"
#include "resident.h"
#include "adaptive/remaining.h"
#if RESIDENT_HEIGHT==720
#include "adaptive/stack/publish.h"
#else
#include "adaptive/stack/publication.h"
#endif
extern "C" int tf_power(void*,int,int64_t*);

namespace {
using namespace zr;
constexpr int max_planes=12;
struct Session {
    tf_pool pool;
    State state;
    adaptive::Eighth levels[2];
    adaptive::Plans plans;
    uint8_t* base;
    int fd, frames;
    bool voted,ready,has_eighth;
    int next;
    int attached,previous;
    int token[max_planes];
    uint8_t* plane[max_planes];
    tf_vtcm vtcm;
    bool pair_cache;
    uint8_t* history;
    uint8_t* band;
    bool scroll;
    bool leveled;
    int previous_source,calls,reloads,losses;
    bool reuse;
    bool pending;
    adaptive::Remaining rest;
    adaptive::CameraSequence sequence;
    // Shared motion record, adaptive/stack/publication.h. Null unless
    // the host armed it with publish().
    adaptive::stack::Publication* publication;
    int publication_fd;
    uint32_t tag,serial,generation;
};
Session* get(remote_handle64 h) { return reinterpret_cast<Session*>(uintptr_t(h)); }
template<void (*fn)(Job&,int)> void stage(void* p,int t,int) {
    fn(*static_cast<Job*>(p),t);
}
template<void (adaptive::Work::*fn)(int)> void dispatch(void* p,int t,int) {
    (static_cast<adaptive::Work*>(p)->*fn)(t);
}
int maintain(uint8_t* p,int n,bool flush) {
    return qurt_mem_cache_clean((qurt_addr_t)p,n,
        flush?QURT_MEM_CACHE_FLUSH:QURT_MEM_CACHE_INVALIDATE,QURT_MEM_DCACHE);
}
int activate(Session* s,int workers,int corner) {
    s->voted=true;
    int rc=tf_power(s,1|(corner<<4),nullptr);
    if(!rc) rc=tf_pool_init(&s->pool,workers,0,0);
    s->ready=!rc;
    return rc;
}
}

extern "C" {
int resident_open(const char*,remote_handle64* h) {
    auto* s=static_cast<Session*>(tf_alloc(sizeof(Session)));
    if(!s) return AEE_ENOMEMORY;
    *h=uintptr_t(s);
    return 0;
}
int resident_close(remote_handle64 h) {
    Session* s=get(h);
    if(!s) return AEE_EBADPARM;
    int rc=0;
    if(s->pool.n) tf_pool_destroy(&s->pool);
    if(s->vtcm.ctx)rc|=tf_vtcm_release(&s->vtcm);
    if(s->base) rc|=HAP_mmap_put(s->fd);
    while(s->attached)rc|=HAP_mmap_put(s->token[--s->attached]);
    if(s->publication)rc|=HAP_mmap_put(s->publication_fd);
    if(s->voted) rc|=tf_power(s,0,nullptr);
    free(s);
    return rc;
}
int resident_shape(remote_handle64 h,int* geometry,int n){
    if(!get(h) || !geometry || (n!=3 && n!=4))return AEE_EBADPARM;
    if(n==4)geometry[3]=Schedule::capability | Schedule::progressive | Schedule::clocked;
    geometry[0]=W;geometry[1]=H;geometry[2]=pitch;
    return 0;
}
int resident_bind(remote_handle64 h,int fd,int length,int workers,int corner) {
    auto* s=get(h);
    if(!s || s->base || s->attached || fd<0 || (length!=arena && length!=ring) || workers<1 || workers>4 ||
       corner<1 || corner>3) return AEE_EBADPARM;
    uint64 pa=0;
    void* base=nullptr;
    int rc=HAP_mmap_get(fd,&base,&pa);
    if(rc) return rc;
    s->fd=fd;
    s->frames=length==ring?2:samples;
    s->base=static_cast<uint8_t*>(base);
    if(!base || (uintptr_t(base)&127)) return AEE_EBADPARM;
    return activate(s,workers,corner);
}
// Only the trusted host registers DMA-BUFs. It validates backing length,
// stride, zero offset and unique allocations before publishing descriptors.
int resident_attach(remote_handle64 h,const int* fds,int nf,const int* lengths,int nl,
                    int workers,int corner){
    auto* s=get(h);
    if(!s || s->base || s->attached || !fds || !lengths || nf!=nl || nf<3 || nf>max_planes ||
       workers<1 || workers>4 || corner<1 || corner>3)return AEE_EBADPARM;
    for(int i=0;i<nf;i++){
        if(fds[i]<0 || lengths[i]<bytes || lengths[i]>bytes+128*pitch)return AEE_EBADPARM;
        for(int k=0;k<i;k++)if(fds[k]==fds[i])return AEE_EBADPARM;
    }
    for(int i=0;i<nf;i++){
        void* ptr=nullptr;
        uint64 pa=0;
        int rc=HAP_mmap_get(fds[i],&ptr,&pa);
        if(rc)return rc;
        s->token[s->attached++]=fds[i];
        if(!ptr || (uintptr_t(ptr)&127))return AEE_EBADPARM;
        for(int k=0;k<i;k++)if(s->plane[k]==ptr)return AEE_EBADPARM;
        s->plane[i]=static_cast<uint8_t*>(ptr);
    }
    return activate(s,workers,corner);
}
static int acquire_cache(Session* s,int flags,unsigned timeout){
    bool banded=flags==8 || flags==10 || flags==16 || flags==18;
    if(flags<1 || (flags>7 && !banded) ||
       ((flags&4) && !(flags&1)) || (H>720 && (flags&1)))return AEE_EBADPARM;
    const int n=banded ? adaptive::Bands::storage : (flags&1 ? 2*bytes : 0);
    // Flag 2 only marks the session as fit for leading output. The levels it
    // names stay in cached memory: the searches and the foreground detector
    // read single bytes of them, which local memory serves without a cache,
    // at 5 to 6 ms of a 1080p pair in a fast pan.
    s->leveled=bool(flags&2);
    if(!n)return 0;
    int rc=tf_vtcm_acquire(&s->vtcm,n,timeout);
    if(rc)return rc;
    auto* ptr=static_cast<uint8_t*>(s->vtcm.ptr);
    if(!ptr || (uintptr_t(ptr)&127)){
        tf_vtcm_release(&s->vtcm);
        return AEE_EBADPARM;
    }
    if(flags&1)s->history=ptr;
    if(banded)s->band=ptr;
    s->scroll=bool(flags&16);
    s->reuse=bool(flags&4);
    return 0;
}
int resident_cache(remote_handle64 h,int flags){
    auto* s=get(h);
    if(!s || !s->ready || s->next || s->vtcm.ctx || s->pair_cache)return AEE_EBADPARM;
    if(flags==Schedule::pair_cache){
        if(!s->attached)return AEE_EBADPARM;
        s->pair_cache=true;
        return 0;
    }
    return acquire_cache(s,flags,20000);
}
// Experimental retention policy. A power transition can discard local
// memory between two successful calls. Compare real source content every
// 64 KiB and at both ends before reuse. This detects a lost allocation,
// not arbitrary sparse bit errors. Flags 1 and 3 always refill instead.
static bool retained(const uint8_t* local,const uint8_t* original){
    for(int offset=0;offset<bytes;offset+=65536){
        if(memcmp(local+offset,original+offset,16))return false;
    }
    return memcmp(local+bytes-16,original+bytes-16,16)==0;
}
int resident_stats(remote_handle64 h,int* counts,int n){
    auto* s=get(h);
    if(!s || !s->ready || !counts || n!=3)return AEE_EBADPARM;
    counts[0]=s->calls;counts[1]=s->reloads;counts[2]=s->losses;
    return 0;
}
// Arm the shared motion record with a mapped buffer, or disarm it with
// fd -1 and zero length. Off until the host calls this. Only the 720p
// whole-frame path has a final cut decision before it draws, so the
// 1080p worker refuses. The host arms again after any failed call.
int resident_publish(remote_handle64 h,int fd,int length,unsigned int tag){
    using adaptive::stack::Publication;
    auto* s=get(h);
    const bool arm=fd>=0;
    if(!s || !s->ready || s->pending || H!=720 ||
       (arm?length<int(sizeof(Publication)) || length>65536:length!=0))return AEE_EBADPARM;
    if(arm){
        if(s->base && fd==s->fd)return AEE_EBADPARM;
        for(int i=0;i<s->attached;i++)if(s->token[i]==fd)return AEE_EBADPARM;
    }
    int rc=0;
    if(s->publication){
        s->publication=nullptr;
        rc=HAP_mmap_put(s->publication_fd);
    }
    if(!arm || rc)return rc;
    void* ptr=nullptr;
    uint64 pa=0;
    if((rc=HAP_mmap_get(fd,&ptr,&pa)))return rc;
    if(!ptr || (uintptr_t(ptr)&127))rc=AEE_EBADPARM;
    else{
        memset(ptr,0,sizeof(Publication));
        auto* out=static_cast<Publication*>(ptr);
        out->head.magic=adaptive::stack::slot_magic;
        out->head.size=sizeof(Publication);
        out->head.tag=tag;
        rc=maintain(static_cast<uint8_t*>(ptr),sizeof(Publication),true);
        if(!rc){
            s->publication=out;
            s->publication_fd=fd;
            s->tag=tag;
            s->serial=s->generation=0;
            return 0;
        }
    }
    HAP_mmap_put(fd);
    return rc;
}
static int generate(Session* s,int slot,int mode,int count,const int* indices,int* stamps,int n,
                    uint32_t schedule=0,bool leading=false,unsigned elapsed=0) {
    if(!s || !s->ready || s->pending || slot<0 || slot>=0x7fffffff || (slot && slot!=s->next) ||
       (s->frames==samples && slot>=samples-1) || (slot && mode>=10 && !s->has_eighth) ||
       !stamps || n!=11 || count<1 || count>3 || (count==2 && mode<10) ||
       !(served_mode(mode) || (H==720 && mode>=1 && mode<10)) || (s->band && mode<24))return AEE_EBADPARM;
    if(indices){
        if(!s->attached || mode<10 || (slot && indices[0]!=s->previous))return AEE_EBADPARM;
        for(int i=0;i<count+2;i++){
            if(unsigned(indices[i])>=unsigned(s->attached))return AEE_EBADPARM;
            for(int k=0;k<i;k++)if(indices[k]==indices[i])return AEE_EBADPARM;
        }
        s->previous_source=indices[0];s->previous=indices[1];
    }else if(!s->base)return AEE_EBADPARM;
    s->next=-1; // Any failed stage requires a fresh source sequence.
    if(s->publication && !slot)++s->generation;
    s->has_eighth=mode>=10;
    memset(stamps,0,n*sizeof(int));
    uint64_t start=tf_ticks();
    auto mark=[&](int i) { stamps[i]=int(tf_ticks()-start); };
    auto a=indices?s->plane[indices[0]]:s->base+(slot%s->frames)*bytes;
    auto b=indices?s->plane[indices[1]]:s->base+((slot+1)%s->frames)*bytes;
    auto dst=indices?s->plane[indices[2]]:s->base+s->frames*bytes;
    Job job{&s->state,a,b,dst,slot,mode,2,false};
    if(schedule && !job.schedule.set(schedule,count))return AEE_EBADPARM;
    if(indices)for(int k=1;k<count;k++)job.later[k-1]=s->plane[indices[2+k]];
    // Only the incoming real is new after a successful pair.
    if(indices && !slot){
        int rc=maintain(a,bytes,false);
        if(rc)return rc;
    }
    int rc=slot || indices?maintain(b,bytes,false):maintain(a,2*bytes,false);
    if(rc) return rc;
    mark(0);
    if(mode>=10){
        using namespace adaptive;
        job.history=s->history;
        ++s->calls;
        if(s->history && slot){
            job.reload=!s->reuse || !retained(s->history+(slot&1)*bytes,a);
            s->reloads+=job.reload;
            s->losses+=job.reload && s->reuse;
        }
        Work work{job,s->levels,count};
        work.plans=&s->plans;
        Bands::Prefix prefix{work,s->band};
        bool primed=prefix.allowed(leading);
        if(primed)rc=tf_pool_run(&s->pool,Bands::Prefix::stage,&prefix,eh);
        else rc=tf_pool_run(&s->pool,dispatch<&Work::prepare_row>,&work,eh);
        if(rc)return rc;
        work.prepared();
        if(work.kind==adaptive::Pair::Maybe &&
           (rc=tf_pool_run(&s->pool,dispatch<&Work::compare>,&work,eh)))return rc;
        work.checked();
        mark(1);
        if(work.moving() && (rc=tf_pool_run(&s->pool,dispatch<&Work::search_row>,&work,ny))) return rc;
        work.searched();
        auto run=[&](tf_task_fn fn,void* ctx,int n){return tf_pool_run(&s->pool,fn,ctx,n);};
        if(mode>=43 && (rc=work.separate(run)))return rc;
        work.follow(s->sequence,elapsed);
        if(leading){
            s->rest.take(work,a,b);
            count=1;
        }
        mark(2);
        bool fitted=work.fitted();
        if(s->band && (work.needs_plans() || (fitted && !job.cut))){
            int prep=0;
            Bands bands{work,s->band,job,s->scroll};
            bands.primed=primed;
            rc=bands.execute([&](Bands::Stage part,tf_task_fn fn,void* arg,int tasks){
                uint64_t before=tf_ticks();
                int result=tf_pool_run(&s->pool,fn,arg,tasks);
                if(part!=Bands::Draw)prep+=int(tf_ticks()-before);
                return result;
            });
            if(rc)return rc;
            // Band stages interleave. Accumulate copy, refine and planning
            // in the preparation column, preserving the measured total.
            stamps[3]=stamps[2]+prep;
        }else{
            if(work.moving() && !job.cut && (rc=tf_pool_run(&s->pool,dispatch<&Work::refine>,&work,ny)))return rc;
            if((rc=work.refined(run)))return rc;
#if RESIDENT_HEIGHT==720
            // The cut decision is final and nothing is drawn yet. This
            // runs between marks 2 and 3: stamps[3] includes head.spent.
            // A failure here leaves the slot unreadable and the pair as it was.
            if(s->publication && mode>=stack::first_mode){
                stack::Head id{};
                id.tag=s->tag;
                id.generation=s->generation;
                id.slot=uint32_t(slot);
                id.first=uint32_t(indices?indices[0]:slot%s->frames);
                id.second=uint32_t(indices?indices[1]:(slot+1)%s->frames);
                id.mode=uint32_t(mode);
                id.count=uint32_t(leading?s->rest.count+1:count);
                stack::publish(s->publication,s->serial,work,id,start,run,
                    [](void* p,int n){return maintain(static_cast<uint8_t*>(p),n,true);},tf_ticks);
            }
#endif
            if(work.needs_plans() && retained_mode(mode)){
                VoteBatch votes{work,0,ny,0};
                if((rc=tf_pool_run(&s->pool,VoteBatch::task<true>,&votes,ny+ny*split)))return rc;
                if((rc=tf_pool_run(&s->pool,VoteBatch::task<false>,&votes,ny+(ny+1)*split)))return rc;
            }else if(work.needs_plans()){
                if(recenter(mode) && (rc=tf_pool_run(&s->pool,dispatch<&Work::polish>,&work,ny*split)))return rc;
                if((rc=tf_pool_run(&s->pool,dispatch<&Work::plan>,&work,ny)))return rc;
                if(staggered(mode) &&
                   (rc=tf_pool_run(&s->pool,dispatch<&Work::connect>,&work,(ny+1)*split)))return rc;
            }
            mark(3);
            if((rc=tf_pool_run(&s->pool,dispatch<&Work::render>,&work,draw_tasks)))return rc;
        }
        stamps[10]=int(job.cut);
        mark(4);
        if(indices){
            for(int k=0;k<count;k++)if((rc=maintain(job.output(k),bytes,true)))return rc;
        }else if((rc=maintain(job.dest,count*bytes,true))) return rc;
        mark(5);
        for(int i=6;i<10;i++) stamps[i]=stamps[5];
        if(leading){
            s->rest.job.cut=job.cut;
            s->pending=true;
        }else s->next=slot+1;
        return 0;
    }
    if((rc=tf_pool_run(&s->pool,stage<prepare>,&job,qh))) return rc;
    mark(1);
    if((rc=tf_pool_run(&s->pool,stage<search>,&job,ny))) return rc;
    job.cut=is_cut(job);
    stamps[10]=int(job.cut);
    mark(2);
    if(!job.cut && (rc=tf_pool_run(&s->pool,stage<refine>,&job,ny))) return rc;
    mark(3);
    if(mode==9 && count==3){
        if((rc=tf_pool_run(&s->pool,stage<paint_three>,&job,H/8))) return rc;
        mark(4);
        if((rc=maintain(job.dest,3*bytes,true))) return rc;
        mark(5);
        for(int i=6;i<10;i++) stamps[i]=stamps[5];
    }else for(int i=0;i<count;i++) {
        job.phase=count==1?2:i+1;
        if((rc=tf_pool_run(&s->pool,stage<paint>,&job,H/8))) return rc;
        mark(4+2*i);
        if((rc=maintain(job.dest,bytes,true))) return rc;
        mark(5+2*i);
        job.dest+=bytes;
    }
    s->next=slot+1;
    return 0;
}
int resident_generate(remote_handle64 h,int slot,int mode,int count,int* stamps,int n){
    return generate(get(h),slot,mode,count,nullptr,stamps,n);
}
int resident_process(remote_handle64 h,int slot,int mode,const int* indices,int ni,int* stamps,int n){
    if(!indices || ni<3 || ni>5)return AEE_EBADPARM;
    return generate(get(h),slot,mode,ni-2,indices,stamps,n);
}
// Validate the full request before advancing history or changing any
// output. Legacy process() and generate() keep their uniform schedule.
int resident_timed(remote_handle64 h,int slot,int mode,unsigned int schedule,const int* indices,int ni,
                   int* stamps,int n){
    if(mode<52 || !schedule || !indices || ni<3 || ni>5 || !Schedule::valid(schedule,ni-2))
        return AEE_EBADPARM;
    auto* s=get(h);
    if(!s || !s->pair_cache)return generate(s,slot,mode,ni-2,indices,stamps,n,schedule);
    // Both cache layouts refill real pixels and pyramid levels on every
    // call. No pointer into the allocation may escape this synchronous RPC.
    int rc=acquire_cache(s,H==720?3:18,2000);
    if(rc)return rc;
    rc=generate(s,slot,mode,ni-2,indices,stamps,n,schedule);
    s->history=s->band=nullptr;
    s->leveled=false;
    s->scroll=false;
    int status=tf_vtcm_release(&s->vtcm);
    return rc?rc:status;
}
int resident_leading(remote_handle64 h,int slot,int mode,unsigned int schedule,const int* indices,int ni,
                     int* stamps,int n){
    Session* s=get(h);
    if(!s || !s->ready || !s->leveled || (H==720?!s->history:!s->band) || s->reuse ||
       mode<52 || !schedule || !indices || ni<4 || ni>5 || !Schedule::valid(schedule,ni-2))
        return AEE_EBADPARM;
    return generate(s,slot,mode,ni-2,indices,stamps,n,schedule,true);
}
// Keep the original RPC ordinals intact. Take one source duration per
// real pair, including when its first image is released separately.
int resident_clocked(remote_handle64 h,int slot,int mode,unsigned int schedule,unsigned int elapsed_ns,
                     int leading,const int* indices,int ni,int* stamps,int n){
    Session* s=get(h);
    if(!s || mode<Schedule::clock_mode || !elapsed_ns || !schedule || !indices ||
       ni<3 || ni>5 || !Schedule::valid(schedule,ni-2) || unsigned(leading)>1 ||
       (leading && (ni<4 || !s->leveled || (H==720?!s->history:!s->band) || s->reuse)))
        return AEE_EBADPARM;
    return generate(s,slot,mode,ni-2,indices,stamps,n,schedule,leading!=0,elapsed_ns);
}
// Refill both local frames from the original planes, even when the
// preceding call returned moments ago. The power domain can idle.
static void refill(void* ctx,int i,int){
    auto& j=*static_cast<Job*>(ctx);
    const int side=i/(H/8);
    const int off=i%(H/8)*8*pitch;
    auto* dst=j.history+((j.src+side)&1)*bytes+off;
    auto* src=(side?j.b:j.a)+off;
    prefetch(src,pitch,8);
    for(int k=0;k<8*pitch;k+=128)
        *reinterpret_cast<V*>(dst+k)=*reinterpret_cast<const V*>(src+k);
}
int resident_remaining(remote_handle64 h,int* stamps,int n){
    Session* s=get(h);
    if(!s || !s->ready || !s->pending || !stamps || n!=11)return AEE_EBADPARM;
    s->pending=false;
    ++s->calls;
    memset(stamps,0,n*sizeof(int));
    uint64_t start=tf_ticks();
    using namespace adaptive;
    Work w=s->rest.restore(s->plans);
    auto& j=w.job;
    int rc=0;
    if(s->band && (w.needs_plans() || (w.fitted() && !j.cut))){
        Bands bands{w,s->band,j,s->scroll};
        rc=bands.execute([&](Bands::Stage,tf_task_fn fn,void* arg,int tasks){
            return tf_pool_run(&s->pool,fn,arg,tasks);
        },true);
        if(rc)return rc;
    }else{
        if(s->history && !j.cut && w.kind==Pair::Motion){
            j.history=s->history;
            if((rc=tf_pool_run(&s->pool,refill,&j,2*(H/8))))return rc;
            j.a=s->history+(j.src&1)*bytes;
            j.b=s->history+((j.src+1)&1)*bytes;
        }
        if((rc=tf_pool_run(&s->pool,dispatch<&Work::render>,&w,draw_tasks)))return rc;
    }
    stamps[4]=int(tf_ticks()-start);
    for(int k=0;k<w.count;k++)if((rc=maintain(j.output(k),bytes,true)))return rc;
    stamps[5]=int(tf_ticks()-start);
    for(int i=6;i<10;i++)stamps[i]=stamps[5];
    stamps[10]=int(j.cut);
    s->next=j.src+1;
    return 0;
}
// Untimed diagnostics. Compare each full retained frame with its source
// after an RPC boundary. No rows of either picture leave the DSP.
int resident_inspect(remote_handle64 h,int previous,int current,int* result,int n){
    auto* s=get(h);
    if(!s || !s->ready || !s->history || s->next<=0 || !result || n!=10 ||
       unsigned(previous)>=unsigned(s->attached) || current!=s->previous || previous!=s->previous_source ||
       unsigned(current)>=unsigned(s->attached) || previous==current)return AEE_EBADPARM;
    for(int k=0;k<2;k++){
        auto* src=s->plane[k?current:previous];
        int rc=maintain(src,bytes,false);
        if(rc)return rc;
        auto* retained=s->history+((s->next-1+k)&1)*bytes;
        int changed=0,peak=0,first=-1,last=-1,bits=0;
        for(int i=0;i<bytes;i+=4){
            uint32_t x,y;
            memcpy(&x,src+i,4);memcpy(&y,retained+i,4);
            if(x==y)continue;
            for(int c=0;c<4;c++,x>>=8,y>>=8)if((x^y)&255){
                int delta=diff(x&255,y&255);
                if(delta>peak)peak=delta;
                if(first<0)first=i+c;
                last=i+c;
                bits|=(x^y)&255;
                changed++;
            }
        }
        result[5*k]=changed;result[5*k+1]=peak;result[5*k+2]=bits;
        result[5*k+3]=first;result[5*k+4]=last;
    }
    return 0;
}
}
