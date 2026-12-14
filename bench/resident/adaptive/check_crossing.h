// Host-only example shared by the scalar regression and pair viewer.
#pragma once
#include "../engine.h"

namespace zr::crossing {
constexpr int left=(nx/2)*32,top=(ny/2)*32;
inline uint32_t texture(int x,int y){
    uint32_t v=uint32_t(x)*0x37620441u+uint32_t(y)*0x45303191u;
    v^=v>>16;
    v*=0x85ebca6bu;
    v^=v>>13;
    return 0xff000000u|(v&0x00fefefeu);
}

// Two layers pan left 24 and 12 pixels while a 40-pixel square falls
// by 48. Every sample lies on an integer coordinate at x2, x3 and x4.
// The optional origin translates all three surfaces together.
inline void draw(uint8_t* rgba,int k,int factor,int ox=0,int oy=0){
    for(int y=oy;y<H+oy;y++)for(int x=ox;x<W+ox;x++){
        int u=x+64-12+24*k/factor;
        bool front=y>top+((u/64)%3-1)*16 || y<top-92;
        int pos=front?u:x+64-6+12*k/factor;
        uint32_t color=0xff555555u+((texture(pos/7,y/7)>>2)&0x003f3f3fu);
        int dx=x-left-26,dy=y-top-16+24-48*k/factor;
        if(dx>=-20 && dx<20 && dy>=-20 && dy<20)
            color=texture((dx+100)>>3,(dy+100)>>3);
        for(int c=0;c<4;c++)*rgba++=uint8_t(color>>(8*c));
    }
}

struct Score{int changed=0,severe=0;};
inline Score score(const uint8_t* truth,const uint8_t* result){
    Score s;
    for(int y=top;y<top+32;y++)for(int x=left;x<left+32;x++){
        int peak=0;
        for(int c=0;c<3;c++){
            int at=y*pitch+4*x+c;
            int d=int(result[at])-truth[at];
            if(d<0)d=-d;
            if(d>peak)peak=d;
        }
        s.changed+=peak!=0;
        s.severe+=peak>=64;
    }
    return s;
}
} // namespace zr::crossing
