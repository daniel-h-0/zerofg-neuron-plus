// Untimed diagnostics. Compare spatial changes in the signed error,
// so a faithfully reproduced edge is free even on a tile boundary.
#pragma once
#include "pipeline.h"
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace zr::diagnostic {
struct Detail {
    uint64_t squared=0;
    uint64_t edge=0,near=0,temporal=0;
    uint64_t offset_edge=0,offset_near=0;
    int offset_n=0;
    int edge_n=0,temporal_n=0;
    int severe=0,peak=0;
    int dense=0,worst_block=0;
    void measure(const uint8_t* pixels,const uint8_t* target,int16_t* prior=nullptr,bool previous=false){
        // Count heavily damaged whole cells. Incomplete bottom rows still
        // contribute to all pixel metrics, but have a smaller denominator.
        int large[nx]{};
        for(int y=0;y<H;++y)for(int x=0;x<W;++x){
            int at=y*pitch+4*x,worst=0;
            for(int c=0;c<3;++c){
                auto err=[&](int i){return int(pixels[i])-int(target[i]);};
                int i=at+c;
                int d=err(i);
                worst=adaptive::high(worst,diff(d,0));
                squared+=d*d;
                if(prior){
                    if(previous){
                        temporal+=diff(d,prior[i]);
                        ++temporal_n;
                    }
                    prior[i]=int16_t(d);
                }
                auto boundary=[&](int s,int pos){
                    int left=err(i-s);
                    int cross=diff(d,left),beside=diff(left,err(i-2*s))+diff(d,err(i+s));
                    if(pos%32==0){
                        edge+=cross;
                        near+=beside;
                        ++edge_n;
                    }else{
                        offset_edge+=cross;
                        offset_near+=beside;
                        ++offset_n;
                    }
                };
                if(x && x%16==0 && x+1<W)boundary(4,x);
                if(y && y%16==0 && y+1<H)boundary(pitch,y);
            }
            severe+=worst>=64;
            peak=adaptive::high(peak,worst);
            large[x/32]+=worst>=32;
            if((y&31)==31 && (x&31)==31){
                dense+=large[x/32]>=256;
                worst_block=adaptive::high(worst_block,large[x/32]);
                large[x/32]=0;
            }
        }
    }
};

class Observer {
    std::ofstream details,plans,images,corners,frames,fits,camera;
    int phases=0,models=0;
    bool sequence=false,projected=false;
    int selected=-1,written=0,expected=0;
    adaptive::Sheets fit{};
    std::vector<int16_t> previous;
    std::string region;
public:
    std::unique_ptr<adaptive::Plans> trace;
    std::string root_path;
    Observer(const std::string& root,int count,bool complete) {
        if(const char* slot=getenv("RESIDENT_FRAME")){
            sequence=std::string(slot)=="all";
            if(!complete || count<1 || count>outputs)
                throw std::runtime_error("capture requires full adaptive verification");
            phases=count;
            if(sequence){
                expected=count*(32/(count+1));
                frames.open(root+"/sequence.rgba",std::ios::binary);
            }else{
                char* end=nullptr;
                long value=strtol(slot,&end,10);
                if(!*slot || *end || value<0 || value>=32/(count+1))
                    throw std::runtime_error("capture requires a valid pair or all");
                selected=int(value);
                expected=count;
                frames.open(root+"/selected.rgba",std::ios::binary);
            }
            root_path=root;
            fits.open(root+"/models.csv");
            if(!frames || !fits)throw std::runtime_error("frame capture");
            fits<<"slot,separated,front_x,front_y,back_x,back_y,cut\n";
        }
        if(const char* name=getenv("RESIDENT_CROP")){
            region=name;
            root_path=root;
            if(!complete || (region!="gauge" && region!="menu" && region!="world"))
                throw std::runtime_error("capture requires a known region and full adaptive verification");
            plans.open(root+"/tiles.csv");
            trace=std::make_unique<adaptive::Plans>();
            images.open(root+"/crop.rgba",std::ios::binary);
            if(!plans || !images)throw std::runtime_error("capture files");
            plans<<"slot,x,y,raw_x,raw_y,cost,dx,dy,alt_x,alt_y,dual,visibility,cut\n";
        }
        if(!region.empty() || phases || getenv("RESIDENT_DETAIL")){
            details.open(root+"/detail.csv");
            if(!details)throw std::runtime_error("detail file");
            details<<"slot,phase,path,squared,severe,peak,edge,near,edge_n,temporal,temporal_n,"
                     "offset_edge,offset_near,offset_n,dense,worst_block\n";
            previous.resize(2*count*bytes);
        }
    }
    // These motions come from the independent scalar verification, not
    // an extra readback or a second copy in the timed DSP route.
    void model(const adaptive::Work& w){
        fit=w.sheets;
        projected=w.projected;
        if(sequence){
            if(w.job.src!=models || models*phases!=written || written>=expected)
                throw std::runtime_error("capture model order");
            ++models;
        }
        if(w.job.mode>=50 && (fits.is_open() || !region.empty())){
            if(!camera.is_open()){
                camera.open(root_path+"/camera.csv");
                if(!camera)throw std::runtime_error("camera trace");
                camera.precision(9);
                camera<<"slot,valid,guide,continuity,projected,shape,ratio,relative,tx,ty,s,r,qx,qy,bx,by\n";
            }
            const auto& c=w.camera;
            camera<<w.job.src<<','<<c.valid<<','<<c.guide<<','<<c.continuity<<','<<projected
                  <<','<<int(c.model.shape)<<','<<c.ratio<<','<<c.relative;
            for(float v:c.model.p)camera<<','<<v;
            camera<<'\n';
        }
        if(fits.is_open()){
            auto a=fit.active?fit.front:Move{},b=fit.active?fit.back:Move{};
            fits<<w.job.src<<','<<fit.active<<','<<a.x<<','<<a.y<<','
                <<b.x<<','<<b.y<<','<<w.job.cut<<'\n';
        }
    }
    void record(const Job& j,bool planned){
        if(region.empty())return;
        if(adaptive::staggered(j.mode)){
            if(!corners.is_open()){
                corners.open(root_path+"/corners.csv");
                if(!corners)throw std::runtime_error("corner trace");
                corners<<"slot,x,y,dx,dy,enabled\n";
            }
            for(int y=0;y<=ny;y++)for(int x=0;x<=nx;x++){
                Move v=planned?trace->middle.corner[y][x]:Move{};
                corners<<j.src<<','<<x<<','<<y<<','<<v.x<<','<<v.y<<','<<planned<<'\n';
            }
        }
        for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
            // A full projection has no per-tile plan. The matching
            // camera.csv row describes the source of the motion.
            Move v=j.cut || projected?Move{}:j.s->fine[y][x];
            adaptive::Plan p=planned?trace->p[y][x]:
                j.cut || projected?adaptive::Plan{}:adaptive::choose(j.s->fine,x,y,j.mode);
            if(fit.active && !j.cut)p={fit.front,fit.back,true,true,false};
            plans<<j.src<<','<<x<<','<<y<<','<<v.x<<','<<v.y<<','<<v.cost<<','
                 <<p.main.x<<','<<p.main.y<<','<<p.second.x<<','<<p.second.y<<','
                 <<p.dual<<','<<(j.mode>=17 && p.layers)<<','<<j.cut<<'\n';
        }
    }
    void measure(int slot,int k,int t,const uint8_t* target,const uint8_t* gpu,const uint8_t* dsp){
        if(sequence || slot==selected){
            // Pair-major, timestamp-major, Turnip then resident RGBA8.
            if(written>=expected || k!=written%phases ||
               (sequence && (slot!=written/phases || models!=slot+1)))
                throw std::runtime_error("capture phase order");
            for(auto frame:{gpu,dsp})
                frames.write(reinterpret_cast<const char*>(frame),bytes);
            ++written;
        }
        if(previous.empty())return;
        for(int path=0;path<2;path++){
            Detail d;
            d.measure(path?dsp:gpu,target,previous.data()+(2*k+path)*bytes,slot!=0);
            details<<slot<<','<<t<<','<<(path?"resident":"turnip")<<','<<d.squared<<','
                   <<d.severe<<','<<d.peak<<','<<d.edge<<','<<d.near<<','<<d.edge_n<<','
                   <<d.temporal<<','<<d.temporal_n<<','<<d.offset_edge<<','<<d.offset_near<<','
                   <<d.offset_n<<','<<d.dense<<','<<d.worst_block<<'\n';
        }
    }
    void capture(const char* name,int x,int y,int w,int h,const uint8_t* gpu,const uint8_t* dsp){
        if(region!=name)return;
        for(auto frame:{gpu,dsp})for(int row=y;row<y+h;row++)
            images.write(reinterpret_cast<const char*>(frame+row*pitch+x*4),w*4);
    }
    void finish(){
        if(written!=expected)throw std::runtime_error("incomplete capture");
        for(auto file:{&details,&plans,&images,&corners,&frames,&fits,&camera})if(file->is_open()){
            file->close();
            if(!*file)throw std::runtime_error("writing diagnostics");
        }
    }
};
} // namespace zr::diagnostic
