// Shared by the camera regression and the opt-in oblique survey.
#pragma once
#include "pipeline.h"
#include <cmath>
#include <vector>
namespace zr::adaptive::fixture {
using Bytes=std::vector<uint8_t>;
inline uint32_t hash(int x,int y){
    uint32_t v=unsigned(x)*2137u+unsigned(y)*27449u;
    v=(v^(v>>16))*0x7feb352du;
    v=(v^(v>>15))*0x846ca68bu;
    return v^(v>>16);
}

constexpr int label_x=W/2-160,label_y=H/8/8*8;
inline void put(Bytes& a,int x,int y,unsigned color){
    uint8_t* p=a.data()+pitch*y+x*4;
    for(int i=0;i<3;i++,color>>=8)p[i]=uint8_t(color);
    p[3]=255;
}
inline void diagonal(Bytes& a,float angle,float f){
    const float c=std::cos(angle),s=std::sin(angle);
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        float u=x+.5f-W/2,v=y+.5f-H/2;
        float m=.8f*u+.6f*v,n=.8f*v-.6f*u;
        float k=1/(c-m/f*s),along=(m*c+f*s)*k;
        float px=.8f*along-.6f*n*k,py=.6f*along+.8f*n*k;
        put(a,x,y,hash(int(std::floor(px/19)),int(std::floor(py/21))));
    }
}
inline void meter(Bytes& a){
    for(int y=label_y;y<label_y+80;y++)for(int x=label_x;x<label_x+320;x++){
        int l=((x/8)^(y/8))%2?251:8;
        auto d=a.data()+pitch*y+4*x;
        for(int c=0;c<3;c++)d[c]=uint8_t((3*l+d[c]+2)/4);
    }
}
inline long long score(const Bytes& got,const Bytes& truth,int offset,bool label){
    long long error=0;
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        if(label && !(x>=label_x && x<label_x+320 && y>=label_y && y<label_y+80))continue;
        int k=pitch*y+4*x;
        for(int c=0;c<3;c++)error+=diff(got[k+c+offset],truth[k+c]);
    }
    return error;
}
}
