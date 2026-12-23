// Private to the experimental worker. One serialized caller per resident handle.
#pragma once
#include "../five.h"
#ifdef ZFG_SPARSE
#include "sparse/select.h"
#endif
#include <new>

namespace protect {
// A and B share the *same compiled worker*. The only switch is a hidden
// read-only value linked from a separate TU. No runtime control surface.
extern const unsigned enabled __attribute__((visibility("hidden")));
#ifdef ZFG_SPARSE
constexpr int parts=sparse::tasks;
#else
constexpr int parts=4;
#endif
struct alignas(128) Context {
#ifdef ZFG_SPARSE
    sparse::Storage history;
#else
    five::State history;
    five::Scratch scratch[parts];
#endif
    int previous;
};

inline void forget(Context* p){
    if(p)p->history.valid=false;
}
inline void destroy(Context* p){
    if(p){
        p->~Context();
        free(p);
    }
}

struct Run {
    Context* ctx;
    const uint8_t* a;
    const uint8_t* b;
    uint8_t* m;
    bool chain;
#ifdef ZFG_SPARSE
    const zr::Grid* grids;
#endif
    static void task(void* raw,int i,int){
        auto& r=*static_cast<Run*>(raw);
#ifdef ZFG_SPARSE
        sparse::zone(r.ctx->history,r.grids,i,r.chain,r.a,r.b,r.m);
#else
        constexpr int rows=(five::height-8)/parts;
        static_assert(rows*parts==five::height-8);
        five::band(r.a,r.b,r.m,r.ctx->history,r.ctx->scratch[i],4+i*rows,4+(i+1)*rows,r.chain);
#endif
    }
};

// Take the continuity token at entry. Never restore it on a request, pool,
// flush or release failure. The unmodified client turns an ID mismatch into
// slot zero. The worker independently verifies the previously attached plane.
struct Ticket {
    Context* old;
    Context* ready=nullptr;
    int slot;
    int previous=-1;
    bool chain;
    Ticket(Context* p,int index):old(p),slot(index),chain(p && index>0 &&
            p->history.valid && p->history.last==uint64_t(index)){
        forget(p);
    }
    int draw(Context*& owner,tf_pool& pool,int mode,unsigned word,const int* planes,int count,
             bool cut,const uint8_t* a,const uint8_t* b,uint8_t* output,const void* grids=nullptr){
        if(!enabled || mode!=70 || word!=0x102u || count!=1 || cut)return 0;
#ifdef ZFG_SPARSE
        if(!grids)return AEE_EBADPARM;
#else
        (void)grids;
#endif
        if(!planes || !a || !b || !output || owner!=old || slot<0 ||
           ((uintptr_t(a)|uintptr_t(b)|uintptr_t(output))&127))return AEE_EBADPARM;
        auto overlaps=[](uintptr_t x,uintptr_t y){
            return (x<y?y-x:x-y)<uintptr_t(4*five::width*five::height);
        };
        if(overlaps(uintptr_t(a),uintptr_t(b)) || overlaps(uintptr_t(a),uintptr_t(output)) ||
           overlaps(uintptr_t(b),uintptr_t(output)))return AEE_EBADPARM;
        if(!owner){
            void* mem=tf_alloc(sizeof(Context));
            if(!mem)return AEE_ENOMEMORY;
            owner=new(mem) Context;
        }
        Run work{owner,a,b,output,chain && owner->previous==planes[0]
#ifdef ZFG_SPARSE
                 ,static_cast<const zr::Grid*>(grids)
#endif
        };
        int rc=tf_pool_run(&pool,Run::task,&work,parts);
        if(rc)return rc;
        previous=planes[1];
        ready=owner;
        return 0;
    }
    int finish(int rc){
        if(!rc && ready){
            ready->previous=previous;
            ready->history.last=uint64_t(slot)+1;
            ready->history.valid=true;
        }
        return rc;
    }
};
} // namespace protect
