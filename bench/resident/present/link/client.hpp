// Client for a preconnected trusted owner. Only its worker sends commands.
// The thread that constructs and drains this object owns all other calls.
#pragma once
#include "wire.hpp"
#include "../../planes.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <sys/stat.h>

namespace zr::link {
class Client {
    Channel channel;
    uint32_t sent=0,extra=0;
    bool connected=false,fault=false,timed=false,progressive=false,clocked=false;
    uint64_t total_ns=0,owner_ns=0,worst_ns=0;
    int error() noexcept{
        fault=true;
        channel.close();
        return -1;
    }
    bool send(const Request& q,uint32_t schedule,uint32_t elapsed=0) noexcept{
        if(clocked){
            ClockedRequest stamp{{q,schedule},elapsed};
            return valid(stamp,sent+1) && channel.send(stamp);
        }
        if(elapsed)return false;
        if(!timed)return !schedule && valid(q,sent+1) && channel.send(q);
        TimedRequest extended{q,schedule};
        return valid(extended,sent+1) && channel.send(extended);
    }
    int run(int slot,int mode,const int* ids,int n,int* marks,int count,uint32_t schedule=0,
            void (*first)(void*)=nullptr,void* ctx=nullptr,uint32_t elapsed=0) noexcept{
        if(fault || !connected || !ids || !marks || count!=stamps || n<3 || n>capacity)return error();
        Request q{};
        q.serial=sent+1;q.sequence=slot;q.mode=mode;q.n=n;
        std::copy_n(ids,n,q.order);
        Reply r{};
        auto t=mono();
        bool split=progressive && n>3;
        if(!send(q,schedule,elapsed) || !channel.completion(q.serial,split,t,r,first,ctx))return error();
        if(split)++extra;
        auto dt=mono()-t;
        if(r.work_ns>dt)return error();
        ++sent;
        total_ns+=dt;
        owner_ns+=r.work_ns;
        worst_ns=std::max(worst_ns,dt-r.work_ns);
#ifdef ZFN_PAIR_TIMING
        last={dt,r.work_ns};
#endif
        std::copy_n(r.marks,stamps,marks);
        return 0;
    }
public:
#ifdef ZFN_PAIR_TIMING
    struct { uint64_t round_trip_ns,owner_ns; } last{};
#endif
    Planes images;
    explicit Client(int owned,Geometry dims)noexcept:channel(owned),images(dims){}
    Client(const Client&)=delete;
    remote_handle64 token() noexcept{return reinterpret_cast<uintptr_t>(this);}
    static int process(remote_handle64 ctx,int seq,int mode,const int* ids,int n,int* marks,int count) noexcept{
        if(!ctx)return -1;
        return reinterpret_cast<Client*>(uintptr_t(ctx))->run(seq,mode,ids,n,marks,count);
    }
    int process_at(int seq,int mode,const int* ids,int n,int* marks,uint32_t schedule,
                   void (*first)(void*)=nullptr,void* ctx=nullptr,uint32_t elapsed=0) noexcept{
        if(first && !progressive)return error();
        return run(seq,mode,ids,n,marks,stamps,schedule,first,ctx,elapsed);
    }
    void connect(int workers,int corner,int flags,bool use_phases=false,bool split=false,bool use_clock=false){
        if(connected || channel.fd<0)throw std::runtime_error("link already used");
        const auto& size=images.geometry;
        if(!size.supported())throw std::runtime_error("unsupported link geometry");
        const int w=size.width,hgt=size.height,row=size.stride(),length=size.length();
        channel.limit(10);
        Hello h{};
        h.width=w;h.height=hgt;h.pitch=row;h.workers=workers;h.corner=corner;h.flags=flags;
        timed=use_phases;
        if((split || use_clock) && !timed)throw std::runtime_error("extension needs timed mode");
        clocked=use_clock;
        progressive=split;
        uint32_t features=(timed?Schedule::capability:0)|(split?Schedule::progressive:0)
                           |(clocked?Schedule::clocked:0);
        h.flags|=features;
        Ready r{};
        static_assert(Planes::total==buffers && outputs+2==capacity);
        if(!channel.send(h) || !channel.receive(r) || r.width!=w || r.height!=hgt ||
           r.pitch!=row || r.reserved!=features)throw std::runtime_error("incompatible peer");
        struct stat meta[buffers]{};
        for(int i=0;i<buffers;i++){
            Plane& p=images.buffers[i];
            require_ok(AHardwareBuffer_recvHandleFromUnixSocket(channel.fd,&p.buffer),"receive image");
            if(!p.buffer)throw std::runtime_error("empty handle");
            AHardwareBuffer_Desc d{};
            AHardwareBuffer_describe(p.buffer,&d);
            uint64_t id{};
            require_ok(AHardwareBuffer_getId(p.buffer,&id),"received id");
            if(id!=r.ids[i] || d.width!=uint32_t(w) || d.height!=uint32_t(hgt) ||
               d.stride!=uint32_t(w) || d.layers!=1 ||
               d.format!=AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM ||
               !(d.usage&AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE) ||
               !(d.usage&AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT))
                throw std::runtime_error("image identity");
            p.fd=allocationFd(p.buffer,length,length+128*row);
            if(fstat(p.fd,meta+i) || meta[i].st_size!=r.sizes[i] ||
               meta[i].st_size<length || meta[i].st_size>length+128*row)
                throw std::runtime_error("image size");
            p.size=r.sizes[i];
            for(int k=0;k<i;k++)
                if(r.ids[k]==id || (meta[i].st_dev==meta[k].st_dev &&
                   meta[i].st_ino==meta[k].st_ino))throw std::runtime_error("duplicate handle");
        }
        channel.limit(3);
        connected=true;
        fprintf(stderr,"link ready handles=%d geometry=%dx%d pitch=%d\n",buffers,w,hgt,row);
    }
    // Drain the presenter and release the adapter before calling finish.
    // On a fault the images are never returned to a new session.
    void finish(){
        Request q{};
        q.serial=sent+1;
        Reply r{};
        if(fault || !connected || !send(q,0) || !channel.receive(r) ||
           r.serial!=q.serial || r.rc || r.marks[0]!=int(sent+extra)){
            error();
            throw std::runtime_error("owner shutdown");
        }
        channel.close();
        connected=false;
        require_ok(images.close(),"release shared handles");
        fprintf(stderr,"local calls=%d reloads=%d losses=%d\n",r.marks[0],r.marks[1],r.marks[2]);
        if(progressive)fprintf(stderr,"progressive pairs=%u tails=%u\n",sent,extra);
        fprintf(stderr,"link complete rpc=%u total_ns=%llu service_ns=%llu worst_extra_ns=%llu\n",
                sent+extra,(unsigned long long)total_ns,(unsigned long long)owner_ns,
                (unsigned long long)worst_ns);
    }
};
} // namespace zr::link
