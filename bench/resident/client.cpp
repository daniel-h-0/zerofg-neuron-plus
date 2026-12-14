// One process, three paths. Timed loops never read pixels on the CPU.
#include "gpu.hpp"
#include "resident.h"
#include "remote.h"
#include "rpcmem.h"
#include "adaptive/pipeline.h"
#include "adaptive/detail.h"
#include "linear.hpp"
#ifdef RESIDENT_PRESENTER
#include "present/replay.hpp"
#ifdef RESIDENT_SURFACE
#include "present/surface/session.hpp"
#endif
#endif
#include <array>
#include <memory>
#include <chrono>
#include <thread>
#include <algorithm>
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#include <fstream>
#include <string>

namespace {
using namespace zerofg;
using namespace zr;
using Clock=std::chrono::steady_clock;
using Pixels=std::vector<uint8_t>;
void ok(int rc,const char* which) {
    if(rc) throw std::runtime_error(std::string(which)+" rc="+std::to_string(rc));
}
double since(Clock::time_point t) {return std::chrono::duration<double,std::micro>(Clock::now()-t).count();}
struct Remote {
    remote_handle64 h{};
    int fd=-1;
    uint8_t* p{};
    std::unique_ptr<Planes> planes;
    bool mapped=false;
    const int length=getenv("RESIDENT_RING")?ring:arena;
    const int frames=length/bytes-outputs;
    void open(int workers,int corner) {
        remote_rpc_control_unsigned_module u{};
        u.domain=3;
        u.enable=1;
        ok(remote_session_control(DSPRPC_CONTROL_UNSIGNED_MODULE,&u,sizeof u),"session");
        ok(resident_open(resident_URI "&_dom=cdsp",&h),"open");
        int shape[3]{};
        ok(resident_shape(h,shape,3),"query geometry");
        check(shape[0]==W && shape[1]==H && shape[2]==pitch,"incompatible DSP geometry");
        fprintf(stderr,"resident geometry=%dx%d pitch=%d\n",W,H,pitch);
        if(getenv("RESIDENT_PLANES")){
            planes=std::make_unique<Planes>();
            planes->bind(h,workers,corner);
            return;
        }
        p=(uint8_t*)rpcmem_alloc(RPCMEM_HEAP_ID_SYSTEM,RPCMEM_DEFAULT_FLAGS,length);
        check(p,"arena");
        fd=rpcmem_to_fd(p);
        check(fd>=0,"fd");
        ok(fastrpc_mmap(3,fd,p,0,length,FASTRPC_MAP_FD),"map");
        mapped=true;
        ok(resident_bind(h,fd,length,workers,corner),"bind");
        fprintf(stderr,"mapped bytes=%d frames=%d\n",length,frames);
    }
    void sync(uint64_t flags) {
        dma_buf_sync val{flags};
        int rc;
        do rc=ioctl(fd,DMA_BUF_IOCTL_SYNC,&val); while(rc<0 && errno==EINTR);
        ok(rc,"sync");
    }
    int close(){
        int rc=h?resident_close(h):0;
        h=0;
        if(planes)rc|=planes->close();
        planes.reset();
        if(mapped) rc|=fastrpc_munmap(3,fd,p,length);
        mapped=false;
        if(p) rpcmem_free(p);
        p=nullptr;
        return rc;
    }
    ~Remote(){close();}
};

struct Record {
    double start{},elapsed{},to{},rpc{},from{};
    int t[11]{};
};
struct Harness {
    Remote& remote;
    Gpu gpu;
    Linear linear;
    std::unique_ptr<Interpolator> engine,linear_engine;
    Image real[samples],result[outputs];
    Pixels source;
    Buffer io,shared;
    int factor,steps,count,hz;
    uint32_t requested,rpc_schedule;
    int offset(int k)const{return requested?int((requested>>(8*(k+1)))&255):k+1;}
    int reference=0;
    uint64_t seq=1;
    static std::unique_ptr<Interpolator> create(const CreateInfo& info){
        auto e=Interpolator::Create(info);
        check(e && e->Resize(W,H,Gpu::format,Gpu::format)==Status::kSuccess,"resize");
        return e;
    }
    Harness(Remote& dsp,const char* input,int mult,int rate,uint32_t schedule=0)
        : remote(dsp),source(33*bytes),factor(schedule?int(schedule&255):mult),steps(32/factor),
          count(mult-1),hz(rate),requested(schedule),rpc_schedule(getenv("RESIDENT_ORDINAL")?0:schedule) {
        if(requested)fprintf(stderr,"timing span=%d schedule=%u rpc_schedule=%u steps=%d\n",
                              factor,requested,rpc_schedule,steps);
        std::ifstream file(input,std::ios::ate|std::ios::binary);
        check(file && file.tellg()==std::streamoff(source.size()),"source size");
        file.seekg(0);
        check(bool(file.read((char*)source.data(),source.size())),"source");
        auto info=gpu.initialize(loadTurnip, remote.p || remote.planes,false,6,bool(remote.planes));
        engine=create(info);
        // ReallyZero amortizes its surface search across pairs, even after
        // sequence gaps. Each comparator needs the same number of replays.
        if(remote.planes)linear_engine=create(info);
        if(remote.p) shared=gpu.buffer(remote.length,remote.fd);
        if(remote.planes)linear.init(gpu,*remote.planes);
        if(remote.p && getenv("RESIDENT_COMPARE")){
            check(remote.length==ring,"comparison requires rolling inputs");
            reference=mult==2?7:9;
            fprintf(stderr,"comparison path=1 mode=%d staged\n",reference);
        }
        io=gpu.buffer(outputs*bytes);
        gpu.begin();
        for(int s=0;s<=steps;s++) real[s]=gpu.image(W,H);
        for(int k=0;k<count;k++) result[k]=gpu.image(W,H);
        gpu.submit();
        if(remote.p && remote.length==arena){
            remote.sync(DMA_BUF_SYNC_START|DMA_BUF_SYNC_WRITE);
            for(int s=0;s<=steps;s++) memcpy(remote.p+s*bytes,source.data()+s*factor*bytes,bytes);
            remote.sync(DMA_BUF_SYNC_END|DMA_BUF_SYNC_WRITE);
        }
        for(int s=0;s<=steps;s++){
            memcpy(io.data,source.data()+s*factor*bytes,bytes);
            gpu.begin();gpu.barrier();
            gpu.copy(real[s].image,W,H,io,0,true);
            gpu.barrier();gpu.submit();
        }
        if(remote.p || remote.planes) puts("kind,round,leg,slot,path,mode,late_us,total_us,in_us,rpc_us,out_us,invalidate,luma,search,refine,draw,flush,cut");
    }
    void owner(bool acquire) {
        VkBufferMemoryBarrier b{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
        b.buffer=shared.buffer;
        b.size=VK_WHOLE_SIZE;
        b.srcQueueFamilyIndex=acquire?VK_QUEUE_FAMILY_FOREIGN_EXT:gpu.family;
        b.dstQueueFamilyIndex=acquire?gpu.family:VK_QUEUE_FAMILY_FOREIGN_EXT;
        if(acquire) b.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT;
        else b.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT;
        gpu.vkCmdPipelineBarrier(gpu.cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                 0,0,nullptr,1,&b,0,nullptr);
    }
    void pair(int slot,int path,int mode,Record& r){
        const auto t=Clock::now();
        if(!path){
            gpu.begin();
            for(int k=1;k<=count;k++)
                check(engine->Interpolate(gpu.cmd,k,real[slot],real[slot+1],float(offset(k-1))/factor,result[k-1])==
                        Status::kSuccess,"interpolation");
            gpu.submit();
        }else if(remote.planes){
            auto ids=Planes::order(slot);
            gpu.begin();
            linear.upload(gpu,ids,!slot,real[slot].image,real[slot+1].image);
            if(path==1){
                // One submission for the real and all generated outputs.
                for(int k=1;k<=count;k++){
                    int idx=ids[k+1];
                    linear.owner(gpu,idx,true);
                    check(linear_engine->Interpolate(gpu.cmd,k,real[slot],real[slot+1],float(offset(k-1))/factor,
                          linear.slots[idx])==Status::kSuccess,"linear interpolation");
                    linear.owner(gpu,idx,false);
                }
                gpu.submit();
            }else{
                gpu.submit();
                auto called=Clock::now();
                r.to=since(t);
                if(rpc_schedule)
                    ok(resident_timed(remote.h,slot,mode,rpc_schedule,ids.data(),count+2,r.t,11),"timed");
                else ok(resident_process(remote.h,slot,mode,ids.data(),count+2,r.t,11),"process");
                r.rpc=since(called);
            }
        }else{
            // In compact mode both measured paths include a real Vulkan
            // producer. Path 1 ends in shared memory, path 2 in GPU images.
            if(path==2 || remote.length==ring){
                gpu.begin();owner(true);
                if(!slot) gpu.copy(real[slot].image,W,H,shared,slot*bytes,false);
                gpu.copy(real[slot+1].image,W,H,shared,((slot+1)%remote.frames)*bytes,false);
                owner(false);gpu.submit();
                r.to=since(t);
            }
            auto called=Clock::now();
            ok(resident_generate(remote.h,slot,mode,count,r.t,11),"generate");
            r.rpc=since(called);
            if(path==2){
                auto returned=Clock::now();
                gpu.begin();owner(true);
                for(int k=0;k<count;k++) gpu.copy(result[k].image,W,H,shared,(remote.frames+k)*bytes,true);
                owner(false);gpu.barrier();gpu.submit();
                r.from=since(returned);
            }
        }
        r.elapsed=since(t);
    }
    void capture(int path,Pixels& out,int slot) {
        if(remote.planes && path){
            auto ids=Planes::order(slot);
            auto& buffers=remote.planes->buffers;
            for(int k=0;k<2;k++){
                buffers[ids[k]].transfer(out.data(),false);
                check(!memcmp(out.data(),source.data()+(slot+k)*factor*bytes,bytes),"linear source");
            }
            gpu.begin();
            for(int k=0;k<count;k++){
                buffers[ids[2+k]].transfer(out.data()+k*bytes,false);
                linear.read(gpu,ids[2+k],io,k*bytes);
            }
            gpu.hostRead();gpu.submit();
            check(!memcmp(out.data(),io.data,out.size()),"Android lock vs Vulkan");
        }else if(path==1){
            remote.sync(DMA_BUF_SYNC_START|DMA_BUF_SYNC_READ);
            memcpy(out.data(),remote.p+remote.frames*bytes,out.size());
            remote.sync(DMA_BUF_SYNC_END|DMA_BUF_SYNC_READ);
        }else{
            gpu.begin();gpu.barrier();
            for(int k=0;k<count;k++) gpu.copy(result[k].image,W,H,io,k*bytes,false);
            gpu.hostRead();gpu.submit();
            memcpy(out.data(),io.data,out.size());
        }
    }
    void reset(){
        seq+=100;
        for(int i=0;i<=steps;i++) real[i].sequence=seq+i;
    }
    static long long ns(Clock::time_point t) {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count();
    }
    // A separate process renders as quickly as its own Turnip device allows.
    // Store timestamps in memory so disk traffic cannot stall the competitor.
    void compete(int seconds) {
        std::vector<long long> done;
        done.reserve(20000);
        sweep(0,0,-1,0);
        auto begin=Clock::now();
        fprintf(stderr,"competing\n");
        do{
            reset();
            for(int i=0;i<steps;i++) {
                Record r{};
                pair(i,0,0,r);
                done.push_back(ns(Clock::now()));
            }
        }while(Clock::now()-begin<std::chrono::seconds(seconds));
        for(auto v:done) printf("%lld\n",v);
        fprintf(stderr,"complete %zu\n",done.size());
    }
    void sweep(int path,int mode,int n,int leg) {
        reset();
        Record rows[samples]{};
        auto begin=Clock::now();
        for(int i=0;i<steps;i++){
            if(hz && n>=0){
                auto due=begin+std::chrono::nanoseconds(1000000000LL*i/hz);
                if(i) std::this_thread::sleep_until(due);
                rows[i].start=since(due);
            }
            if(path==1 && reference)pair(i,2,reference,rows[i]);
            else if(path!=3)pair(i,path,mode,rows[i]);
        }
        if(n<0) return;
        if(hz){
            auto end=begin+std::chrono::nanoseconds(1000000000LL*steps/hz);
            std::this_thread::sleep_until(end);
            fprintf(stderr,"window %d %d %d %lld %lld\n",n,leg,path,ns(begin),ns(end));
        }
        for(int i=0;i<steps;i++){
            const Record& r=rows[i];
            const int* t=r.t;
            int draw=0,flush=0;
            for(int k=0;k<count;k++){
                draw+=t[4+2*k]-t[3+2*k];
                flush+=t[5+2*k]-t[4+2*k];
            }
            printf("time,%d,%d,%d,%d,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%d,%d,%d,%d,%d,%d,%d\n",
                n,leg,i,path,(path==1 && reference)?reference:mode,r.start,r.elapsed,r.to,r.rpc,r.from,
                t[0],t[1]-t[0],t[2]-t[1],t[3]-t[2],draw,flush,t[10]);
        }
    }
    void quality(int mode,int verify,const char* folder) {
        bool inspect=getenv("RESIDENT_INSPECT")!=nullptr;
        int mismatch=0;
        check(!inspect || (remote.planes && verify>0),"inspection requires linear verification");
        diagnostic::Observer observer(folder,count,!requested && mode>=10 && !inspect && verify==steps && remote.planes);
        if(remote.planes){
            int t[11]{};
            auto ids=Planes::order(0);
            auto bad=[&](int slot,int size=3){
                check(resident_process(remote.h,slot,mode,ids.data(),size,t,11)!=0,
                      "invalid plane order accepted");
            };
            if(requested){
                // Neither a bad time nor a bad mode may consume slot 0.
                for(uint32_t word:{0u,1u,0x01010105u,0x03040205u,requested&~255u}){
                    check(resident_timed(remote.h,0,mode,word,ids.data(),count+2,t,11)!=0,
                          "malformed time accepted");
                }
                check(resident_timed(remote.h,0,51,requested,ids.data(),count+2,t,11)!=0,
                      "untimed mode accepted");
            }
            bad(1);bad(0,2);
            ids[2]=ids[0];bad(0);
            ids[2]=Planes::total;bad(0);
            ids[2]=-1;bad(0);
        }
        reset();
        Pixels image(count*bytes),control(count*bytes),returned(count*bytes);
        // Replaying a slot twice would violate source history. Finish the
        // resident sequence before testing the Vulkan path from slot zero.
        std::vector<Pixels> saved(steps);
        for(int i=0;i<steps;i++){
            Record r{};
            pair(i,1,mode,r);
            saved[i].resize(count*bytes);
            capture(1,saved[i],i);
        }
        if(remote.planes){
            // The accelerated path must supply all pixels itself, even if
            // a previous replay filled every slot with valid images.
            memset(image.data(),0xa5,bytes);
            for(auto& p:remote.planes->buffers)p.transfer(image.data(),true);
            reset();
        }else{
            remote.sync(DMA_BUF_SYNC_START|DMA_BUF_SYNC_WRITE);
            memset(remote.p,0xa5,remote.length);
            remote.sync(DMA_BUF_SYNC_END|DMA_BUF_SYNC_WRITE);
        }
        std::unique_ptr<State> s(new State{});
        std::unique_ptr<adaptive::Eighth[]> levels(new adaptive::Eighth[2]);
        std::ofstream metrics(std::string(folder)+"/scores"+std::to_string(mode)+".csv");
        metrics<<"slot,phase,region,n,turnip,resident,blend,near,large_gpu,large_dsp,cut\n";
        bool equal=true;
        for(int i=0;i<steps;i++){
            Record r{},u{};
            pair(i,0,mode,r); capture(0,control,i);
            pair(i,2,mode,u); capture(2,image,i);
            if(inspect){
                auto ids=Planes::order(i);
                int z[10]{};
                ok(resident_inspect(remote.h,ids[0],ids[1],z,10),"inspect");
                for(int k=0;k<2;k++){
                    const int* t=z+5*k;
                    fprintf(stderr,"retained %d %d %d %d %d %d %d\n",
                            i,k,t[0],t[1],t[2],t[3],t[4]);
                }
            }
            if(remote.planes){
                if(control!=saved[i]){
                    equal=false;
                    for(int k=0;k<count;k++){
                        int peak=0,changed=0,alpha=0,stored=0,native=0;
                        auto* target=source.data()+(i*factor+offset(k))*bytes;
                        for(int l=0;l<bytes;l++){
                            int g=control[k*bytes+l],s=saved[i][k*bytes+l];
                            if((l&3)==3)alpha+=g!=s;
                            else{
                                peak=std::max(peak,diff(g,s));
                                changed+=g!=s;
                                stored+=diff(s,target[l]);
                                native+=diff(g,target[l]);
                            }
                        }
                        fprintf(stderr,"gpu_cmp pair=%d output=%d changed=%d peak=%d alpha=%d tiled=%d plane=%d\n",
                                i,k,changed,peak,alpha,native,stored);
                    }
                }
                if(!i){
                    auto ids=Planes::order(1);
                    ids[0]=0;
                    check(resident_process(remote.h,1,mode,ids.data(),count+2,r.t,11)!=0,
                          "wrong previous real accepted");
                }
            }else check(image==saved[i],"Vulkan round trip");
            const auto* a=source.data()+i*factor*bytes;
            const auto* b=a+factor*bytes;
            if(i<verify){
                Job job{s.get(),a,b,returned.data(),i,mode,2,false};
                check(job.schedule.set(rpc_schedule,count),"invalid reference schedule");
                bool planned=false;
                if(mode>=10){
                    adaptive::Work reference_work{job,levels.get(),count};
                    reference_work.plans=observer.trace.get();
                    reference_work.run();
                    observer.model(reference_work);
                    planned=reference_work.needs_plans();
                }else{
                    for(int j=0;j<qh;j++) prepare(job,j);
                    for(int j=0;j<ny;j++) search(job,j);
                    job.cut=is_cut(job);
                    if(!job.cut) for(int j=0;j<ny;j++) refine(job,j);
                    for(int k=0;k<count;k++) {
                        job.phase=count==1?2:k+1;
                        job.dest=returned.data()+k*bytes;
                        for(int j=0;j<H/8;j++) paint(job,j);
                    }
                }
                if(inspect || image!=returned){
                    // Buffer identity and ownership are hard requirements.
                    // Report numerical differences without gating the DSP.
                    for(int k=0;k<count;k++){
                        int bad=0,peak=0,large=0,sum=0,alpha=0,first=-1;
                        for(int l=0;l<bytes;l+=4){
                            int p=0;
                            for(int c=0;c<3;c++){
                                int z=k*bytes+l+c;
                                int e=diff(image[z],returned[z]);
                                sum+=e;
                                p=std::max(p,e);
                            }
                            if(p && first<0)first=l/4;
                            alpha+=image[k*bytes+l+3]!=returned[k*bytes+l+3];
                            peak=std::max(peak,p);bad+=p>0;large+=p>=32;
                        }
                        mismatch+=bad || alpha;
                        fprintf(stderr,"compare_pixels %d %d %d %d %d %d %d %d\n",
                                i,k,bad,large,peak,sum,alpha,first);
                    }
                }
                check(job.cut==bool(u.t[10]),"scalar vs DSP cut");
                observer.record(job,planned);
            }
            for(int k=0;k<count;k++){
                const auto* target=a+offset(k)*bytes;
                const auto* g=control.data()+k*bytes;
                const auto* d=image.data()+k*bytes;
                int t=requested?offset(k):count==1?2:k+1;
                observer.measure(i,k,t,target,g,d);
                auto region=[&](const char* name,int x0,int y0,int w,int h) {
                    observer.capture(name,x0,y0,w,h,g,d);
                    int eg=0,ed=0,em=0,en=0,lg=0,ld=0;
                    for(int y=y0;y<y0+h;y++) for(int x=x0;x<x0+w;x++) {
                        int l=0,m=0;
                        for(int c=0;c<3;c++){
                            int j=(y*W+x)*4+c;
                            int z=target[j];
                            int gm=diff(g[j],z),dm=diff(d[j],z);
                            eg+=gm; ed+=dm;
                            em+=diff((a[j]*(factor-offset(k))+b[j]*offset(k)+factor/2)/factor,z);
                            en+=diff(2*offset(k)<=factor?a[j]:b[j],z);
                            l|=gm>=32; m|=dm>=32;
                        }
                        lg+=l;ld+=m;
                    }
                    metrics<<i<<','<<t<<','<<name<<','<<3*w*h<<','<<eg<<','<<ed<<','<<em<<','<<en<<','
                           <<lg<<','<<ld<<','<<u.t[10]<<'\n';
                };
                region("whole",0,0,W,H);
                region("gauge",1014*H/720,493*H/720,224*H/720,206*H/720);
                region("menu",784*H/720,240*H/720,480*H/720,224*H/720);
                region("world",16*H/720,240*H/720,480*H/720,224*H/720);
            }
        }
        observer.finish();
        metrics.close();
        check(metrics.good(),"scores");
        check(equal,"native vs linear GPU");
        if(remote.planes && verify){
            // Cross-check the steady state independently of cold-start
            // parity, now that both surface searches have history.
            reset();
            for(int i=0;i<steps;i++){
                Record a{},b{};
                pair(i,1,mode,a);capture(1,image,i);
                pair(i,0,mode,b);capture(0,control,i);
                check(control==image,"warm linear vs native");
            }
            fprintf(stderr,"linear parity cold=%d warm=%d\n",steps*count,steps*count);
        }
        fprintf(stderr,"quality mode=%d compared=%d scalar=%d unequal=%d\n",mode,steps*count,verify*count,mismatch);
    }
};
int number(const char* s,int lo,int hi){
    char* end=nullptr;
    int v=strtol(s,&end,10);
    check(!*end && *s && lo<=v && v<=hi,"range");
    return v;
}
}
int main(int argc,char** argv) {
    try {
        if(argc==4 && std::string(argv[1])=="load"){
            Remote idle;
            Harness h(idle,argv[2],2,0);
            h.compete(number(argv[3],1,30));
            return 0;
        }
        check(argc==10,"resident clip factor mode rounds rate workers corner verify folder");
        int factor=number(argv[2],2,4), mode=number(argv[3],H==720?1:10,latest_mode), rounds=number(argv[4],0,24);
        int hz=number(argv[5],0,120), workers=number(argv[6],1,4),corner=number(argv[7],1,3);
        check(factor!=3 || (mode>=10 && (getenv("RESIDENT_PLANES") || !getenv("RESIDENT_COMPARE"))),
              "x3 requires adaptive motion on all resident paths");
        uint32_t word=0;
        if(const char* s=getenv("RESIDENT_SCHEDULE")){
            check(mode>=52 && getenv("RESIDENT_PLANES") && !getenv("RESIDENT_WINDOW") &&
                  !getenv("RESIDENT_PRESENT") && !getenv("RESIDENT_CROP") && !getenv("RESIDENT_FRAME") &&
                  !getenv("RESIDENT_COMPARE"),
                  "timed replay requires linear planes without presenter, crop, capture or second DSP reference");
            for(int i=0;i<factor;i++){
                char* end=nullptr;
                long v=strtol(s,&end,10);
                check(end!=s && v>=1 && v<=32 && *end==(i+1==factor?'\0':','),"expected span,step,...");
                word|=uint32_t(v)<<(8*i);
                s=end+1;
            }
            check(Schedule::valid(word,factor-1),"invalid schedule");
        }
        int verify=number(argv[8],0,32/(word?int(word&255):factor));
        check((!getenv("RESIDENT_CROP") && !getenv("RESIDENT_DETAIL") && !getenv("RESIDENT_FRAME")) || !rounds || verify,
              "diagnostics require a quality pass");
#ifdef RESIDENT_SURFACE
        if(getenv("RESIDENT_GPU_CONTROL")){
            check(getenv("RESIDENT_WINDOW") && !verify,"GPU control only for private window");
            zr::present::surface::session(0,nullptr,argv[1],factor,mode,rounds,hz);
            fprintf(stderr,"resident done factor=%d mode=%d rounds=%d hz=%d workers=%d corner=%d\n",
                    factor,mode,rounds,hz,workers,corner);
            return 0;
        }
#endif
        check(!getenv("RESIDENT_PLANES") || mode>=10,"linear slots require adaptive motion");
        Remote dsp;
        dsp.open(workers,corner);
        if(auto* option=getenv("RESIDENT_VTCM")){
            int flags=number(option,1,18);
            bool bands=flags==8 || flags==10 || flags==16 || flags==18;
            check((flags<8 || (bands && mode>=24)) && (H==720 || !(flags&1)),
                  "VTCM needs full-frame space or adaptive bands");
            ok(resident_cache(dsp.h,flags),"acquire VTCM");
            fprintf(stderr,"local memory flags=%d\n",flags);
        }
#ifdef RESIDENT_PRESENTER
#ifdef RESIDENT_SURFACE
        if(getenv("RESIDENT_WINDOW")){
            check(dsp.planes && !verify,"private window requires registered planes");
            zr::present::surface::session(dsp.h,dsp.planes.get(),argv[1],factor,mode,rounds,hz);
        }else
#endif
        if(const char* f=getenv("RESIDENT_PRESENT")){
            int bits=number(f,8,10);
            check(bits!=9 && dsp.planes && !hz,"need 8 or 10 bits on unpaced linear path");
            const char* wait=getenv("RESIDENT_POLL_US");
            zr::present::replay(dsp.h,*dsp.planes,argv[1],bits==10?zr::present::packed:Gpu::format,
                                factor,mode,rounds,verify,wait?number(wait,0,10000):50);
        }else
#endif
        {
            Harness h(dsp,argv[1],factor,hz,word);
            if(!rounds || verify) h.quality(mode,verify,argv[9]);
            if(rounds){
                for(int k=0;k<3;k++) h.sweep(k,mode,-1,k);
                fprintf(stderr,"ready\n");
                const int paths=hz && getenv("RESIDENT_IDLE")?4:3;
                for(int n=0;n<rounds;n++) for(int l=0;l<2*paths;l++)
                    h.sweep(((l<paths?l:2*paths-1-l)+n)%paths,mode,n,l);
            }
        }
        if(getenv("RESIDENT_VTCM")){
            int z[3];
            ok(resident_stats(dsp.h,z,3),"stats");
            fprintf(stderr,"local calls=%d reloads=%d losses=%d\n",z[0],z[1],z[2]);
        }
        ok(dsp.close(),"release");
        fprintf(stderr,"resident done factor=%d mode=%d rounds=%d hz=%d workers=%d corner=%d\n",
            factor,mode,rounds,hz,workers,corner);
    }catch(const std::exception& e){
        fprintf(stderr,"failed: %s\n",e.what());return 1;
    }
}
