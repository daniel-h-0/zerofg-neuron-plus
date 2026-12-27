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

// Continuous SR takes linear luma and produces four knots or eight features per input pixel.
// Sweep a quiet third across columns, then rows. This gives a spatial check
// on the packed stride and a temporal check on reuse of the same output plane.
template<int W, int H, int C> struct Packed {
    static constexpr int w=W,h=H,channels=C,bytes=w*h*channels;
    static constexpr int side=8,samples=9*side*side*channels,runs=6;
    uint8_t last[samples]{};

    static bool quiet(int x,int y,int frame){
        return frame<0 || (frame<3 ? 3*x/w : 3*y/h)==frame%3;
    }
    static void fill(uint8_t* input,int frame){
        for(int y=0;y<h;y++)for(int x=0;x<w;x++){
            const int u=(x+5*frame)&31,v=(y+7*frame)&31;
            input[y*w+x]=quiet(x,y,frame)?128:24+(17*u+31*v+(u*v)%103)%208;
        }
    }
    bool observe(const uint8_t* raw,int frame){
        int k=0;
        // Corners, four edge midpoints and center, including the final byte.
        for(int top:{0,(h-side)/2,h-side})for(int left:{0,(w-side)/2,w-side}){
            const auto* tile=raw+(top*w+left)*channels;
            int varying=0,changed=0,liveRows=0,liveCols=0,freshRows=0,freshCols=0;
            for(int y=0;y<side;y++)for(int x=0;x<side;x++){
                const auto* pixel=tile+(y*w+x)*channels;
                // Compare the two halves of each row and column, lane by lane.
                const auto* across=tile+(y*w+(x^(side/2)))*channels;
                const auto* down=tile+((y^(side/2))*w+x)*channels;
                for(int c=0;c<channels;c++){
                    // A knot response to any flat field must be neutral.
                    if(channels==4 && quiet(left,top,frame) && std::abs(pixel[c]-128)>3)return false;
                    if(std::abs(pixel[c]-across[c])>=4){ ++varying;liveRows|=1<<y; }
                    if(std::abs(pixel[c]-down[c])>=4){ ++varying;liveCols|=1<<x; }
                    if(std::abs(pixel[c]-last[k])>=4){
                        ++changed;freshRows|=1<<y;freshCols|=1<<x;
                    }
                    last[k++]=pixel[c];
                }
            }
            const bool flat=quiet(left,top,frame);
            constexpr int all=(1<<side)-1;
            // Ignore small differences but require more than one active lane.
            // A cleared edge can look fresh. A stale edge can look textured.
            if(flat ? varying>4*channels : varying<24*channels || liveRows!=all || liveCols!=all)return false;
            if(frame>=0 && !(flat && quiet(left,top,frame-1)) &&
               (changed<12*channels || freshRows!=all || freshCols!=all))return false;
        }
        return k==samples;
    }
};

using Features = Packed<1440,810,8>;
using Knots = Packed<1365,767,4>; // odd width and height exercise the packed tail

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
