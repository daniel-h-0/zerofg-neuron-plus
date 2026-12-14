// This helper alone links FastRPC. The app-side adapter receives Android
// buffer handles once and never handles a DSP mapping or a remote ID.
#include "wire.hpp"
#include "../../planes.hpp"
#include <signal.h>
#include <cstdio>
#include <cstdlib>

namespace zr::link {
static_assert(Planes::total==buffers && outputs+2==capacity);
struct Owner {
    remote_handle64 h=0;
    Planes planes;
    int close(){
        int status=h?resident_close(h):0;
        h=0;
        return status|planes.close();
    }
    ~Owner(){close();}
    void offer(const Channel& channel,const Hello& req,bool timed){
        if(req.width!=W || req.height!=H || req.pitch!=pitch ||
           req.workers<1 || req.workers>4 || req.corner<1 || req.corner>3 ||
           req.flags!=(H==720?3:18))throw std::runtime_error("unsupported layout");
        remote_rpc_control_unsigned_module config{};
        config.domain=3;
        config.enable=1;
        require_ok(remote_session_control(DSPRPC_CONTROL_UNSIGNED_MODULE,&config,sizeof(config)),"session");
        require_ok(resident_open(resident_URI "&_dom=cdsp",&h),"open");
        int geometry[4]{};
        require_ok(resident_shape(h,geometry,timed?4:3),"geometry");
        if(geometry[0]!=W || geometry[1]!=H || geometry[2]!=pitch ||
           (timed && !(geometry[3]&Schedule::capability)))
            throw std::runtime_error("mismatched DSP build");
        planes.bind(h,req.workers,req.corner);
        require_ok(resident_cache(h,req.flags),"VTCM");
        Ready reply{};
        if(timed)reply.reserved=Schedule::capability;
        reply.width=W;reply.height=H;reply.pitch=pitch;
        for(int s=0;s<buffers;s++){
            auto& p=planes.buffers[s];
            require_ok(AHardwareBuffer_getId(p.buffer,&reply.ids[s]),"hardware buffer id");
            reply.sizes[s]=p.size;
        }
        if(!channel.send(reply))throw std::runtime_error("image offer");
        for(auto& p:planes.buffers)
            require_ok(AHardwareBuffer_sendHandleToUnixSocket(p.buffer,channel.fd),"share image");
    }
};
int serve(int fd){
    Channel c(fd);
    c.limit(20);
    Hello req{};
    if(!c.receive(req))return 2;
    Owner s;
    const bool timed=(req.flags&Schedule::capability)!=0;
    req.flags&=~Schedule::capability;
    s.offer(c,req,timed);
    c.allow_idle();
    uint32_t expected=1;
    for(;;){
        TimedRequest m{};
        auto& r=m.batch;
        if(timed){
            if(!c.receive(m) || !valid(m,expected))return 3;
        }else if(!c.receive(r) || !valid(r,expected))return 3;
        ++expected;
        Reply a{};
        a.serial=r.serial;
        if(!r.n){
            a.rc=resident_stats(s.h,a.marks,3);
            a.rc|=s.close();
            return c.send(a) && !a.rc?0:4;
        }
        const auto start=mono();
        a.rc=timed?resident_timed(s.h,r.sequence,r.mode,m.schedule,r.order,r.n,a.marks,stamps)
                  :resident_process(s.h,r.sequence,r.mode,r.order,r.n,a.marks,stamps);
        a.work_ns=mono()-start;
        if(!c.send(a) || a.rc)return 5;
    }
}
}
int main(int argc,char** argv){
    try{
        if(argc!=2)return 1;
        char* after=nullptr;
        long fd=strtol(argv[1],&after,10);
        if(!after || *after || fd<3 || fd>65535)return 1;
        signal(SIGPIPE,SIG_IGN);
        return zr::link::serve(int(fd));
    }catch(const std::exception& e){
        fprintf(stderr,"owner failed: %s\n",e.what());
        return 1;
    }
}
