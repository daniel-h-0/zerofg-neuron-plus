// Host-only isolation of the three foreground consumers. Reproduce each
// renderer's normal output byte for byte before trusting any ablation.
#pragma once
#include <memory>
namespace {
// Old trees always expose their active foreground to projection.
template<class T>
auto projection_mask(const T& w,int)->decltype(w.projection_mask()){return w.projection_mask();}
inline const Foreground* projection_mask(const Work& w,...){return w.fg;}

// Keep comparisons buildable against snapshots before the exposure
// check or camera recheck existed.
template<class T>
auto exposure(const T& f,int)->decltype(f.reveals()){return f.reveals();}
inline bool exposure(const Foreground&,...){return false;}

template<class T>
auto expose(const T& p,const Work& w,int k,int)->decltype(p.expose(w.job,w.count,k,*w.fg)){
    p.expose(w.job,w.count,k,*w.fg);
}
inline void expose(const Project&,const Work&,int,...){}

template<class T>
auto rejected(const T& w,int)->decltype(w.rejected){return w.rejected;}
inline const Foreground* rejected(const Work&,...){return nullptr;}

template<class T>
auto ordinary(T w,const uint8_t* original,uint8_t* output,int)->decltype(w.rejected,bool()){
    w.job.dest=output;
    for(int k=0;k<draw_tasks;k++)w.render(k);
    if(std::memcmp(output,original,bytes*w.count))return false;
    w.rejected=nullptr;
    for(int k=0;k<draw_tasks;k++)w.render(k);
    return true;
}
inline bool ordinary(Work,const uint8_t*,uint8_t*,...){return false;}

inline bool consumers(Work& w,const uint8_t* original,uint8_t** variants){
    auto& j=w.job;
    if(j.mode!=70 || j.cut || !w.fg || w.line.valid || w.scroll.active || w.sheets.active ||
       !(w.projected || w.needs_plans()) || !w.camera.valid || !w.camera.guide ||
       w.camera.translation)return false;
    const auto* mask=projection_mask(w,0);
    // The study always uses a complete, uniform schedule and full frames.
    auto draw=[&](uint8_t* out,const Foreground* coverage,const Foreground* paint,bool donors=true){
        j.dest=out;
        Project model{w.camera,w.overlay,nullptr,coverage};
        for(int k=0;k<draw_tasks;k++){
            if(w.projected)model.render(j,nullptr,w.count,k);
            else{
                unsigned changed=model.draw(j,nullptr,w.plans,w.count,k);
                if(w.count==1)stagger<1>(j,*w.plans,k,0,changed,0,false,true);
                if(w.count==2)stagger<2>(j,*w.plans,k,0,changed,0,false);
                if(w.count==3)stagger<3>(j,*w.plans,k,0,changed,0,false);
            }
            if(paint)paint->paint<Project::Offset>(j,nullptr,w.count,k);
            if(donors && w.projected && exposure(*w.fg,0))expose(model,w,k,0);
            if(w.overlay)w.overlay->paint(j,w.count,k,w.projected);
        }
    };
    draw(variants[0],mask,w.fg);
    if(std::memcmp(variants[0],original,bytes*w.count))return false;
    draw(variants[0],mask,nullptr);
    draw(variants[1],nullptr,w.fg,false);
    if(exposure(*w.fg,0))draw(variants[3],mask,w.fg,false);
    auto still=std::make_unique<Foreground>(*w.fg);
    std::memset(still->vx16,0,sizeof(still->vx16));
    std::memset(still->vy16,0,sizeof(still->vy16));
    draw(variants[2],mask,still.get());
    return true;
}
} // namespace
