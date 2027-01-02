// This helper alone links FastRPC. The app-side adapter receives Android
// buffer handles once and never handles a DSP mapping or a remote ID.
#include "wire.hpp"
#include "../../planes.hpp"
#include "published.hpp"
#include <signal.h>
#include <cstdio>
#include <cstdlib>

namespace zr::link {
static_assert(Planes::total==buffers && outputs+2==capacity);
struct Owner {
    remote_handle64 h=0;
    Planes planes;
    Published published;
    int close(){
        int status=h?resident_close(h):0;
        h=0;
        published.report();
        published.release();
        return status|planes.close();
    }
    ~Owner(){close();}
    void offer(const Channel& channel,const Hello& req,uint32_t flags){
        bool timed=(flags&Schedule::capability)!=0;
        if(req.width!=W || req.height!=H || req.pitch!=pitch ||
           req.workers<1 || req.workers>4 || req.corner<1 || req.corner>3 ||
           (req.flags!=(H==720?3:18) && !(flags==Schedule::capability &&
              (req.flags==0 || req.flags==2 || req.flags==Schedule::pair_cache))))
            throw std::runtime_error("unsupported layout");
        open_worker(h);
        int geometry[4]{};
        require_ok(resident_shape(h,geometry,timed?4:3),"geometry");
        if(geometry[0]!=W || geometry[1]!=H || geometry[2]!=pitch ||
           (timed && (uint32_t(geometry[3])&flags)!=flags))
            throw std::runtime_error("mismatched DSP build");
        planes.bind(h,req.workers,req.corner);
        // Without a cache the same worker reads the registered planes and
        // stores both eighth-resolution levels in Session::levels.
        if(req.flags)require_ok(resident_cache(h,req.flags),"VTCM");
        published.arm(h);
        Ready reply{};
        reply.reserved=flags;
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
    const bool split=(req.flags&Schedule::progressive)!=0;
    const bool clocked=(req.flags&Schedule::clocked)!=0;
    const uint32_t features=req.flags&(Schedule::capability|Schedule::progressive|Schedule::clocked);
    if((split || clocked) && !timed)return 2;
    req.flags&=~features;
    s.offer(c,req,features);
    c.allow_idle();
    uint32_t expected=1;
    for(;;){
        ClockedRequest packet{};
        auto& m=packet.timed;
        auto& r=m.batch;
        if(clocked){
            if(!c.receive(packet) || !valid(packet,expected))return 3;
        }else if(timed){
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
        s.published.before(r);
        const auto start=mono();
        bool leading=split && r.n>3;
        if(clocked)a.rc=resident_clocked(s.h,r.sequence,r.mode,m.schedule,packet.elapsed_ns,leading,
                                        r.order,r.n,a.marks,stamps);
        else if(leading)a.rc=resident_leading(s.h,r.sequence,r.mode,m.schedule,r.order,r.n,a.marks,stamps);
        else if(timed)a.rc=resident_timed(s.h,r.sequence,r.mode,m.schedule,r.order,r.n,a.marks,stamps);
        else a.rc=resident_process(s.h,r.sequence,r.mode,r.order,r.n,a.marks,stamps);
        s.published.after(a);
        if(leading){
            a.work_ns=mono()-start;
            // A first reply always precedes the final reply on this
            // negotiated path. Distinct serials identify the two fences.
            a.serial=~r.serial;
            if(!c.send(a) || a.rc)return 5;
            a.serial=r.serial;
            a.rc=resident_remaining(s.h,a.marks,stamps);
        }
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
