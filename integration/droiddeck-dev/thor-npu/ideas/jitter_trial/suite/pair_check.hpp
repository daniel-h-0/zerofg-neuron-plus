// Frame-content checks used only by the on-device diagnostic. These are
// deliberately tolerant of arithmetic differences between accelerators.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace zero_check {
constexpr int width=1920, height=1080, border=32, stepX=13, stepY=11;
constexpr int samples(int w){
    return ((w-2*border+stepX-1)/stepX)*((w*9/16-2*border+stepY-1)/stepY);
}
constexpr int sampleCount=samples(width);
constexpr int offsets[]={0,8,16,4};
// Repeatable moving texture. Alternating FG slots each see two different
// expected midpoints over four frames. All shifts are integral at 1.5x and 2x.
inline int luma(int x,int y){ return 32+((x^y)%192); }
inline int phase(int k){ return offsets[k%4]; }
template<class F> inline void visit(F fn,int w=width){
    // Coprime steps sample both sides of block and convolution boundaries.
    for(int y=border;y<w*9/16-border;y+=stepY)for(int x=border;x<w-border;x+=stepX)
        fn(y*w+x,x,y);
}

struct Residual {
    std::vector<uint8_t> last;
    int varying=0, active=0, changed=0, count=0;
    Residual() : last(sampleCount) {}
    // Seed once at the end of warm-up, before the first measured call.
    bool observe(const uint8_t* image,bool seed=false){
        varying=active=changed=count=0;
        visit([&](int i,int,int){
            const int v=image[i];
            active+=v!=128;
            changed+=std::abs(v-last[count])>=2;
            varying+=v!=image[border*width+border];
            last[count++]=uint8_t(v);
        });
        return varying*100>=count && active*100>=count && (seed || changed*100>=count);
    }
};

inline void mark(uint8_t* rgba,int w=width){
    visit([&](int i,int,int){
        uint8_t* px=rgba+4*i;
        px[0]=246; px[1]=5; px[2]=239; px[3]=0;
    },w);
}
struct Midpoint {
    int count=0, untouched=0, left=0, right=0, center=0, span=0;
    bool observe(const uint8_t* rgba,int index,int sourceWidth,int w=width){
        *this={};
        const int a=phase(index), b=phase(index+1);
        const int shift=(a+b)*w/(2*sourceWidth);
        int lo=255, hi=0;
        visit([&](int i,int x,int y){
            const uint8_t* px=rgba+4*i;
            untouched+=px[3]==0 && px[0]==246 && px[1]==5 && px[2]==239;
            const int v=px[1], u=x*sourceWidth/w, t=y*sourceWidth/w;
            lo=std::min(lo,v); hi=std::max(hi,v);
            left+=std::abs(v-luma(u+a,t));
            right+=std::abs(v-luma(u+b,t));
            center+=std::abs(v-luma((x+shift)*sourceWidth/w,t));
            ++count;
        },w);
        span=hi-lo;
        // The model adds a small signed residual to the known texture.
        // Require a real midpoint, not a frozen slot or either endpoint.
        return count==samples(w) && !untouched && span>=64 && left>count && right>count &&
               10*center<9*std::min(left,right);
    }
};
}
