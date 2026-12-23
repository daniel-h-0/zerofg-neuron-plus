// Host-only ablation. No motion labels, previous generated picture or HUD mask.
#pragma once
#include <cstdint>
#include <cstdlib>

namespace joined {
inline int delta(const uint8_t* a,const uint8_t* b){
    return std::abs(a[0]-b[0])+std::abs(a[1]-b[1])+std::abs(a[2]-b[2]);
}

// Preserve contrast only if both sides of an edge repeat at screen coordinates.
// A matching flat background alone is insufficient (a wire may cross it).
inline void anchor(const uint8_t* a,const uint8_t* b,uint8_t* m,int w,int h){
    const int pitch=4*w;
    for(int y=1;y<h-1;y++)for(int i=y*pitch+4;i<(y+1)*pitch-4;i+=4){
        if(delta(a+i,b+i)>32 || delta(a+i,m+i)<24 || delta(b+i,m+i)<24)continue;
        auto witness=[&](int j){
            return delta(a+j,b+j)<=48 && delta(a+i,a+j)>=96 && delta(b+i,b+j)>=96;
        };
        if(witness(i-4)||witness(i+4)||witness(i-pitch)||witness(i+pitch))
            for(int c=i;c<i+3;c++)m[c]=uint8_t((a[c]+b[c]+1)/2);
    }
}
} // namespace joined
