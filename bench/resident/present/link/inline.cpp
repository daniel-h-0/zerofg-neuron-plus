#ifndef RESIDENT_HOST_ONLY
#error The caller cannot link the hardware worker
#endif
#include "inline.h"
#include "interval.hpp"
#include "client.hpp"
#include <memory>
#include <utility>

using zr::link::Channel;
using zr::link::Client;

struct zfn_session {
    Client client;
    const int mode;
    int previous=-1,next=0;
    uint64_t previous_id=0,previous_ns=0;
    bool failed=false,progressive=false,clocked=false,busy=false;
    zfn_session(Channel& c,const zfn_options& o) noexcept:
        client(std::exchange(c.fd,-1),{o.width,o.height}),mode(o.mode){}
};

static_assert(ZFN_SLOTS==zr::link::buffers && ZFN_INPUTS==zr::Planes::sources &&
              ZFN_OUTPUTS==zr::outputs);
static int open_session(zfn_session** out,int owned,const zfn_options* options,bool split,bool clocked=false){
    Channel c(owned);
    if(!out)return ZFN_INVALID;
    *out=nullptr;
    if(owned<0 || !options)return ZFN_INVALID;
    auto& o=*options;
    if(!zr::Geometry::supported(o.width,o.height) || o.mode<52 || o.mode>zr::latest_mode ||
       (clocked && o.mode<zr::Schedule::clock_mode) ||
       o.workers<1 || o.workers>4 || o.corner<1 || o.corner>3)return ZFN_INVALID;
    try{
        auto session=std::make_unique<zfn_session>(c,o);
        session->client.connect(o.workers,o.corner,o.height==720?3:18,true,split,clocked);
        session->clocked=clocked;
        session->progressive=split;
        *out=session.release();
        return ZFN_OK;
    }catch(...){return ZFN_FAILED;}
}

extern "C" int zfn_open(zfn_session** out,int owned,const zfn_options* options){
    return open_session(out,owned,options,false);
}

extern "C" int zfn_open_progressive(zfn_session** out,int owned,const zfn_options* options){
    return open_session(out,owned,options,true);
}

extern "C" int zfn_open_clocked(zfn_session** out,int owned,const zfn_options* options,int progressive){
    if(unsigned(progressive)>1)return open_session(out,owned,nullptr,false);
    return open_session(out,owned,options,progressive!=0,true);
}

extern "C" AHardwareBuffer* zfn_image(zfn_session* s,int32_t slot){
    return s && !s->failed && unsigned(slot)<ZFN_SLOTS?s->client.images.buffers[slot].buffer:nullptr;
}

static int generate(zfn_session* s,const zfn_pair* p,zfn_ready first,void* context,
                    uint64_t a_ns=0,uint64_t b_ns=0){
    if(!s || s->busy || (first && !s->progressive))return ZFN_INVALID;
    if(s->failed)return ZFN_FAILED;
    if(s->clocked!=(b_ns!=0))return ZFN_INVALID;
    if(!p || !p->a_id || !p->b_id || p->a_id==p->b_id)return ZFN_INVALID;
    uint32_t word=zr::link::encode(p->phase,p->count);
    if(!word)return ZFN_INVALID;
    zr::link::TimedRequest q{};
    auto& r=q.batch;
    r.serial=1; // preflight only, the client owns packet numbering
    r.sequence=s->previous==p->a && s->previous_id==p->a_id && s->previous_ns==a_ns?s->next:0;
    r.mode=s->mode;
    r.n=int(p->count)+2;
    r.order[0]=p->a;
    r.order[1]=p->b;
    for(unsigned k=0;k<p->count;k++)r.order[2+k]=p->output[k];
    q.schedule=word;
    if(!zr::link::valid(q,r.serial))return ZFN_INVALID;
    int marks[zr::link::stamps]{};
    s->busy=true;
    int rc=s->client.process_at(r.sequence,r.mode,r.order,r.n,marks,word,first,context,uint32_t(b_ns-a_ns));
    s->busy=false;
    if(rc){
        s->failed=true;
        return ZFN_FAILED;
    }
    s->previous=p->b;
    s->previous_ns=b_ns;
    s->previous_id=p->b_id;
    s->next=r.sequence==0x7ffffffd?0:r.sequence+1;
    return ZFN_OK;
}

extern "C" int zfn_generate(zfn_session* s,const zfn_pair* p){
    return generate(s,p,nullptr,nullptr);
}

extern "C" int zfn_generate_progressive(zfn_session* s,const zfn_pair* p,zfn_ready first,void* context){
    if(!first)return ZFN_INVALID;
    return generate(s,p,first,context);
}

extern "C" int zfn_generate_clocked(zfn_session* s,const zfn_pair* p,uint64_t a_ns,uint64_t b_ns,
                                    zfn_ready first,void* context){
    if(b_ns<=a_ns || b_ns-a_ns>UINT32_MAX)return ZFN_INVALID;
    return generate(s,p,first,context,a_ns,b_ns);
}

extern "C" void zfn_reset(zfn_session* s){
    if(s && !s->busy)s->previous=-1;
}

extern "C" int zfn_close(zfn_session* session){
    if(!session || session->busy)return ZFN_INVALID;
    std::unique_ptr<zfn_session> s(session);
    if(s->failed)return ZFN_FAILED;
    try{
        s->client.finish();
        return ZFN_OK;
    }catch(...){return ZFN_FAILED;}
}
