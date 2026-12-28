#pragma once
#include <cstdint>
namespace witness {
// A flat moving lattice over a second independently translated surface.
// The background changes between endpoints for the edit control alone.
// Variant 0 is centered, 1 has a different period and aperture, and 2
// repeats too often to identify a trajectory. Phase shifts construct
// physically different paths whose two visible endpoints coincide.
inline void lattice(uint8_t* frame,int w,int h,int step,int variant=0,bool edit=false,int phase_shift=0){
    const int left=variant==1?w/8+11:w/4+5;
    const int right=variant==1?w*5/8-3:w*3/4-4;
    for(int y=0;y<h;y++)for(int x=0;x<w;x++){
        int u=x+step*4+phase_shift,v=y+26-step;
        bool slat=((u+(v/26-1)*7+34)%34<14) || v%26<4;
        if(variant==1)slat=((u+(v/31)*11+19)%41<17) || v%31<6;
        if(variant==2)slat=u%8<4;
        uint8_t* out=frame+4*(y*w+x);
        if(slat && x>=left && x<right){
            out[0]=13;out[1]=17;out[2]=32;out[3]=255;
            continue;
        }
        unsigned s=x+138+3*step,t=y+116-2*step;
        auto block=[&](unsigned size){
            uint32_t n=(s/size)*0x5871a73du+(t/size)*0x1e21aef3u+(edit?91576483u:16437u);
            n=(n^(n>>16))*0x7feb352du;
            return (n^(n>>15))*0x846ca68bu;
        };
        unsigned a=block(39),b=block(14),c=block(4),d=block(1);
        for(int channel=0;channel<3;channel++){
            out[channel]=uint8_t(30+(a&63)+(b&63)+(c&31)+(d&15));
            a>>=8;b>>=8;c>>=8;d>>=8;
        }
        out[3]=255;
    }
}
}
