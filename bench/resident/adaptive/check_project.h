// Exercise repeated colors, independent camera and scrolling behavior,
// and the last partial row of the overlay on scalar and vector builds.
#pragma once
#include "pipeline.h"

namespace zr::adaptive::fixture {
inline bool check_pins(State& s,uint8_t* data){
    auto a=data,b=data+bytes,out=data+2*bytes;
    constexpr int x=64;
    using O=Project::Offset;
    for(int y=0;y<3;y++){
        memset(a+pitch*y,100,pitch);
        memset(b+pitch*y,107+y,pitch);
        for(int i=0;i<32;i++){
            int pos=y*pitch+(x+i)*4;
            memset(a+pos,32,4);
            memset(b+pos,(i&7)<=4?32:80,4);
        }
    }
    Job j{&s,a,b,out,0,60,2,false};
    for(int pass=0;pass<3;pass++)for(int left=0;left>=-32;left-=16){
        j.mode=pass==2?59:60;
        for(int y=0;y<2;y++){
            auto test=[&](){
                for(int i=0;i<32;i++){
                    bool both=left+i>=0,same=(i&7)<=4;
                    // An isolated match needs a difference of at least
                    // eight between the two projected pixels.
                    bool held=pass?same && both:((i&3)==0 || (same && both && y==1));
                    int want=held?32:both?104:107+y;
                    for(int c=0;c<4;c++)
                        if(out[y*pitch+(x+i)*4+c]!=want)return false;
                }
                return true;
            };
            memset(out+y*pitch,0,pitch);
            O l(left,0,0),r(128,0,0);
            Project::write(j,x,y,y+1,0,phase(1,0),l,r,0,32,pass==1);
            if(!test())return false;
#ifdef __hexagon__
            if(pass!=1 && left==0){
                memset(out+y*pitch,0,pitch);
                Project::paired(j,x,y,y+1,0,phase(1,0),l,r,l,r);
                if(!test())return false;
            }
#endif
        }
    }
    return true;
}

inline bool check_overlay(State& s,fixed::Overlay& mask){
    constexpr int n=fixed::Overlay::contrast;
    for(int change=n-1;change<=n;change++){
        for(int y=0;y<qh;y++)for(int k=0;k<2;k++){
            auto p=s.g[k].y[y]+edge;
            for(int x=0;x<qw;x++)p[x]=uint8_t(16+80*((x^y)&1)+k*change);
            memset(p-edge,p[0],edge);
            memset(p+qw,p[qw-1],stride-edge-qw);
        }
        for(int i=ny*fixed::Overlay::groups;i-->0;)mask.fill(s,i,6);
        if(mask.empty(4)!=(change==n))return false;
        // At the bottom right only nine valid sites have both neighbors.
        // Their 18 gradients fall just short of the threshold.
        for(int y=0;y<qh;y++)for(int x=0;x<qw;x++){
            bool corner=(y==qh-1 && x==qw-1);
            if(mask.includes(4*x+3,4*y+3)!=(change<n && !corner))return false;
        }
        for(auto& part:mask.part[ny-1])
            for(int i=0;i<fixed::Overlay::width*2;i++){
                constexpr int used=qh-(ny-1)*8;
                static_assert(used==4 || used==6);
                if(part.value[i]>>(used*4))return false;
            }
    }
    return true;
}
} // namespace zr::adaptive::fixture
