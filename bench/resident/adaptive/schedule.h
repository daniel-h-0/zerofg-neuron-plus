// Optional inline display schedule. An entry names the time between
// real frames A (zero) and B (denominator) in display intervals. The
// number of outputs can shrink when a deadline or image is unavailable.
#pragma once
#include "modes.h"
#include <stdint.h>

namespace zr {
// The phase denominator fits a byte. In the inner warp path every
// dividend is below 2^24. A rounded-up reciprocal can therefore add
// less than 1/256 to the quotient, less than the smallest nonzero
// distance to the next integer. The high word gives exact division.
namespace phase_math {
struct Reciprocals {
    uint32_t value[256]{};
    constexpr Reciprocals(){
        for(unsigned d=2;d<=255;d++)value[d]=uint32_t(0xffffffffu/d)+1;
    }
};
inline constexpr Reciprocals inverse{};
constexpr int divide(unsigned n,int d){
    return int((uint64_t(n)*inverse.value[d])>>32);
}
constexpr int floor(int v,int d){
    return v<0?-divide(d-1-v,d):divide(v,d);
}
constexpr int nearest(int v,int d){
    return v<0?-divide(d/2-v,d):divide(v+d/2,d);
}
} // namespace phase_math

struct Schedule {
    // Lower bits of Hello.flags describe cache placement (not capabilities).
    static constexpr int pair_cache=32;
    // Peer capability. The ordinary 3-word shape query is unchanged.
    static constexpr int capability=1<<16;
    static constexpr int progressive=1<<17;
    static constexpr int clocked=1<<18;
    static constexpr int clock_mode=69;
    // Wire format is four bytes, least significant first. Zero means
    // the original evenly spaced batch. Require increasing timestamps
    // strictly between A and B, with zeroes for unused outputs.
    static constexpr bool valid(uint32_t word,int count){
        if(count<1 || count>outputs)return false;
        if(!word)return true;
        int d=word&255,last=0;
        for(int k=0;k<outputs;k++){
            int n=(word>>(8+8*k))&255;
            if(k>=count){
                if(n)return false;
            }else{
                if(n<=last || n>=d)return false;
                last=n;
            }
        }
        return true;
    }
    // Keep quarter and third codes, including exact spatial taps, on
    // their original kernels. Other codes hold the exact numerator,
    // denominator and a byte weight for the vectorized color blend.
    static constexpr int code(int n,int d){
        if(!n)return 0;
        if(n*2==d)return 2;
        if(n*4==d)return 1;
        if(n*4==3*d)return 3;
        if(n*3==d)return 4;
        if(n*3==2*d)return 5;
        return (phase_math::divide(n*256+d/2,d)<<16)|(n<<8)|d;
    }
    static constexpr int numerator(int t){return (t>>8)&255;}
    static constexpr int denominator(int t){return t&255;}
    static constexpr int weight(int t){return t>>16;}
    static constexpr bool late(int t){
        return t>5?2*numerator(t)>denominator(t):t==3 || t==5;
    }
    static constexpr int common(int a,int b){
        while(b){int r=a%b;a=b;b=r;}
        return a;
    }
    int d=0,n[outputs]{},part[outputs]{};
    // An internal slice of a larger batch keeps the original drawing policy.
    // The wire word still describes only the requested phase times.
    bool partial=false;
    bool set(uint32_t word,int count){
        if(!valid(word,count))return false;
        *this={};
        if(word){
            d=word&255;
            int divisor=d;
            for(int k=0;k<count;k++){
                n[k]=(word>>(8+8*k))&255;
                divisor=common(divisor,n[k]);
            }
            d/=divisor;
            if(d==count+1){*this={};return true;}
            for(int k=0;k<count;k++){
                n[k]/=divisor;
                part[k]=code(n[k],d);
            }
        }
        return true;
    }
    int span(int count)const{return d?d:count+1;}
    int step(int k)const{return d?n[k]:k+1;}
    float time(int count,int k)const{return float(step(k))/span(count);}
};
} // namespace zr
