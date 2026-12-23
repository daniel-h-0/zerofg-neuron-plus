// Lab switch for the shared motion slot (../../adaptive/stack/publication.h).
// Nothing here runs unless RESIDENT_PUBLISH is 0, 1 or 2 in the owner's
// environment. With 0 the owner only keeps the worker's total ticks of
// every pair, as the unarmed arm of a comparison. With 1 it arms a slot
// and counts what a reader on this processor finds after every pair.
// With 2 a second thread also looks while the worker runs, to learn
// whether the record can be read before the call returns. One line is
// printed when the session closes. No record goes to a consumer yet.
// Android only. Compiled, never run: see adaptive/stack/README.md.
#pragma once
#include "wire.hpp"
#include "../../adaptive/stack/publication.h"
#include "rpcmem.h"
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>

namespace zr::link {
struct Published {
    static constexpr int length=8192;
    void* slot=nullptr;
    int fd=-1,level=-1,mode=0,outputs=0;
    bool mapped=false;
    uint32_t tag=0,generation=0;
    adaptive::stack::Expect expect{};
    uint32_t seen[6]{},pairs=0,early=0,moving=0;
    std::vector<uint32_t> ready,spent,total,moving_ready,moving_total;
    std::vector<uint64_t> lead_ns;
    std::mutex m;
    std::condition_variable wake;
    std::thread poller;
    bool watching=false,quit=false;
    uint64_t first_seen=0;

    bool sync(uint64_t how){
        dma_buf_sync val{how};
        int rc;
        do rc=ioctl(fd,DMA_BUF_IOCTL_SYNC,&val);while(rc<0 && errno==EINTR);
        return !rc;
    }
    adaptive::stack::Seen look(adaptive::stack::Head* head,uint32_t* flags=nullptr){
        motion_pair::Record record;
        if(!sync(DMA_BUF_SYNC_START|DMA_BUF_SYNC_READ))return adaptive::stack::Seen::foreign;
        auto result=adaptive::stack::read(slot,expect,record,head);
        sync(DMA_BUF_SYNC_END|DMA_BUF_SYNC_READ);
        if(flags && result==adaptive::stack::Seen::complete)*flags=record.flags;
        return result;
    }
    void watch(){
        std::unique_lock<std::mutex> lock(m);
        for(;;){
            wake.wait(lock,[&]{return watching || quit;});
            if(quit)return;
            if(!first_seen && look(nullptr)==adaptive::stack::Seen::complete)first_seen=mono();
            lock.unlock();
            usleep(50);
            lock.lock();
        }
    }
    void arm(remote_handle64 h){
        const char* v=getenv("RESIDENT_PUBLISH");
        if(!v || v[0]<'0' || v[0]>'2' || v[1])return;
        if(v[0]=='0'){
            level=0;
            return;
        }
        slot=rpcmem_alloc(RPCMEM_HEAP_ID_SYSTEM,RPCMEM_DEFAULT_FLAGS,length);
        fd=slot?rpcmem_to_fd(slot):-1;
        if(fd<0 || fastrpc_mmap(3,fd,slot,0,length,FASTRPC_MAP_FD)){
            fprintf(stderr,"publish: no slot\n");
            release();
            return;
        }
        mapped=true;
        tag=uint32_t(mono())|1;
        if(int rc=resident_publish(h,fd,length,tag)){
            fprintf(stderr,"publish: refused rc=%d\n",rc);
            release();
            return;
        }
        level=v[0]-'0';
        if(level==2)poller=std::thread([this]{watch();});
        fprintf(stderr,"publish: armed level=%d\n",level);
    }
    // Before the call that estimates the pair's motion.
    void before(const Request& r){
        if(level<0)return;
        std::lock_guard<std::mutex> lock(m);
        mode=r.mode;
        outputs=r.n-2;
        if(!level)return;
        if(!r.sequence)++generation;
        expect={tag,generation,uint32_t(r.sequence),uint32_t(r.order[0]),uint32_t(r.order[1]),0,0};
        first_seen=0;
        watching=level==2;
        if(watching)wake.notify_one();
    }
    // After that call has returned.
    void after(const Reply& a){
        if(level<0)return;
        const uint64_t now=mono();
        std::lock_guard<std::mutex> lock(m);
        watching=false;
        if(a.rc)return;
        ++pairs;
        total.push_back(uint32_t(a.marks[5]));
        if(!level)return;
        adaptive::stack::Head head{};
        uint32_t flags=0;
        auto result=look(&head,&flags);
        ++seen[int(result)];
        if(result==adaptive::stack::Seen::complete){
            ready.push_back(head.ready);
            spent.push_back(head.spent);
            if(flags&(motion_pair::camera|motion_pair::local)){
                ++moving;
                moving_ready.push_back(head.ready);
                moving_total.push_back(uint32_t(a.marks[5]));
            }
        }
        if(first_seen){
            ++early;
            lead_ns.push_back(now-first_seen);
        }
    }
    template<class T> static T median(std::vector<T>& v){
        if(v.empty())return 0;
        std::nth_element(v.begin(),v.begin()+v.size()/2,v.end());
        return v[v.size()/2];
    }
    // Ticks are the worker's, 19.2 MHz (flow/rpc/tf_common.h).
    // total is marks[5] of the call that estimated the pair's motion.
    void report(){
        if(level<0)return;
        fprintf(stderr,"publish: height=%d mode=%d outputs=%d level=%d pairs=%u complete=%u absent=%u busy=%u "
                "torn=%u stale=%u foreign=%u early=%u moving=%u median_ticks total=%u ready=%u spent=%u "
                "moving_total=%u moving_ready=%u median_lead_ns=%llu\n",
                H,mode,outputs,level,pairs,seen[0],seen[1],seen[2],seen[3],seen[4],seen[5],early,moving,
                median(total),median(ready),median(spent),median(moving_total),median(moving_ready),
                (unsigned long long)median(lead_ns));
    }
    void release(){
        if(poller.joinable()){
            {
                std::lock_guard<std::mutex> lock(m);
                quit=true;
            }
            wake.notify_one();
            poller.join();
        }
        if(mapped)fastrpc_munmap(3,fd,slot,length);
        mapped=false;
        if(slot)rpcmem_free(slot);
        slot=nullptr;
        fd=-1;
        level=-1;
    }
};
} // namespace zr::link
