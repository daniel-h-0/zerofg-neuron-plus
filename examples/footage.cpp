// Read RGBA8 from stdin. The estimator sees only the endpoints of each
// pair. The scoring pass receives the intermediate frames after rendering.
// No camera parameters, depth or segmentation are used here.
#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
#include "../bench/resident/adaptive/pipeline.h"

namespace {
using namespace zr;
using namespace zr::adaptive;
constexpr int halo=4, span=24;
int number(const char* p){
    int n=0;
    const char* end=p+std::strlen(p);
    auto parsed=std::from_chars(p,end,n);
    return parsed.ec==std::errc{} && parsed.ptr==end?n:-1;
}
// Receive just the spaced real frames. Return only the generated
// frames, in timestamp order, to a separate perceptual scorer.
int generate(int gap,int mode,const char* durations=nullptr,bool interleave=false){
    CameraSequence sequence{};
    std::ifstream times;
    if(durations){
        if(mode<Schedule::clock_mode)return 2;
        times.open(durations);
        if(!times)return 3;
        std::fprintf(stderr,"pair,elapsed_ns,projected,cut,accelerated\n");
    }
    if(gap<2 || gap>halo || mode<43 || mode>latest_mode)return 2;
    auto s=std::make_unique<State>();
    auto grids=std::make_unique<Eighth[]>(2);
    auto plans=std::make_unique<Plans>();
    std::vector<uint8_t> a(bytes),b(bytes),out((gap-1)*bytes);
    if(std::fread(a.data(),1,bytes,stdin)!=bytes)return 3;
    int pair=0;
    for(;;){
        size_t n=std::fread(b.data(),1,bytes,stdin);
        if(!n && std::feof(stdin) && !std::ferror(stdin))break;
        if(n!=bytes)return 3;
        if(pair>=INT_MAX-1)return 3;
        unsigned elapsed=0;
        if(durations){
            std::string value;
            if(!(times>>value))return 3;
            auto end=value.data()+value.size();
            auto parsed=std::from_chars(value.data(),end,elapsed);
            if(parsed.ec!=std::errc{} || parsed.ptr!=end || !elapsed)return 3;
        }
        Job j{s.get(),a.data(),b.data(),out.data(),durations?pair:0,mode,2,false};
        Work work{j,grids.get(),gap-1,false,plans.get()};
        work.run(durations?&sequence:nullptr,elapsed);
        if(durations)std::fprintf(stderr,"%d,%u,%d,%d,%d\n",pair,elapsed,
            int(work.projected),int(work.job.cut),int(work.acceleration.active));
        if(interleave && std::fwrite(a.data(),1,bytes,stdout)!=bytes)return 4;
        if(std::fwrite(out.data(),1,out.size(),stdout)!=out.size())return 4;
        if(interleave && std::fflush(stdout))return 4;
        a.swap(b);
        ++pair;
    }
    if(durations){
        std::string extra;
        if((times>>extra) || !times.eof() || times.bad())return 3;
    }
    // Keep the original duration at the multiplied frame rate. The last
    // real picture has no later endpoint, so hold it for one input period.
    if(interleave){
        for(int k=0;k<gap;k++)if(std::fwrite(a.data(),1,bytes,stdout)!=bytes)return 4;
        return std::fflush(stdout)?4:0;
    }
    return !pair?5:std::fflush(stdout)?4:0;
}
struct PairWork {int frame,gap;};
struct Numbers {
    long long absolute=0,squared=0,edge=0,center=0;
    int large=0,different=0;
    void compare(const uint8_t* v,const uint8_t* ref,const uint8_t* base,
                 bool local,const fixed::Overlay* overlay,const Work* blend){
        for(int y=0;y<H;y++)for(int x=0;x<W;x++){
            int i=(y*W+x)*4,d=0,peak=0,changed=0;
            for(int c=0;c<3;c++){
                int e=std::abs(int(v[i+c])-ref[i+c]);
                d+=e;squared+=e*e;
                peak=std::max(peak,e);
                changed|=v[i+c]^base[i+c];
            }
            absolute+=d;
            if(x<W/8||x>=7*W/8)edge+=d;
            if(x>=3*W/8 && x<5*W/8)center+=d;
            large+=peak>=64;
            different+=changed!=0;
            if(blend && changed){
                const auto& w=*blend;
                bool local=w.moving() && !w.job.cut && !w.camera.valid && !w.line.valid;
                if(!local || w.plans->p[y/32][x/32].layers || w.plans->p[y/32][x/32].bracket){
                    std::fprintf(stderr,"65/66 change outside local grid at %d,%d\n",x,y);
                    std::abort();
                }
            }
            // With no global fit in either mode, the only new source
            // of changed pixels in 63 is the fixed display mask. The
            // extended halo is reserved for a full camera projection.
            if(local && changed && !(overlay && overlay->includes(x,y))){
                std::fprintf(stderr,"local 62/63 difference outside HUD at %d,%d\n",x,y);
                std::abort();
            }
        }
    }
};
struct Renderer {
    std::unique_ptr<State> s=std::make_unique<State>();
    std::unique_ptr<Eighth[]> levels=std::make_unique<Eighth[]>(2);
    std::unique_ptr<Plans> plans=std::make_unique<Plans>();
    std::vector<uint8_t> out,base;
    Renderer():out(3*bytes),base(3*bytes){}
    std::string emit(const uint8_t* first,PairWork p,const std::vector<int>& modes,bool scan){
        std::string result;
        bool analyze=scan,base_valid=false;
        for(int mode:modes){
            Job j{s.get(),first,first+p.gap*bytes,out.data(),0,mode,2,false};
            Work w{j,levels.get(),std::max(1,p.gap-1),false,plans.get()};
            if(analyze){
                for(int i=0;i<eh;i++)w.prepare_row(i);
                w.prepared();
                if(w.kind==Pair::Maybe)for(int i=0;i<eh;i++)w.compare(i);
                w.checked();
                if(w.moving())for(int i=0;i<ny;i++)w.search_row(i);
                w.searched();
                w.separate_serial();
            }else w.run();
            if(mode==modes[0])base_valid=w.camera.valid;
            bool local=modes[0]==62 && mode==63 && !base_valid && !w.camera.valid;
            int count=analyze?1:p.gap-1;
            for(int i=0;i<count;i++){
                Numbers z;
                if(!analyze){
                    auto v=j.output(i);
                    auto r=base.data()+i*bytes;
                    if(mode==modes[0])std::memcpy(r,v,bytes);
                    z.compare(v,first+(i+1)*bytes,r,local,w.overlay,modes[0]==65 && mode==66?&w:nullptr);
                    if(modes[0]>=69 && mode==71 && z.different && p.gap!=2){
                        std::fprintf(stderr,"unexpected mode 71 change in a multi-output pair at %d\n",p.frame);
                        std::abort();
                    }
                    if(modes[0]==69 && mode==70 && z.different &&
                       (p.gap!=2 || !w.moving() || w.job.cut || w.camera.translation || w.line.valid)){
                        std::fprintf(stderr,"69/70 change outside single local midpoint at %d\n",p.frame);
                        std::abort();
                    }
                }
                char line[768];
                auto& cam=w.camera;
                auto h=cam.model.p;
                int n=std::snprintf(line,sizeof(line),
                    "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%lld,%lld,%lld,%lld,%d,%d,%d,%d,%d,%d,%d\n",
                    p.frame,p.gap,analyze?0:i+1,mode,analyze?-1:int(j.cut),int(w.sheets.active),int(w.line.valid),
                    int(cam.valid),int(cam.guide),int(w.projected),int(cam.model.shape),cam.ratio,cam.relative,cam.model.radius,
                    h[0],h[1],h[2],h[3],h[4],h[5],h[6],h[7],
                    z.absolute,z.squared,z.edge,z.center,z.large,z.different,int(w.scroll.active),w.scroll.dx,w.scroll.dy,
                    int(w.sheets.solid),int(cam.translation));
                if(n<=0 || n>=int(sizeof(line)))std::abort();
                result.append(line,size_t(n));
            }
        }
        return result;
    }
};
}
int main(int argc,char**argv){
#ifdef _WIN32
    _setmode(_fileno(stdin),_O_BINARY);
    _setmode(_fileno(stdout),_O_BINARY);
#endif
    if((argc==4 || argc==5) && std::string(argv[1])=="--stream")
        return generate(number(argv[2]),number(argv[3]),argc==5?argv[4]:nullptr,true);
    if(argc==4 && std::string(argv[1])=="generate")return generate(number(argv[2]),number(argv[3]));
    if(argc==5 && std::string(argv[1])=="clocked")
        return generate(number(argv[2]),number(argv[3]),argv[4]);
    if(argc<6){
        std::fprintf(stderr,"usage: footage scan|score workers hop gaps mode... < clip.rgba > metrics.csv\n"
                            "       footage --stream factor mode [durations.txt] < real.rgba > all.rgba\n"
                            "       footage generate gap mode < endpoints.rgba > generated.rgba\n"
                            "       footage clocked gap mode durations.txt < endpoints.rgba > generated.rgba\n");
        return 2;
    }
    bool scan=std::string(argv[1])=="scan";
    int workers=number(argv[2]),hop=number(argv[3]);
    if((!scan && std::string(argv[1])!="score")||workers<1||workers>16||hop<=0||hop>1000)return 2;
    std::string gaps=argv[4];
    if(gaps.empty()||gaps.find_first_not_of(scan?"1234":"234")!=std::string::npos ||
       !std::is_sorted(gaps.begin(),gaps.end()) ||
       std::adjacent_find(gaps.begin(),gaps.end())!=gaps.end())return 2;
    std::vector<int> modes;
    for(int i=5;i<argc;i++){
        int mode=number(argv[i]);
        if(mode<43||mode>latest_mode||std::find(modes.begin(),modes.end(),mode)!=modes.end())return 2;
        modes.push_back(mode);
    }
    std::vector<Renderer> cpu(workers);
    std::vector<uint8_t> frames((span+halo)*bytes);
    if(std::puts("frame,gap,phase,mode,cut,sheets,stripes,valid,guide,projected,shape,ratio,relative,radius,tx,ty,scale,roll,qx,qy,bx,by,abs,sq,edge,center,large,changed,scroll,scroll_x,scroll_y,coats,translation")<0)return 4;
    int got=0,head=0;
    long long pairs=0;
    auto start=std::chrono::steady_clock::now();
    while(true){
        if(head>INT_MAX-span-halo)return 2;
        while(got<span+halo){
            auto count=std::fread(frames.data()+got*bytes,1,bytes,stdin);
            if(!count && std::feof(stdin) && !std::ferror(stdin))break;
            if(count!=bytes){std::fprintf(stderr,"partial frame %d\n",head+got);return 3;}
            got++;
        }
        std::vector<PairWork> jobs;
        for(int i=0;i<std::min(got,span);i++)for(int gap=1;gap<=halo;gap++)
            if(i+gap<got && (head+i)%(gap*hop)==0 && gaps.find(char('0'+gap))!=std::string::npos)
                jobs.push_back({head+i,gap});
        std::atomic_int next(0);
        std::vector<std::string> rows(jobs.size());
        auto process=[&](int worker){
            for(int k=next++;k<int(jobs.size());k=next++){
                auto p=jobs[k];
                rows[k]=cpu[worker].emit(frames.data()+(p.frame-head)*bytes,p,modes,scan);
            }
        };
        std::vector<std::thread> threads;
        for(int i=1;i<std::min(int(jobs.size()),workers);i++)threads.emplace_back(process,i);
        process(0);
        for(auto& t:threads)t.join();
        for(auto& r:rows)if(std::fwrite(r.data(),1,r.size(),stdout)!=r.size())return 4;
        if(std::fflush(stdout))return 4;
        pairs+=int(jobs.size());
        if(got<span+halo)break;
        std::memmove(frames.data(),frames.data()+span*bytes,halo*bytes);
        head+=span;got=halo;
    }
    auto dt=std::chrono::duration<double>(std::chrono::steady_clock::now()-start);
    std::fprintf(stderr,"%d frames, %lld pairs, %.2f s\n",head+got,pairs,dt.count());
    return pairs?0:5;
}
