// Host research. No screen coordinates, training labels or history of generated pictures.
#pragma once
#include <cstdint>

namespace stroke {
inline int low(int a,int b){return a<b?a:b;}
inline int high(int a,int b){return a>b?a:b;}

// Prove the same narrow ridge or valley in both real inputs. A single
// matching edge or a repeated flat pixel does not qualify.
inline int shape(const uint8_t* a,const uint8_t* b,int d){
    int lo=low(a[1],b[1]),hi=high(a[1],b[1]);
    int l=a[1-d],r=a[1+d],p=b[1-d],q=b[1+d];
    if(lo-high(high(l,r),high(p,q))>=48)return 1;
    if(low(low(l,r),low(p,q))-hi>=48)return 2;
    return 0;
}
inline bool close(const uint8_t* a,const uint8_t* b){
    for(int c=0;c<3;c++)
        if(high(a[c],b[c])-low(a[c],b[c])>24)return false;
    return true;
}
inline int mark(const uint8_t* a,const uint8_t* b,int pitch){
    if(!close(a,b))return 0;
    return shape(a,b,12)|shape(a,b,3*pitch);
}
inline bool displaced(int sign,int a,int b,int m){
    return ((sign&1) && low(a,b)-m>=32) || ((sign&2) && m-high(a,b)>=32);
}

// One evaluation pass with ablation flags. Never use a generated picture
// for state. A new stream starts with zero state and skips its first pair.
inline void select(const uint8_t* a,const uint8_t* b,const uint8_t* m,
                   uint8_t* history,uint8_t* flags,int w,int h){
    for(int y=4;y<h-4;y++)for(int x=4;x<w-4;x++){
        int i=y*w+x, d=4*i;
        int s=mark(a+d,b+d,w*4), prior=history[i];
        history[i]=uint8_t((prior<<2)|s);
        if(!s || !displaced(s,a[d+1],b[d+1],m[d+1]))continue;
        int match=mark(a+d-4,b+d-4,w*4)|mark(a+d+4,b+d+4,w*4)|
                  mark(a+d-4*w,b+d-4*w,w*4)|mark(a+d+4*w,b+d+4*w,w*4);
        int four=s&prior&(prior>>2);
        flags[i]=uint8_t(1|((prior&s)?2:0)|((match&s)?4:0)|
                         (four?8:0)|((four&(prior>>4))?16:0));
    }
}
} // namespace stroke
